"""Core KnowledgeGraph: indexed triple store, CRUD, alias resolution, merging, and TMS."""

from __future__ import annotations

from collections import defaultdict
import copy
from typing import Any, Callable, Iterable, Sequence

from .models import (
    Entity,
    Provenance,
    SemanticPath,
    Triple,
    TripleKey,
    ValidationIssue,
    normalize_id,
    normalize_label,
    utc_now_iso,
)
from .ontology import Ontology
from .reasoner import Reasoner


class KnowledgeGraph:
    """In-memory semantic knowledge graph with ontology reasoning and truth maintenance."""

    def __init__(
        self,
        *,
        name: str = "default",
        ontology: Ontology | None = None,
        reasoner: Reasoner | None = None,
        auto_reason: bool = True,
        auto_create_entities: bool = True,
    ) -> None:
        self.name = name
        self.ontology = ontology if ontology is not None else Ontology()
        self.reasoner = reasoner if reasoner is not None else Reasoner()
        self.auto_reason = auto_reason
        self.auto_create_entities = auto_create_entities

        self._entities: dict[str, Entity] = {}
        self._alias_index: dict[str, str] = {}

        # Triple storage + full multi-index for fast pattern lookups
        self._triples: dict[TripleKey, Triple] = {}
        self._by_s: dict[str, set[TripleKey]] = defaultdict(set)
        self._by_p: dict[str, set[TripleKey]] = defaultdict(set)
        self._by_o: dict[str, set[TripleKey]] = defaultdict(set)
        self._by_sp: dict[tuple[str, str], set[TripleKey]] = defaultdict(set)
        self._by_po: dict[tuple[str, str], set[TripleKey]] = defaultdict(set)
        self._by_so: dict[tuple[str, str], set[TripleKey]] = defaultdict(set)

    # ------------------------------------------------------------------
    # Identifier & label helpers
    # ------------------------------------------------------------------

    def resolve_entity_id(self, name_or_id: str) -> str:
        """Resolve an entity ID, label, or alias to its canonical entity ID if known."""
        if name_or_id in self._entities:
            return name_or_id
        norm = normalize_id(name_or_id)
        if norm in self._entities:
            return norm
        if norm in self._alias_index:
            return self._alias_index[norm]
        return norm

    def get_label(self, entity_or_class_id: str) -> str:
        """Return the best human-readable label for an entity or ontology class."""
        eid = self.resolve_entity_id(entity_or_class_id)
        ent = self._entities.get(eid)
        if ent is not None:
            return ent.label
        cdef = self.ontology.classes.get(eid)
        if cdef is not None:
            return cdef.label
        return eid.replace("_", " ").title()

    def _index_entity_aliases(self, entity: Entity) -> None:
        self._alias_index[entity.id] = entity.id
        try:
            self._alias_index[normalize_id(entity.label)] = entity.id
        except ValueError:
            pass
        for alias in entity.aliases:
            try:
                self._alias_index[normalize_id(alias)] = entity.id
            except ValueError:
                pass

    def _rebuild_alias_index(self) -> None:
        self._alias_index.clear()
        for ent in self._entities.values():
            self._index_entity_aliases(ent)

    # ------------------------------------------------------------------
    # Entity CRUD
    # ------------------------------------------------------------------

    def add_entity(
        self,
        name_or_id: str,
        *,
        label: str | None = None,
        types: Iterable[str] = (),
        aliases: Iterable[str] = (),
        attributes: dict[str, Any] | None = None,
        source: str = "manual",
        entity_id: str | None = None,
    ) -> Entity:
        """Add a new entity or enrich an existing one."""
        if entity_id is not None:
            eid = normalize_id(entity_id)
        else:
            eid = self.resolve_entity_id(name_or_id)

        display_label = normalize_label(label if label is not None else name_or_id)
        existing = self._entities.get(eid)

        if existing is None:
            entity = Entity(
                id=eid,
                label=display_label,
                types=set(),
                aliases={normalize_label(a) for a in aliases if a and a.strip()},
                attributes=dict(attributes) if attributes else {},
            )
            self._entities[eid] = entity
        else:
            entity = existing
            if label is not None:
                entity.label = display_label
            for a in aliases:
                if a and a.strip():
                    entity.aliases.add(normalize_label(a))
            if attributes:
                entity.attributes.update(attributes)
            entity.updated_at = utc_now_iso()

        self._index_entity_aliases(entity)

        norm_types = [normalize_id(t) for t in types if t and t.strip()]
        if norm_types:
            prev_auto = self.auto_reason
            self.auto_reason = False
            try:
                for t in norm_types:
                    self.add_triple(eid, "is_a", t, source=source)
            finally:
                self.auto_reason = prev_auto
            if self.auto_reason:
                self.reason()

        return entity

    def get_entity(self, name_or_id: str) -> Entity | None:
        """Look up an entity by ID, label, or alias."""
        eid = self.resolve_entity_id(name_or_id)
        return self._entities.get(eid)

    def has_entity(self, name_or_id: str) -> bool:
        return self.get_entity(name_or_id) is not None

    def entities(self, *, entity_type: str | None = None) -> list[Entity]:
        """Return all entities, optionally filtered by semantic class (including subclasses)."""
        if entity_type is None:
            return list(self._entities.values())
        target = normalize_id(entity_type)
        result: list[Entity] = []
        for ent in self._entities.values():
            if target in ent.types or any(
                self.ontology.is_subclass_of(t, target) for t in ent.types
            ):
                result.append(ent)
        return result

    def entity_types(self, name_or_id: str, *, include_ancestors: bool = True) -> set[str]:
        """Return the semantic types of an entity (optionally including ontology ancestors)."""
        ent = self.get_entity(name_or_id)
        if ent is None:
            return set()
        types = set(ent.types)
        if include_ancestors:
            for t in list(types):
                types.update(self.ontology.ancestors(t))
        return types

    def update_entity(
        self,
        name_or_id: str,
        *,
        label: str | None = None,
        add_types: Iterable[str] = (),
        remove_types: Iterable[str] = (),
        add_aliases: Iterable[str] = (),
        remove_aliases: Iterable[str] = (),
        set_attributes: dict[str, Any] | None = None,
        remove_attributes: Iterable[str] = (),
        source: str = "manual",
    ) -> Entity:
        """Update properties, types, aliases, or attributes of an existing entity."""
        ent = self.get_entity(name_or_id)
        if ent is None:
            raise KeyError(f"Entity not found: {name_or_id!r}")

        if label is not None:
            ent.label = normalize_label(label)
        for a in add_aliases:
            if a and a.strip():
                ent.aliases.add(normalize_label(a))
        for a in remove_aliases:
            ent.aliases.discard(normalize_label(a))
        if set_attributes:
            ent.attributes.update(set_attributes)
        for attr in remove_attributes:
            ent.attributes.pop(attr, None)

        ent.updated_at = utc_now_iso()
        self._rebuild_alias_index()

        retracted: list[TripleKey] = []
        prev_auto = self.auto_reason
        self.auto_reason = False
        try:
            for t in remove_types:
                tid = normalize_id(t)
                key = (ent.id, "is_a", tid)
                if key in self._triples:
                    self._triples[key].asserted_provenances.clear()
                    retracted.append(key)
                ent.types.discard(tid)
            for t in add_types:
                tid = normalize_id(t)
                self.add_triple(ent.id, "is_a", tid, source=source)
        finally:
            self.auto_reason = prev_auto

        if retracted:
            if self.auto_reason:
                self.reasoner.retract_and_rederive(self, retracted)
            else:
                for key in retracted:
                    tr = self._triples.get(key)
                    if tr is not None and not tr.is_asserted and not tr.inferred_provenances:
                        self._delete_triple_raw(key)
        elif self.auto_reason and add_types:
            self.reason()

        return ent

    def remove_entity(self, name_or_id: str) -> bool:
        """Remove an entity and all incident triples, cascading retraction via DRed TMS."""
        eid = self.resolve_entity_id(name_or_id)
        if eid not in self._entities:
            return False

        incident = set(self._by_s.get(eid, ())) | set(self._by_o.get(eid, ()))
        for key in incident:
            self._delete_triple_raw(key)

        del self._entities[eid]
        self._rebuild_alias_index()

        if incident and self.auto_reason:
            self.reasoner.retract_and_rederive(self, incident)
        return True

    def merge_entities(self, source_name_or_id: str, target_name_or_id: str) -> Entity:
        """Merge `source` entity into `target`, rewriting all incident triples cleanly."""
        src_id = self.resolve_entity_id(source_name_or_id)
        tgt_id = self.resolve_entity_id(target_name_or_id)
        if src_id not in self._entities:
            raise KeyError(f"Source entity not found: {source_name_or_id!r}")
        if tgt_id not in self._entities:
            raise KeyError(f"Target entity not found: {target_name_or_id!r}")
        if src_id == tgt_id:
            return self._entities[tgt_id]

        src = self._entities[src_id]
        tgt = self._entities[tgt_id]

        # Merge aliases, label, attributes (preserve src_id too if distinct from src.label)
        if src.label != tgt.label:
            tgt.aliases.add(src.label)
        if src_id != tgt_id:
            tgt.aliases.add(src_id)
        tgt.aliases.update(src.aliases)
        tgt.aliases.discard(tgt.label)
        for k, v in src.attributes.items():
            tgt.attributes.setdefault(k, v)
        tgt.updated_at = utc_now_iso()

        # Collect all asserted triples touching src_id and rewrite them to tgt_id
        incident = list(set(self._by_s.get(src_id, ())) | set(self._by_o.get(src_id, ())))
        rewritten: list[tuple[TripleKey, list[Provenance], str | None, str | None, dict[str, Any]]] = []
        for key in incident:
            triple = self._triples.get(key)
            if triple is None:
                continue
            if triple.is_asserted:
                new_s = tgt_id if triple.subject == src_id else triple.subject
                new_o = tgt_id if triple.obj == src_id else triple.obj
                if new_s != new_o or triple.predicate == "is_a":
                    rewritten.append(
                        (
                            (new_s, triple.predicate, new_o),
                            list(triple.asserted_provenances),
                            triple.valid_from,
                            triple.valid_until,
                            dict(triple.metadata),
                        )
                    )
            self._delete_triple_raw(key)

        del self._entities[src_id]
        # Keep old source id mapped as alias to target!
        self._rebuild_alias_index()
        self._alias_index[src_id] = tgt_id

        prev_auto = self.auto_reason
        self.auto_reason = False
        try:
            for (ns, np, no), provs, vf, vu, meta in rewritten:
                for p in provs:
                    self.add_triple(
                        ns,
                        np,
                        no,
                        confidence=p.confidence,
                        source=p.source,
                        extractor=p.extractor,
                        evidence=p.evidence,
                        valid_from=vf,
                        valid_until=vu,
                        metadata=meta,
                    )
        finally:
            self.auto_reason = prev_auto

        if self.auto_reason:
            self.reasoner.retract_and_rederive(self, incident)
        return tgt

    # ------------------------------------------------------------------
    # Triple CRUD & low-level indexing
    # ------------------------------------------------------------------

    def _insert_triple_raw(self, triple: Triple) -> None:
        key = triple.key
        self._triples[key] = triple
        s, p, o = key
        self._by_s[s].add(key)
        self._by_p[p].add(key)
        self._by_o[o].add(key)
        self._by_sp[(s, p)].add(key)
        self._by_po[(p, o)].add(key)
        self._by_so[(s, o)].add(key)
        if p == "is_a" and s in self._entities:
            self._entities[s].types.add(o)

    def _delete_triple_raw(self, key: TripleKey) -> bool:
        triple = self._triples.pop(key, None)
        if triple is None:
            return False
        s, p, o = key
        self._by_s[s].discard(key)
        if not self._by_s[s]:
            self._by_s.pop(s, None)
        self._by_p[p].discard(key)
        if not self._by_p[p]:
            self._by_p.pop(p, None)
        self._by_o[o].discard(key)
        if not self._by_o[o]:
            self._by_o.pop(o, None)
        self._by_sp[(s, p)].discard(key)
        if not self._by_sp[(s, p)]:
            self._by_sp.pop((s, p), None)
        self._by_po[(p, o)].discard(key)
        if not self._by_po[(p, o)]:
            self._by_po.pop((p, o), None)
        self._by_so[(s, o)].discard(key)
        if not self._by_so[(s, o)]:
            self._by_so.pop((s, o), None)
        if p == "is_a" and s in self._entities:
            self._entities[s].types.discard(o)
        return True

    def _add_inferred_triple(self, key: TripleKey, prov: Provenance) -> tuple[bool, bool]:
        """Internal hook used by Reasoner to record a derived triple and its derivation proof."""
        s, p, o = key
        existing = self._triples.get(key)
        if existing is None:
            triple = Triple(subject=s, predicate=p, obj=o, inferred_provenances=[prov])
            self._insert_triple_raw(triple)
            return True, True

        # Deduplicate derivation by (rule, premises); update confidence if improved.
        for old in existing.inferred_provenances:
            if old.rule == prov.rule and old.premises == prov.premises:
                if prov.confidence > old.confidence + 1e-9:
                    old.confidence = prov.confidence
                    old.timestamp = prov.timestamp
                    return False, True
                return False, False

        prev_conf = existing.confidence
        existing.inferred_provenances.append(prov)
        return False, (existing.confidence > prev_conf + 1e-9)

    def _ensure_entity(self, raw_name: str) -> str:
        eid = self.resolve_entity_id(raw_name)
        if eid not in self._entities:
            if not self.auto_create_entities:
                raise KeyError(f"Unknown entity {raw_name!r} (auto_create_entities=False)")
            label = normalize_label(raw_name)
            # If raw_name looks like a snake_case id, prettify slightly for default label
            if "_" in label and label == label.lower():
                label = label.replace("_", " ").title()
            entity = Entity(id=eid, label=label)
            self._entities[eid] = entity
            self._index_entity_aliases(entity)
        return eid

    def add_triple(
        self,
        subject: str,
        predicate: str,
        obj: str,
        *,
        confidence: float = 1.0,
        source: str = "manual",
        extractor: str = "manual",
        evidence: str | None = None,
        valid_from: str | None = None,
        valid_until: str | None = None,
        metadata: dict[str, Any] | None = None,
    ) -> Triple:
        """Assert a triple `(subject, predicate, obj)` with provenance and confidence."""
        pred = normalize_id(predicate)
        sub_id = self._ensure_entity(subject)
        if pred == "is_a":
            obj_id = normalize_id(obj)
        else:
            obj_id = self._ensure_entity(obj)

        key: TripleKey = (sub_id, pred, obj_id)
        prov = Provenance(
            source=source,
            confidence=confidence,
            extractor=extractor,
            evidence=evidence,
        )

        triple = self._triples.get(key)
        if triple is None:
            triple = Triple(
                subject=sub_id,
                predicate=pred,
                obj=obj_id,
                asserted_provenances=[prov],
                valid_from=valid_from,
                valid_until=valid_until,
                metadata=dict(metadata) if metadata else {},
            )
            self._insert_triple_raw(triple)
        else:
            # Update existing provenance from same source/extractor or append new evidence
            updated = False
            for existing_prov in triple.asserted_provenances:
                if (
                    existing_prov.source == prov.source
                    and existing_prov.extractor == prov.extractor
                    and existing_prov.evidence == prov.evidence
                ):
                    existing_prov.confidence = max(existing_prov.confidence, prov.confidence)
                    existing_prov.timestamp = prov.timestamp
                    updated = True
                    break
            if not updated:
                triple.asserted_provenances.append(prov)
            if valid_from is not None:
                triple.valid_from = valid_from
            if valid_until is not None:
                triple.valid_until = valid_until
            if metadata:
                triple.metadata.update(metadata)
            if pred == "is_a" and sub_id in self._entities:
                self._entities[sub_id].types.add(obj_id)

        if self.auto_reason:
            self.reason()
        return triple

    def add_triples(
        self,
        triples: Iterable[tuple[str, str, str]],
        *,
        confidence: float = 1.0,
        source: str = "manual",
        extractor: str = "manual",
    ) -> list[Triple]:
        """Batch-insert triples and run reasoning once at the end."""
        prev_auto = self.auto_reason
        self.auto_reason = False
        added: list[Triple] = []
        try:
            for s, p, o in triples:
                added.append(
                    self.add_triple(
                        s,
                        p,
                        o,
                        confidence=confidence,
                        source=source,
                        extractor=extractor,
                    )
                )
        finally:
            self.auto_reason = prev_auto
        if self.auto_reason and added:
            self.reason()
        return added

    def get_triple(self, subject: str, predicate: str, obj: str) -> Triple | None:
        pred = normalize_id(predicate)
        sub_id = self.resolve_entity_id(subject)
        obj_id = normalize_id(obj) if pred == "is_a" else self.resolve_entity_id(obj)
        return self._triples.get((sub_id, pred, obj_id))

    def has_triple(
        self,
        subject: str,
        predicate: str,
        obj: str,
        *,
        include_inferred: bool = True,
        min_confidence: float = 0.0,
        as_of: str | None = None,
    ) -> bool:
        triple = self.get_triple(subject, predicate, obj)
        if triple is None:
            return False
        if not include_inferred and triple.inferred:
            return False
        if triple.confidence < min_confidence:
            return False
        return triple.is_valid_at(as_of)

    def remove_triple(
        self,
        subject: str,
        predicate: str,
        obj: str,
        *,
        source: str | None = None,
    ) -> bool:
        """Retract an asserted triple (or only provenances from `source`) with DRed TMS."""
        pred = normalize_id(predicate)
        sub_id = self.resolve_entity_id(subject)
        obj_id = normalize_id(obj) if pred == "is_a" else self.resolve_entity_id(obj)
        key = (sub_id, pred, obj_id)
        triple = self._triples.get(key)
        if triple is None:
            return False

        if source is None:
            if not triple.asserted_provenances:
                return False
            triple.asserted_provenances.clear()
        else:
            before = len(triple.asserted_provenances)
            triple.asserted_provenances = [
                p for p in triple.asserted_provenances if p.source != source
            ]
            if len(triple.asserted_provenances) == before:
                return False

        if self.auto_reason:
            self.reasoner.retract_and_rederive(self, [key])
        elif not triple.is_asserted and not triple.inferred_provenances:
            self._delete_triple_raw(key)
        return True

    def remove_triples(
        self,
        subject: str | None = None,
        predicate: str | None = None,
        obj: str | None = None,
        *,
        source: str | None = None,
    ) -> int:
        """Remove all asserted triples matching the given pattern in one DRed pass."""
        sub_id = self.resolve_entity_id(subject) if subject is not None else None
        pred = normalize_id(predicate) if predicate is not None else None
        if obj is not None:
            obj_id = normalize_id(obj) if pred == "is_a" else self.resolve_entity_id(obj)
        else:
            obj_id = None

        keys = list(self._match_keys(sub_id, pred, obj_id))
        retracted: list[TripleKey] = []
        for key in keys:
            triple = self._triples.get(key)
            if triple is None or not triple.is_asserted:
                continue
            if source is None:
                triple.asserted_provenances.clear()
                retracted.append(key)
            else:
                before = len(triple.asserted_provenances)
                triple.asserted_provenances = [
                    p for p in triple.asserted_provenances if p.source != source
                ]
                if len(triple.asserted_provenances) < before:
                    retracted.append(key)

        if retracted:
            if self.auto_reason:
                self.reasoner.retract_and_rederive(self, retracted)
            else:
                for key in retracted:
                    t = self._triples.get(key)
                    if t is not None and not t.is_asserted and not t.inferred_provenances:
                        self._delete_triple_raw(key)
        return len(retracted)

    def retract_source(self, source: str) -> int:
        """Retract every fact contributed by `source` and cascade updates via DRed TMS."""
        return self.remove_triples(source=source)

    # ------------------------------------------------------------------
    # Indexed lookup & traversal
    # ------------------------------------------------------------------

    def _match_keys(
        self,
        subject: str | None = None,
        predicate: str | None = None,
        obj: str | None = None,
    ) -> Iterable[TripleKey]:
        """Fast indexed lookup returning matching triple keys."""
        if subject is not None and predicate is not None and obj is not None:
            key = (subject, predicate, obj)
            return (key,) if key in self._triples else ()
        if subject is not None and predicate is not None:
            return self._by_sp.get((subject, predicate), ())
        if predicate is not None and obj is not None:
            return self._by_po.get((predicate, obj), ())
        if subject is not None and obj is not None:
            return self._by_so.get((subject, obj), ())
        if subject is not None:
            return self._by_s.get(subject, ())
        if predicate is not None:
            return self._by_p.get(predicate, ())
        if obj is not None:
            return self._by_o.get(obj, ())
        return self._triples.keys()

    def triples(
        self,
        subject: str | None = None,
        predicate: str | None = None,
        obj: str | None = None,
        *,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
        as_of: str | None = None,
        source: str | None = None,
    ) -> list[Triple]:
        """Return triples matching the given pattern and filters."""
        pred = normalize_id(predicate) if predicate is not None else None
        sub_id = self.resolve_entity_id(subject) if subject is not None else None
        if obj is not None:
            obj_id = normalize_id(obj) if pred == "is_a" else self.resolve_entity_id(obj)
        else:
            obj_id = None

        matched: list[Triple] = []
        for key in self._match_keys(sub_id, pred, obj_id):
            t = self._triples[key]
            if not include_inferred and t.inferred:
                continue
            if t.confidence < min_confidence:
                continue
            if not t.is_valid_at(as_of):
                continue
            if source is not None and not any(p.source == source for p in t.provenances):
                continue
            matched.append(t)
        return matched

    def neighbors(
        self,
        entity_name_or_id: str,
        *,
        predicate: str | None = None,
        direction: str = "both",
        min_confidence: float = 0.0,
        include_inferred: bool = True,
        include_types: bool = False,
        as_of: str | None = None,
    ) -> list[tuple[str, str, str, float]]:
        """Return neighbors as `(direction, predicate, other_id, confidence)` tuples."""
        eid = self.resolve_entity_id(entity_name_or_id)
        pred = normalize_id(predicate) if predicate is not None else None
        results: list[tuple[str, str, str, float]] = []

        if direction in ("out", "both"):
            for key in self._match_keys(eid, pred, None):
                t = self._triples[key]
                if not include_types and t.predicate == "is_a":
                    continue
                if not include_inferred and t.inferred:
                    continue
                if t.confidence < min_confidence or not t.is_valid_at(as_of):
                    continue
                results.append(("out", t.predicate, t.obj, t.confidence))

        if direction in ("in", "both"):
            for key in self._match_keys(None, pred, eid):
                t = self._triples[key]
                if not include_types and t.predicate == "is_a":
                    continue
                if not include_inferred and t.inferred:
                    continue
                if t.confidence < min_confidence or not t.is_valid_at(as_of):
                    continue
                results.append(("in", t.predicate, t.subject, t.confidence))

        return results

    # ------------------------------------------------------------------
    # Reasoning, validation & explainability
    # ------------------------------------------------------------------

    def reason(self) -> int:
        """Run forward-chaining reasoning to materialize inferred facts."""
        return self.reasoner.materialize(self)

    def clear_inferred(self) -> int:
        """Remove all inferred-only triples and clear inferred provenances."""
        removed = 0
        for key in list(self._triples.keys()):
            triple = self._triples[key]
            triple.inferred_provenances.clear()
            if not triple.is_asserted:
                self._delete_triple_raw(key)
                removed += 1
        return removed

    def validate(self) -> list[ValidationIssue]:
        """Validate the graph against ontology schema and logical constraints."""
        return self.reasoner.validate(self)

    def explain_triple(
        self,
        subject: str,
        predicate: str,
        obj: str,
        *,
        max_depth: int = 6,
    ) -> dict[str, Any]:
        """Explain why a triple is believed, including sources and recursive proof trees."""
        triple = self.get_triple(subject, predicate, obj)
        if triple is None:
            return {"found": False, "triple": (subject, predicate, obj)}

        def build_proof(key: TripleKey, depth: int, visited: set[TripleKey]) -> dict[str, Any]:
            t = self._triples.get(key)
            if t is None:
                return {"triple": key, "missing": True}
            node: dict[str, Any] = {
                "triple": key,
                "readable": (
                    f"{self.get_label(key[0])} --[{key[1]}]--> {self.get_label(key[2])}"
                ),
                "confidence": t.confidence,
                "asserted": t.is_asserted,
                "sources": [
                    {
                        "source": p.source,
                        "extractor": p.extractor,
                        "confidence": p.confidence,
                        "evidence": p.evidence,
                    }
                    for p in t.asserted_provenances
                ],
                "derivations": [],
            }
            if depth <= 0 or key in visited:
                return node
            next_visited = visited | {key}
            for prov in t.inferred_provenances:
                node["derivations"].append(
                    {
                        "rule": prov.rule,
                        "confidence": prov.confidence,
                        "premises": [
                            build_proof(pk, depth - 1, next_visited)
                            for pk in prov.premises
                        ],
                    }
                )
            return node

        proof = build_proof(triple.key, max_depth, set())
        proof["found"] = True
        return proof

    # ------------------------------------------------------------------
    # Snapshots, diffing, statistics
    # ------------------------------------------------------------------

    def snapshot(self) -> dict[str, Any]:
        """Create a serializable deep snapshot of the entire graph and ontology."""
        return {
            "name": self.name,
            "ontology": self.ontology.to_dict(),
            "entities": {k: v.to_dict() for k, v in sorted(self._entities.items())},
            "triples": [t.to_dict() for _, t in sorted(self._triples.items())],
        }

    def restore(self, snap: dict[str, Any]) -> None:
        """Restore the graph and ontology from a snapshot."""
        data = copy.deepcopy(snap)
        self.name = data.get("name", self.name)
        self.ontology = Ontology.from_dict(data.get("ontology", {}))

        self._entities.clear()
        self._alias_index.clear()
        self._triples.clear()
        self._by_s.clear()
        self._by_p.clear()
        self._by_o.clear()
        self._by_sp.clear()
        self._by_po.clear()
        self._by_so.clear()

        for eid, edata in data.get("entities", {}).items():
            ent = Entity.from_dict(edata)
            self._entities[eid] = ent
        self._rebuild_alias_index()

        for tdata in data.get("triples", ()):
            triple = Triple.from_dict(tdata)
            self._insert_triple_raw(triple)

    def diff(self, other: KnowledgeGraph) -> dict[str, Any]:
        """Compute structural diff from `self` to `other`."""
        self_entities = set(self._entities.keys())
        other_entities = set(other._entities.keys())
        self_triples = set(self._triples.keys())
        other_triples = set(other._triples.keys())
        return {
            "added_entities": sorted(other_entities - self_entities),
            "removed_entities": sorted(self_entities - other_entities),
            "added_triples": sorted(other_triples - self_triples),
            "removed_triples": sorted(self_triples - other_triples),
        }

    @property
    def entity_count(self) -> int:
        return len(self._entities)

    @property
    def triple_count(self) -> int:
        return len(self._triples)

    def stats(self) -> dict[str, Any]:
        """Return summary statistics for the knowledge graph."""
        asserted = sum(1 for t in self._triples.values() if t.is_asserted)
        inferred_only = sum(1 for t in self._triples.values() if t.inferred)
        predicates = sorted(self._by_p.keys())
        return {
            "name": self.name,
            "entities": len(self._entities),
            "triples": len(self._triples),
            "asserted_triples": asserted,
            "inferred_only_triples": inferred_only,
            "predicates": len(predicates),
            "ontology_classes": len(self.ontology.classes),
            "ontology_relations": len(self.ontology.relations),
            "ontology_rules": len(self.ontology.rules),
        }

    # ------------------------------------------------------------------
    # Convenience facades for querying, search, analytics & IO
    # ------------------------------------------------------------------

    def query(
        self,
        patterns: Sequence[tuple[str, str, str]],
        *,
        filters: Sequence[Callable[[dict[str, str]], bool]] = (),
        optional: Sequence[tuple[str, str, str]] = (),
        order_by: str | None = None,
        descending: bool = False,
        limit: int | None = None,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
        as_of: str | None = None,
    ) -> list[dict[str, Any]]:
        from .query import QueryEngine

        return QueryEngine(self).query(
            patterns,
            filters=filters,
            optional=optional,
            order_by=order_by,
            descending=descending,
            limit=limit,
            min_confidence=min_confidence,
            include_inferred=include_inferred,
            as_of=as_of,
        )

    def find_paths(
        self,
        source: str,
        target: str,
        *,
        max_hops: int = 4,
        predicates: Iterable[str] | None = None,
        directed: bool = True,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
        limit: int = 10,
    ) -> list[SemanticPath]:
        from .query import QueryEngine

        return QueryEngine(self).find_paths(
            source,
            target,
            max_hops=max_hops,
            predicates=predicates,
            directed=directed,
            min_confidence=min_confidence,
            include_inferred=include_inferred,
            limit=limit,
        )

    def shortest_path(
        self,
        source: str,
        target: str,
        *,
        max_hops: int = 6,
        predicates: Iterable[str] | None = None,
        directed: bool = True,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
    ) -> SemanticPath | None:
        from .query import QueryEngine

        return QueryEngine(self).shortest_path(
            source,
            target,
            max_hops=max_hops,
            predicates=predicates,
            directed=directed,
            min_confidence=min_confidence,
            include_inferred=include_inferred,
        )

    def explain_connection(
        self,
        source: str,
        target: str,
        *,
        max_hops: int = 4,
        directed: bool = False,
        limit: int = 3,
    ) -> str:
        from .query import QueryEngine

        return QueryEngine(self).explain_connection(
            source, target, max_hops=max_hops, directed=directed, limit=limit
        )

    def extract_subgraph(
        self,
        seed_entities: Iterable[str],
        *,
        hops: int = 2,
        predicates: Iterable[str] | None = None,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
    ) -> KnowledgeGraph:
        from .query import QueryEngine

        return QueryEngine(self).extract_subgraph(
            seed_entities,
            hops=hops,
            predicates=predicates,
            min_confidence=min_confidence,
            include_inferred=include_inferred,
        )

    def search(
        self,
        query_text: str,
        *,
        top_k: int = 5,
        graph_weight: float = 0.45,
        entity_type: str | None = None,
    ) -> list[tuple[str, float]]:
        from .analytics import SemanticSearch

        return SemanticSearch(self).search(
            query_text,
            top_k=top_k,
            graph_weight=graph_weight,
            entity_type=entity_type,
        )

    def retrieve_context(
        self,
        question: str,
        *,
        top_entities: int = 5,
        hops: int = 2,
        max_facts: int = 25,
    ) -> Any:
        from .analytics import SemanticSearch

        return SemanticSearch(self).retrieve_context(
            question,
            top_entities=top_entities,
            hops=hops,
            max_facts=max_facts,
        )

    def pagerank(
        self,
        *,
        damping: float = 0.85,
        max_iter: int = 100,
        predicates: Iterable[str] | None = None,
    ) -> dict[str, float]:
        from .analytics import GraphAnalytics

        return GraphAnalytics(self).pagerank(
            damping=damping, max_iter=max_iter, predicates=predicates
        )

    def predict_links(
        self,
        entity_id: str | None = None,
        *,
        predicate: str | None = None,
        method: str = "adamic_adar",
        top_k: int = 10,
    ) -> list[tuple[str, str, str, float]]:
        from .analytics import GraphAnalytics

        return GraphAnalytics(self).predict_links(
            entity_id=entity_id,
            predicate=predicate,
            method=method,
            top_k=top_k,
        )

    def quality_report(self) -> dict[str, Any]:
        from .analytics import GraphAnalytics

        return GraphAnalytics(self).quality_report()

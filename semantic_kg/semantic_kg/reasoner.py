"""Forward-chaining semantic reasoner, DRed truth maintenance, and ontology validator."""

from __future__ import annotations

from collections import defaultdict, deque
from typing import TYPE_CHECKING, Iterable

from .models import Provenance, Triple, TripleKey, ValidationIssue

if TYPE_CHECKING:
    from .graph import KnowledgeGraph
    from .ontology import InferenceRule


def _temporal_overlap(t1: Triple, t2: Triple) -> bool:
    """Return True if two triples have overlapping temporal validity intervals."""
    if t1.valid_until is not None and t2.valid_from is not None:
        if t1.valid_until < t2.valid_from:
            return False
    if t2.valid_until is not None and t1.valid_from is not None:
        if t2.valid_until < t1.valid_from:
            return False
    return True


class Reasoner:
    """Deductive forward-chaining reasoner with DRed Truth Maintenance System (TMS)."""

    def __init__(self, max_iterations: int = 50, min_inferred_confidence: float = 0.05) -> None:
        self.max_iterations = max_iterations
        self.min_inferred_confidence = min_inferred_confidence

    def materialize(self, graph: KnowledgeGraph) -> int:
        """Run forward-chaining inference to fixed point; return number of new triples added."""
        new_triples_count = 0
        for _ in range(self.max_iterations):
            candidates = self._derive_one_step(graph)
            changed = False
            for key, prov in candidates:
                if prov.confidence < self.min_inferred_confidence:
                    continue
                if key in prov.premises:
                    continue
                added_triple, added_prov = graph._add_inferred_triple(key, prov)
                if added_triple:
                    new_triples_count += 1
                    changed = True
                elif added_prov:
                    changed = True
            if not changed:
                break
        return new_triples_count

    def retract_and_rederive(
        self,
        graph: KnowledgeGraph,
        retracted_keys: Iterable[TripleKey],
    ) -> tuple[set[TripleKey], set[TripleKey]]:
        """DRed (Delete & Rederive) truth maintenance after base facts are retracted.

        Returns `(deleted_keys, rederived_keys)`.
        """
        seeds = set(retracted_keys)
        if not seeds:
            return set(), set()

        # 1. Build reverse dependency index: premise -> set of derived triple keys.
        dependents: dict[TripleKey, set[TripleKey]] = defaultdict(set)
        for key, triple in graph._triples.items():
            for prov in triple.inferred_provenances:
                for prem in prov.premises:
                    dependents[prem].add(key)

        # 2. Collect the full suspect cone reachable from retracted keys.
        suspect: set[TripleKey] = set()
        queue: deque[TripleKey] = deque(seeds)
        while queue:
            curr = queue.popleft()
            for dep in dependents.get(curr, ()):
                if dep not in suspect:
                    suspect.add(dep)
                    queue.append(dep)

        # Also include seeds themselves if they still exist with inferred provenances
        # (so cyclic self-support cannot keep a retracted asserted fact alive falsely).
        for seed in seeds:
            if seed in graph._triples:
                suspect.add(seed)

        # 3. Over-delete: wipe all inferred provenances on suspect triples.
        #    Triples without any remaining asserted provenance are removed.
        removed_from_graph: set[TripleKey] = set()
        for key in suspect:
            triple = graph._triples.get(key)
            if triple is None:
                continue
            triple.inferred_provenances.clear()
            if not triple.is_asserted:
                graph._delete_triple_raw(key)
                removed_from_graph.add(key)

        # 4. Re-derive bottom-up from remaining valid facts.
        self.materialize(graph)

        rederived = {k for k in removed_from_graph if k in graph._triples}
        permanently_deleted = removed_from_graph - rederived
        return permanently_deleted, rederived

    def _derive_one_step(self, graph: KnowledgeGraph) -> list[tuple[TripleKey, Provenance]]:
        """Compute all single-step inferences from currently stored triples."""
        ontology = graph.ontology
        results: list[tuple[TripleKey, Provenance]] = []

        # 1. Class hierarchy (is_a -> parent classes)
        for s, p, o in list(graph._by_p.get("is_a", ())):
            triple = graph._triples.get((s, p, o))
            if triple is None:
                continue
            cdef = ontology.classes.get(o)
            if cdef is None:
                continue
            for parent in cdef.parents:
                if parent == o:
                    continue
                results.append(
                    (
                        (s, "is_a", parent),
                        Provenance(
                            source=f"inferred:subclass:{o}->{parent}",
                            confidence=triple.confidence,
                            extractor="reasoner",
                            rule=f"subclass({o}->{parent})",
                            premises=((s, p, o),),
                        ),
                    )
                )

        # 2. Relation axioms: sub_relation, symmetric, inverse, transitive
        for rel_name, rdef in ontology.relations.items():
            rel_triples = list(graph._by_p.get(rel_name, ()))
            if not rel_triples:
                continue

            if rdef.sub_relation_of:
                for s, p, o in rel_triples:
                    t = graph._triples[(s, p, o)]
                    for sup in rdef.sub_relation_of:
                        results.append(
                            (
                                (s, sup, o),
                                Provenance(
                                    source=f"inferred:sub_relation:{rel_name}->{sup}",
                                    confidence=t.confidence,
                                    extractor="reasoner",
                                    rule=f"sub_relation({rel_name}->{sup})",
                                    premises=((s, p, o),),
                                ),
                            )
                        )

            if rdef.symmetric:
                for s, p, o in rel_triples:
                    if s == o:
                        continue
                    t = graph._triples[(s, p, o)]
                    results.append(
                        (
                            (o, rel_name, s),
                            Provenance(
                                source=f"inferred:symmetric:{rel_name}",
                                confidence=t.confidence,
                                extractor="reasoner",
                                rule=f"symmetric({rel_name})",
                                premises=((s, p, o),),
                            ),
                        )
                    )

            if rdef.inverse_of:
                inv = rdef.inverse_of
                for s, p, o in rel_triples:
                    t = graph._triples[(s, p, o)]
                    results.append(
                        (
                            (o, inv, s),
                            Provenance(
                                source=f"inferred:inverse:{rel_name}->{inv}",
                                confidence=t.confidence,
                                extractor="reasoner",
                                rule=f"inverse({rel_name}->{inv})",
                                premises=((s, p, o),),
                            ),
                        )
                    )

            if rdef.transitive:
                # Build local adjacency for this predicate
                outgoing: dict[str, list[tuple[str, float]]] = defaultdict(list)
                for s, p, o in rel_triples:
                    outgoing[s].append((o, graph._triples[(s, p, o)].confidence))
                for s, mids in outgoing.items():
                    for m, c1 in mids:
                        for o, c2 in outgoing.get(m, ()):
                            if s == o:
                                continue
                            results.append(
                                (
                                    (s, rel_name, o),
                                    Provenance(
                                        source=f"inferred:transitive:{rel_name}",
                                        confidence=round(c1 * c2, 10),
                                        extractor="reasoner",
                                        rule=f"transitive({rel_name})",
                                        premises=((s, rel_name, m), (m, rel_name, o)),
                                    ),
                                )
                            )

        # 3. Custom Horn rules
        for rule in ontology.rules.values():
            results.extend(self._evaluate_rule(graph, rule))

        return results

    def _evaluate_rule(
        self,
        graph: KnowledgeGraph,
        rule: InferenceRule,
    ) -> list[tuple[TripleKey, Provenance]]:
        """Evaluate a single Horn rule via indexed conjunctive matching."""
        # Each partial binding tracks (env: dict[var, value], matched_keys: list[TripleKey])
        bindings: list[tuple[dict[str, str], list[TripleKey]]] = [({}, [])]

        for pat_s, pat_p, pat_o in rule.body:
            next_bindings: list[tuple[dict[str, str], list[TripleKey]]] = []
            for env, keys in bindings:
                s_val = env.get(pat_s) if pat_s.startswith("?") else pat_s
                p_val = env.get(pat_p) if pat_p.startswith("?") else pat_p
                o_val = env.get(pat_o) if pat_o.startswith("?") else pat_o

                matched_triples = graph._match_keys(s_val, p_val, o_val)
                for s, p, o in matched_triples:
                    new_env = dict(env)
                    ok = True
                    for pat, val in ((pat_s, s), (pat_p, p), (pat_o, o)):
                        if pat.startswith("?"):
                            existing = new_env.get(pat)
                            if existing is not None and existing != val:
                                ok = False
                                break
                            new_env[pat] = val
                    if ok:
                        next_bindings.append((new_env, [*keys, (s, p, o)]))
            bindings = next_bindings
            if not bindings:
                return []

        derived: list[tuple[TripleKey, Provenance]] = []
        hs, hp, ho = rule.head
        for env, prem_keys in bindings:
            # Check distinct variable constraints
            if any(
                env.get(a, a) == env.get(b, b)
                for a, b in rule.distinct
            ):
                continue

            sub = env.get(hs, hs)
            pred = env.get(hp, hp)
            obj = env.get(ho, ho)
            if sub.startswith("?") or pred.startswith("?") or obj.startswith("?"):
                continue

            # Compute combined premise confidence
            conf = rule.confidence_factor
            for pk in prem_keys:
                conf *= graph._triples[pk].confidence
            conf = round(conf, 10)
            if conf <= 0.0:
                continue

            derived.append(
                (
                    (sub, pred, obj),
                    Provenance(
                        source=f"inferred:rule:{rule.name}",
                        confidence=conf,
                        extractor="reasoner",
                        rule=rule.name,
                        premises=tuple(prem_keys),
                    ),
                )
            )
        return derived

    def validate(self, graph: KnowledgeGraph) -> list[ValidationIssue]:
        """Check the knowledge graph for logical contradictions and schema violations."""
        issues: list[ValidationIssue] = []
        ontology = graph.ontology

        # 1. Disjoint class violations
        for eid, entity in graph._entities.items():
            full_types = set(entity.types)
            for t in list(full_types):
                full_types.update(ontology.ancestors(t))
            sorted_types = sorted(full_types)
            seen_pairs: set[tuple[str, str]] = set()
            for i, t1 in enumerate(sorted_types):
                cdef = ontology.classes.get(t1)
                if cdef is None:
                    continue
                for t2 in sorted_types[i + 1 :]:
                    if t2 in cdef.disjoint_with:
                        pair = (min(t1, t2), max(t1, t2))
                        if pair not in seen_pairs:
                            seen_pairs.add(pair)
                            issues.append(
                                ValidationIssue(
                                    severity="error",
                                    code="disjoint_classes",
                                    message=(
                                        f"Entity {eid!r} belongs to disjoint classes "
                                        f"{pair[0]!r} and {pair[1]!r}"
                                    ),
                                    entities=(eid,),
                                )
                            )

        # 2. Temporal consistency on triples
        for key, triple in graph._triples.items():
            if (
                triple.valid_from is not None
                and triple.valid_until is not None
                and triple.valid_from > triple.valid_until
            ):
                issues.append(
                    ValidationIssue(
                        severity="error",
                        code="invalid_temporal_window",
                        message=(
                            f"Triple {key} has valid_from ({triple.valid_from}) > "
                            f"valid_until ({triple.valid_until})"
                        ),
                        triples=(key,),
                    )
                )

        # 3. Relation-level constraints: functional, asymmetric, domain, range
        for rel_name, rdef in ontology.relations.items():
            rel_keys = sorted(graph._by_p.get(rel_name, ()))
            if not rel_keys:
                continue

            if rdef.functional:
                by_subject: dict[str, list[Triple]] = defaultdict(list)
                for k in rel_keys:
                    by_subject[k[0]].append(graph._triples[k])
                for s, s_triples in by_subject.items():
                    if len(s_triples) <= 1:
                        continue
                    # Flag overlapping distinct values
                    conflicting: list[TripleKey] = []
                    for i, t1 in enumerate(s_triples):
                        for t2 in s_triples[i + 1 :]:
                            if t1.obj != t2.obj and _temporal_overlap(t1, t2):
                                if t1.key not in conflicting:
                                    conflicting.append(t1.key)
                                if t2.key not in conflicting:
                                    conflicting.append(t2.key)
                    if conflicting:
                        objs = sorted({k[2] for k in conflicting})
                        issues.append(
                            ValidationIssue(
                                severity="error",
                                code="functional_violation",
                                message=(
                                    f"Functional relation {rel_name!r} has multiple "
                                    f"concurrent values for {s!r}: {objs}"
                                ),
                                entities=(s,),
                                triples=tuple(conflicting),
                            )
                        )

            if rdef.asymmetric:
                reported: set[tuple[str, str]] = set()
                for s, p, o in rel_keys:
                    if (o, p, s) in graph._triples:
                        pair = (min(s, o), max(s, o))
                        if pair not in reported:
                            reported.add(pair)
                            t_keys = ((s, p, o),) if s == o else ((s, p, o), (o, p, s))
                            issues.append(
                                ValidationIssue(
                                    severity="error",
                                    code="asymmetry_violation",
                                    message=(
                                        f"Asymmetric relation {rel_name!r} holds in both "
                                        f"directions between {pair[0]!r} and {pair[1]!r}"
                                    ),
                                    entities=pair,
                                    triples=t_keys,
                                )
                            )

            if rdef.domain:
                for s, p, o in rel_keys:
                    ent = graph._entities.get(s)
                    ent_types = ent.types if ent else set()
                    if not any(ontology.is_subclass_of(t, rdef.domain) for t in ent_types):
                        has_disjoint = any(
                            ontology.are_disjoint(t, rdef.domain) for t in ent_types
                        )
                        severity = "error" if (ent_types and has_disjoint) else "warning"
                        issues.append(
                            ValidationIssue(
                                severity=severity,
                                code="domain_violation",
                                message=(
                                    f"Subject {s!r} of {rel_name!r} does not match "
                                    f"declared domain {rdef.domain!r} "
                                    f"(actual types: {sorted(ent_types)})"
                                ),
                                entities=(s,),
                                triples=((s, p, o),),
                            )
                        )

            if rdef.range:
                for s, p, o in rel_keys:
                    ent = graph._entities.get(o)
                    ent_types = ent.types if ent else set()
                    if not any(ontology.is_subclass_of(t, rdef.range) for t in ent_types):
                        has_disjoint = any(
                            ontology.are_disjoint(t, rdef.range) for t in ent_types
                        )
                        severity = "error" if (ent_types and has_disjoint) else "warning"
                        issues.append(
                            ValidationIssue(
                                severity=severity,
                                code="range_violation",
                                message=(
                                    f"Object {o!r} of {rel_name!r} does not match "
                                    f"declared range {rdef.range!r} "
                                    f"(actual types: {sorted(ent_types)})"
                                ),
                                entities=(o,),
                                triples=((s, p, o),),
                            )
                        )

        return issues

"""Ontology definitions: class hierarchies, relation semantics, and Horn inference rules."""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any, Iterable

from .models import normalize_id, normalize_label


@dataclass
class ClassDef:
    """Definition of a semantic class (entity type) in the ontology."""

    name: str
    label: str
    parents: set[str] = field(default_factory=set)
    disjoint_with: set[str] = field(default_factory=set)
    description: str = ""

    def to_dict(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "label": self.label,
            "parents": sorted(self.parents),
            "disjoint_with": sorted(self.disjoint_with),
            "description": self.description,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> ClassDef:
        return cls(
            name=data["name"],
            label=data.get("label", data["name"]),
            parents=set(data.get("parents", ())),
            disjoint_with=set(data.get("disjoint_with", ())),
            description=data.get("description", ""),
        )


@dataclass
class RelationDef:
    """Semantic properties and schema constraints for a relation (predicate)."""

    name: str
    label: str
    transitive: bool = False
    symmetric: bool = False
    asymmetric: bool = False
    functional: bool = False
    inverse_of: str | None = None
    sub_relation_of: set[str] = field(default_factory=set)
    domain: str | None = None
    range: str | None = None
    description: str = ""

    def to_dict(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "label": self.label,
            "transitive": self.transitive,
            "symmetric": self.symmetric,
            "asymmetric": self.asymmetric,
            "functional": self.functional,
            "inverse_of": self.inverse_of,
            "sub_relation_of": sorted(self.sub_relation_of),
            "domain": self.domain,
            "range": self.range,
            "description": self.description,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> RelationDef:
        return cls(
            name=data["name"],
            label=data.get("label", data["name"]),
            transitive=bool(data.get("transitive", False)),
            symmetric=bool(data.get("symmetric", False)),
            asymmetric=bool(data.get("asymmetric", False)),
            functional=bool(data.get("functional", False)),
            inverse_of=data.get("inverse_of"),
            sub_relation_of=set(data.get("sub_relation_of", ())),
            domain=data.get("domain"),
            range=data.get("range"),
            description=data.get("description", ""),
        )


@dataclass(frozen=True)
class InferenceRule:
    """A Horn/Datalog-style deductive rule: body patterns imply head pattern.

    Variables start with `?` (e.g. `"?x"`). All other strings are constants
    normalized into canonical IDs.
    """

    name: str
    body: tuple[tuple[str, str, str], ...]
    head: tuple[str, str, str]
    confidence_factor: float = 0.9
    distinct: tuple[tuple[str, str], ...] = ()
    description: str = ""

    def __post_init__(self) -> None:
        if not self.body:
            raise ValueError(f"InferenceRule {self.name!r} must have a non-empty body")
        if not (0.0 < self.confidence_factor <= 1.0):
            raise ValueError(
                f"confidence_factor must be in (0.0, 1.0], got {self.confidence_factor}"
            )
        norm_body = tuple(
            (
                s if s.startswith("?") else normalize_id(s),
                p if p.startswith("?") else normalize_id(p),
                o if o.startswith("?") else normalize_id(o),
            )
            for s, p, o in self.body
        )
        hs, hp, ho = self.head
        norm_head = (
            hs if hs.startswith("?") else normalize_id(hs),
            hp if hp.startswith("?") else normalize_id(hp),
            ho if ho.startswith("?") else normalize_id(ho),
        )
        object.__setattr__(self, "body", norm_body)
        object.__setattr__(self, "head", norm_head)
        object.__setattr__(
            self,
            "distinct",
            tuple((a, b) for a, b in self.distinct),
        )

    def to_dict(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "body": [list(t) for t in self.body],
            "head": list(self.head),
            "confidence_factor": self.confidence_factor,
            "distinct": [list(pair) for pair in self.distinct],
            "description": self.description,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> InferenceRule:
        return cls(
            name=data["name"],
            body=tuple(tuple(t) for t in data["body"]),
            head=tuple(data["head"]),
            confidence_factor=float(data.get("confidence_factor", 0.9)),
            distinct=tuple(tuple(p) for p in data.get("distinct", ())),
            description=data.get("description", ""),
        )


class Ontology:
    """Schema, taxonomy, relation properties, and custom deductive rules."""

    def __init__(self) -> None:
        self.classes: dict[str, ClassDef] = {}
        self.relations: dict[str, RelationDef] = {}
        self.rules: dict[str, InferenceRule] = {}

    def define_class(
        self,
        name: str,
        *,
        parents: Iterable[str] = (),
        disjoint_with: Iterable[str] = (),
        description: str = "",
    ) -> ClassDef:
        """Define or update a class in the taxonomy."""
        cid = normalize_id(name)
        label = normalize_label(name)
        cdef = self.classes.get(cid)
        if cdef is None:
            cdef = ClassDef(name=cid, label=label, description=description)
            self.classes[cid] = cdef
        elif description:
            cdef.description = description

        for parent in parents:
            pid = normalize_id(parent)
            if pid == cid:
                continue
            if pid not in self.classes:
                self.classes[pid] = ClassDef(name=pid, label=normalize_label(parent))
            cdef.parents.add(pid)

        for other in disjoint_with:
            oid = normalize_id(other)
            if oid == cid:
                continue
            if oid not in self.classes:
                self.classes[oid] = ClassDef(name=oid, label=normalize_label(other))
            cdef.disjoint_with.add(oid)
            self.classes[oid].disjoint_with.add(cid)

        return cdef

    def define_relation(
        self,
        name: str,
        *,
        transitive: bool = False,
        symmetric: bool = False,
        asymmetric: bool = False,
        functional: bool = False,
        inverse_of: str | None = None,
        sub_relation_of: Iterable[str] = (),
        domain: str | None = None,
        range: str | None = None,
        description: str = "",
    ) -> RelationDef:
        """Define or update a relation and its logical/schema properties."""
        if symmetric and asymmetric:
            raise ValueError(f"Relation {name!r} cannot be both symmetric and asymmetric")
        rid = normalize_id(name)
        label = normalize_label(name)

        norm_inv = normalize_id(inverse_of) if inverse_of else None
        norm_dom = normalize_id(domain) if domain else None
        norm_rng = normalize_id(range) if range else None
        norm_supers = {normalize_id(s) for s in sub_relation_of if normalize_id(s) != rid}

        if norm_dom and norm_dom not in self.classes:
            self.define_class(domain)  # type: ignore[arg-type]
        if norm_rng and norm_rng not in self.classes:
            self.define_class(range)  # type: ignore[arg-type]

        rdef = self.relations.get(rid)
        if rdef is None:
            rdef = RelationDef(
                name=rid,
                label=label,
                transitive=transitive,
                symmetric=symmetric,
                asymmetric=asymmetric,
                functional=functional,
                inverse_of=norm_inv,
                sub_relation_of=norm_supers,
                domain=norm_dom,
                range=norm_rng,
                description=description,
            )
            self.relations[rid] = rdef
        else:
            rdef.transitive = rdef.transitive or transitive
            rdef.symmetric = rdef.symmetric or symmetric
            rdef.asymmetric = rdef.asymmetric or asymmetric
            rdef.functional = rdef.functional or functional
            if norm_inv is not None:
                rdef.inverse_of = norm_inv
            rdef.sub_relation_of.update(norm_supers)
            if norm_dom is not None:
                rdef.domain = norm_dom
            if norm_rng is not None:
                rdef.range = norm_rng
            if description:
                rdef.description = description

        if norm_inv is not None and norm_inv != rid:
            inv_def = self.relations.get(norm_inv)
            if inv_def is None:
                inv_def = RelationDef(
                    name=norm_inv,
                    label=normalize_label(inverse_of or norm_inv),
                    inverse_of=rid,
                    domain=norm_rng,
                    range=norm_dom,
                )
                self.relations[norm_inv] = inv_def
            elif inv_def.inverse_of is None:
                inv_def.inverse_of = rid

        for sup in norm_supers:
            if sup not in self.relations:
                self.relations[sup] = RelationDef(name=sup, label=sup.replace("_", " "))

        return rdef

    def add_rule(self, rule: InferenceRule) -> None:
        """Register a custom Horn inference rule."""
        self.rules[rule.name] = rule

    def remove_rule(self, name: str) -> bool:
        """Remove a custom inference rule by name."""
        return self.rules.pop(name, None) is not None

    def ancestors(self, class_name: str) -> set[str]:
        """Return all ancestor classes of `class_name` (excluding itself)."""
        cid = normalize_id(class_name)
        visited: set[str] = set()
        stack = list(self.classes[cid].parents) if cid in self.classes else []
        while stack:
            curr = stack.pop()
            if curr in visited or curr == cid:
                continue
            visited.add(curr)
            cdef = self.classes.get(curr)
            if cdef is not None:
                stack.extend(cdef.parents)
        return visited

    def is_subclass_of(self, child: str, parent: str) -> bool:
        """Return True if `child` equals `parent` or inherits from `parent`."""
        cid = normalize_id(child)
        pid = normalize_id(parent)
        return cid == pid or pid in self.ancestors(cid)

    def are_disjoint(self, cls_a: str, cls_b: str) -> bool:
        """Return True if `cls_a` and `cls_b` (or any of their ancestors) are disjoint."""
        aid = normalize_id(cls_a)
        bid = normalize_id(cls_b)
        anc_a = self.ancestors(aid) | {aid}
        anc_b = self.ancestors(bid) | {bid}
        for ca in anc_a:
            cdef = self.classes.get(ca)
            if cdef is not None and (cdef.disjoint_with & anc_b):
                return True
        return False

    def super_relations(self, rel_name: str) -> set[str]:
        """Return all super-relations of `rel_name` (excluding itself)."""
        rid = normalize_id(rel_name)
        visited: set[str] = set()
        stack = list(self.relations[rid].sub_relation_of) if rid in self.relations else []
        while stack:
            curr = stack.pop()
            if curr in visited or curr == rid:
                continue
            visited.add(curr)
            rdef = self.relations.get(curr)
            if rdef is not None:
                stack.extend(rdef.sub_relation_of)
        return visited

    def to_dict(self) -> dict[str, Any]:
        return {
            "classes": {k: v.to_dict() for k, v in sorted(self.classes.items())},
            "relations": {k: v.to_dict() for k, v in sorted(self.relations.items())},
            "rules": {k: v.to_dict() for k, v in sorted(self.rules.items())},
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> Ontology:
        ont = cls()
        for k, v in data.get("classes", {}).items():
            ont.classes[k] = ClassDef.from_dict(v)
        for k, v in data.get("relations", {}).items():
            ont.relations[k] = RelationDef.from_dict(v)
        for k, v in data.get("rules", {}).items():
            ont.rules[k] = InferenceRule.from_dict(v)
        return ont

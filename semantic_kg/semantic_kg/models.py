"""Core data models for the semantic knowledge graph library."""

from __future__ import annotations

from dataclasses import dataclass, field
from datetime import datetime, timezone
import re
from typing import Any


TripleKey = tuple[str, str, str]

_NON_ALNUM_RE = re.compile(r"[^a-z0-9]+")
_WHITESPACE_RE = re.compile(r"\s+")


def utc_now_iso() -> str:
    """Return the current UTC timestamp in ISO-8601 format."""
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def normalize_id(text: str) -> str:
    """Normalize an entity or predicate string into a canonical snake_case ID."""
    cleaned = text.strip().lower()
    cleaned = _NON_ALNUM_RE.sub("_", cleaned).strip("_")
    if not cleaned:
        raise ValueError(f"Cannot normalize empty identifier from {text!r}")
    return cleaned


def normalize_label(text: str) -> str:
    """Normalize whitespace in a human-readable label."""
    return _WHITESPACE_RE.sub(" ", text.strip())


def combine_confidences_noisy_or(confidences: list[float]) -> float:
    """Combine independent evidence confidences via noisy-OR: 1 - prod(1 - c_i)."""
    if not confidences:
        return 0.0
    complement = 1.0
    for c in confidences:
        clamped = max(0.0, min(1.0, float(c)))
        if clamped >= 1.0:
            return 1.0
        complement *= 1.0 - clamped
    return round(1.0 - complement, 10)


@dataclass
class Provenance:
    """Tracks where a fact came from — either an explicit source or a rule derivation."""

    source: str
    confidence: float = 1.0
    extractor: str = "manual"
    timestamp: str = field(default_factory=utc_now_iso)
    evidence: str | None = None
    rule: str | None = None
    premises: tuple[TripleKey, ...] = ()

    def __post_init__(self) -> None:
        if not (0.0 < self.confidence <= 1.0):
            raise ValueError(f"Confidence must be in (0.0, 1.0], got {self.confidence}")
        self.premises = tuple(self.premises)

    @property
    def is_inferred(self) -> bool:
        return self.rule is not None

    def to_dict(self) -> dict[str, Any]:
        return {
            "source": self.source,
            "confidence": self.confidence,
            "extractor": self.extractor,
            "timestamp": self.timestamp,
            "evidence": self.evidence,
            "rule": self.rule,
            "premises": [list(p) for p in self.premises],
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> Provenance:
        return cls(
            source=data["source"],
            confidence=float(data.get("confidence", 1.0)),
            extractor=data.get("extractor", "manual"),
            timestamp=data.get("timestamp", utc_now_iso()),
            evidence=data.get("evidence"),
            rule=data.get("rule"),
            premises=tuple(tuple(p) for p in data.get("premises", ())),
        )


@dataclass
class Entity:
    """A node in the semantic knowledge graph."""

    id: str
    label: str
    types: set[str] = field(default_factory=set)
    aliases: set[str] = field(default_factory=set)
    attributes: dict[str, Any] = field(default_factory=dict)
    created_at: str = field(default_factory=utc_now_iso)
    updated_at: str = field(default_factory=utc_now_iso)

    def all_names(self) -> set[str]:
        """Return label plus all known aliases."""
        names = {self.label}
        names.update(self.aliases)
        return names

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "label": self.label,
            "types": sorted(self.types),
            "aliases": sorted(self.aliases),
            "attributes": dict(self.attributes),
            "created_at": self.created_at,
            "updated_at": self.updated_at,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> Entity:
        return cls(
            id=data["id"],
            label=data.get("label", data["id"]),
            types=set(data.get("types", ())),
            aliases=set(data.get("aliases", ())),
            attributes=dict(data.get("attributes", {})),
            created_at=data.get("created_at", utc_now_iso()),
            updated_at=data.get("updated_at", utc_now_iso()),
        )


@dataclass
class Triple:
    """A directed, labeled semantic fact `(subject, predicate, obj)` with provenance."""

    subject: str
    predicate: str
    obj: str
    asserted_provenances: list[Provenance] = field(default_factory=list)
    inferred_provenances: list[Provenance] = field(default_factory=list)
    valid_from: str | None = None
    valid_until: str | None = None
    metadata: dict[str, Any] = field(default_factory=dict)

    @property
    def key(self) -> TripleKey:
        return (self.subject, self.predicate, self.obj)

    @property
    def is_asserted(self) -> bool:
        return len(self.asserted_provenances) > 0

    @property
    def inferred(self) -> bool:
        """True if the triple exists solely via inference (not explicitly asserted)."""
        return len(self.asserted_provenances) == 0 and len(self.inferred_provenances) > 0

    @property
    def provenances(self) -> list[Provenance]:
        return [*self.asserted_provenances, *self.inferred_provenances]

    @property
    def confidence(self) -> float:
        """Aggregate confidence from asserted sources, or best derivation if inferred-only."""
        asserted_conf = combine_confidences_noisy_or(
            [p.confidence for p in self.asserted_provenances]
        )
        inferred_conf = max(
            (p.confidence for p in self.inferred_provenances),
            default=0.0,
        )
        if self.asserted_provenances:
            return max(asserted_conf, inferred_conf)
        return inferred_conf

    def is_valid_at(self, as_of: str | None) -> bool:
        """Check whether the triple is temporally valid at ISO date/timestamp `as_of`."""
        if as_of is None:
            return True
        if self.valid_from is not None and as_of < self.valid_from:
            return False
        if self.valid_until is not None and as_of > self.valid_until:
            return False
        return True

    def to_dict(self) -> dict[str, Any]:
        return {
            "subject": self.subject,
            "predicate": self.predicate,
            "obj": self.obj,
            "asserted_provenances": [p.to_dict() for p in self.asserted_provenances],
            "inferred_provenances": [p.to_dict() for p in self.inferred_provenances],
            "valid_from": self.valid_from,
            "valid_until": self.valid_until,
            "metadata": dict(self.metadata),
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> Triple:
        return cls(
            subject=data["subject"],
            predicate=data["predicate"],
            obj=data["obj"],
            asserted_provenances=[
                Provenance.from_dict(p) for p in data.get("asserted_provenances", ())
            ],
            inferred_provenances=[
                Provenance.from_dict(p) for p in data.get("inferred_provenances", ())
            ],
            valid_from=data.get("valid_from"),
            valid_until=data.get("valid_until"),
            metadata=dict(data.get("metadata", {})),
        )


@dataclass(frozen=True)
class ValidationIssue:
    """Represents a semantic inconsistency or schema constraint violation."""

    severity: str  # "error" or "warning"
    code: str
    message: str
    entities: tuple[str, ...] = ()
    triples: tuple[TripleKey, ...] = ()


@dataclass(frozen=True)
class PathStep:
    """One traversed edge along a semantic path."""

    subject: str
    predicate: str
    obj: str
    direction: str  # "forward" or "backward"
    confidence: float
    inferred: bool


@dataclass(frozen=True)
class SemanticPath:
    """A multi-hop path connecting two entities in the knowledge graph."""

    nodes: tuple[str, ...]
    steps: tuple[PathStep, ...]
    score: float

    @property
    def length(self) -> int:
        return len(self.steps)

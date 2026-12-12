"""Knowledge generation from unstructured text, structured records, rules, and link prediction."""

from __future__ import annotations

from abc import ABC, abstractmethod
from dataclasses import dataclass, field
import re
from typing import Any, Iterable, Sequence

from .graph import KnowledgeGraph
from .models import TripleKey, normalize_id, normalize_label


@dataclass
class ExtractedEntity:
    """An entity candidate discovered during knowledge extraction."""

    label: str
    types: set[str] = field(default_factory=set)
    aliases: set[str] = field(default_factory=set)
    attributes: dict[str, Any] = field(default_factory=dict)


@dataclass
class ExtractedFact:
    """A candidate semantic triple extracted from source material."""

    subject: str
    predicate: str
    obj: str
    confidence: float = 0.85
    evidence: str | None = None
    subject_types: set[str] = field(default_factory=set)
    object_types: set[str] = field(default_factory=set)


@dataclass
class ExtractionResult:
    """Structured output produced by a knowledge extractor."""

    entities: list[ExtractedEntity] = field(default_factory=list)
    facts: list[ExtractedFact] = field(default_factory=list)
    negated_statements: list[str] = field(default_factory=list)


@dataclass
class GenerationReport:
    """Summary of what was added to the knowledge graph during a generation call."""

    source: str
    entities_added: list[str] = field(default_factory=list)
    triples_added: list[TripleKey] = field(default_factory=list)
    inferred_triples_added: int = 0
    negated_skipped: list[str] = field(default_factory=list)


@dataclass
class RecordMapping:
    """Declarative mapping from structured dict records into entities and triples."""

    entity_type: str | None = None
    id_field: str | None = None
    label_field: str = "name"
    aliases_field: str | None = None
    attribute_fields: Sequence[str] = ()
    relations: dict[str, tuple[str, str | None]] = field(default_factory=dict)
    confidence: float = 1.0


class BaseExtractor(ABC):
    """Protocol for pluggable text-to-knowledge extractors (rule-based, NLP, or LLM)."""

    name: str = "custom_extractor"

    @abstractmethod
    def extract(self, text: str, graph: KnowledgeGraph | None = None) -> ExtractionResult:
        """Extract candidate entities and semantic facts from `text`."""


@dataclass(frozen=True)
class RelationPattern:
    """A regex extraction rule turning matched clauses into semantic triples."""

    regex: re.Pattern[str]
    predicate: str
    confidence: float = 0.85
    extra_predicates: tuple[str, ...] = ()
    subject_type: str | None = None
    object_type: str | None = None
    split_subjects: bool = True
    split_objects: bool = True
    swap_subject_object: bool = False


_ABBREV_RE = re.compile(
    r"\b(?:Dr|Mr|Mrs|Ms|Prof|Sr|Jr|St|Inc|Ltd|Co|Corp|vs|e\.g|i\.e|U\.S|U\.K)\.$",
    re.IGNORECASE,
)

_NEGATION_RE = re.compile(
    r"\b(?:does\s+not|do\s+not|did\s+not|is\s+not|are\s+not|was\s+not|were\s+not|"
    r"cannot|can't|doesn't|don't|didn't|isn't|aren't|wasn't|weren't|never|"
    r"no\s+longer|not\s+a|not\s+an)\b",
    re.IGNORECASE,
)

_PRONOUN_SUBJECT_RE = re.compile(
    r"^(?:He|She|It|They|This\s+(?:company|organization|service|system|drug|paper|model|tool|language))\b",
    re.IGNORECASE,
)

_APPOSITIVE_RE = re.compile(
    r"^([A-Z][A-Za-z0-9\-\.\s]{1,60}?),\s+(?:an?|the)\s+([A-Za-z][A-Za-z0-9\-\s]{1,45}?),\s+(.+)$"
)

_LEADING_ARTICLE_RE = re.compile(r"^(?:the|a|an)\s+", re.IGNORECASE)
_TRAILING_PUNCT_RE = re.compile(r"[\s\.,;:!?\"'()]+$")
_LEADING_PUNCT_RE = re.compile(r"^[\s\.,;:!?\"'()]+")

_STOP_PHRASES = {
    "it",
    "they",
    "he",
    "she",
    "this",
    "that",
    "these",
    "those",
    "there",
    "which",
    "who",
    "whom",
    "whose",
    "someone",
    "something",
}


def _split_sentences(text: str) -> list[str]:
    """Split text into sentences while respecting common abbreviations."""
    normalized = re.sub(r"\s+", " ", text.strip())
    if not normalized:
        return []
    raw_parts = re.split(r"(?<=[.!?;])\s+", normalized)
    sentences: list[str] = []
    buf = ""
    for part in raw_parts:
        part = part.strip()
        if not part:
            continue
        buf = f"{buf} {part}".strip() if buf else part
        if _ABBREV_RE.search(buf):
            continue
        sentences.append(buf)
        buf = ""
    if buf:
        sentences.append(buf)
    return sentences


def _clean_mention(raw: str) -> str:
    """Clean leading/trailing punctuation and articles from a candidate entity mention."""
    cleaned = _LEADING_PUNCT_RE.sub("", raw.strip())
    cleaned = _TRAILING_PUNCT_RE.sub("", cleaned)
    cleaned = _LEADING_ARTICLE_RE.sub("", cleaned).strip()
    cleaned = re.sub(r"\s+", " ", cleaned)
    return cleaned


def _split_conjunction(phrase: str) -> list[str]:
    """Split comma/and-separated entity lists while avoiding empty or trivial fragments."""
    cleaned = _TRAILING_PUNCT_RE.sub("", phrase.strip())
    if not cleaned:
        return []
    # Split on ", and ", ", ", or " and "
    parts = re.split(r",\s+and\s+|,\s+|\s+and\s+", cleaned)
    result: list[str] = []
    for part in parts:
        item = _clean_mention(part)
        if item and item.lower() not in _STOP_PHRASES and len(item) >= 2:
            result.append(item)
    return result


def _default_relation_patterns() -> list[RelationPattern]:
    """Build the default suite of English semantic extraction patterns."""
    # Subject and object captures allow rich noun phrases (names, numbers, hyphens, slashes)
    subj = r"(?P<subj>[A-Za-z0-9][A-Za-z0-9\-\.\'\/&\s]{0,60}?)"
    obj = r"(?P<obj>[A-Za-z0-9][A-Za-z0-9\-\.\'\/&,\s]{0,90}?)"

    specs: list[tuple[str, str, float, tuple[str, ...], str | None, str | None]] = [
        # Special composite role / geo patterns first
        (rf"^{subj}\s+(?:is|was)\s+the\s+capital\s+of\s+{obj}$", "capital_of", 0.95, ("located_in",), "city", "country"),
        (rf"^{subj}\s+(?:is|was)\s+(?:the\s+)?CEO\s+of\s+{obj}$", "ceo_of", 0.95, ("works_at",), "person", "organization"),
        (rf"^{subj}\s+(?:is|was)\s+(?:a|the)\s+(?:co-)?founder\s+of\s+{obj}$", "founded", 0.92, (), "person", "organization"),
        (rf"^{subj}\s+(?:is|was)\s+(?:located|based|headquartered|situated)\s+in\s+{obj}$", "located_in", 0.92, (), None, "location"),
        (rf"^{subj}\s+(?:is|are|was|were)\s+(?:a\s+)?part\s+of\s+{obj}$", "part_of", 0.90, (), None, None),
        (rf"^{subj}\s+(?:belongs|belonged)\s+to\s+{obj}$", "part_of", 0.88, (), None, None),
        (rf"^{subj}\s+(?:is|was)\s+a\s+member\s+of\s+{obj}$", "member_of", 0.90, (), None, None),
        (rf"^{subj}\s+(?:is|was)\s+a\s+subsidiary\s+of\s+{obj}$", "subsidiary_of", 0.92, ("part_of",), "organization", "organization"),
        (rf"^{subj}\s+(?:is|was)\s+implicated\s+in\s+{obj}$", "implicated_in", 0.90, (), None, None),
        (rf"^{subj}\s+(?:is|was)\s+associated\s+with\s+{obj}$", "associated_with", 0.85, (), None, None),
        (rf"^{subj}\s+(?:is|was)\s+born\s+in\s+{obj}$", "born_in", 0.92, (), "person", "location"),
        # Creation & authorship (active)
        (rf"^{subj}\s+created\s+{obj}$", "created", 0.90, (), None, None),
        (rf"^{subj}\s+invented\s+{obj}$", "invented", 0.90, ("created",), None, None),
        (rf"^{subj}\s+discovered\s+{obj}$", "discovered", 0.90, (), None, None),
        (rf"^{subj}\s+(?:co-)?founded\s+{obj}$", "founded", 0.92, (), None, "organization"),
        (rf"^{subj}\s+developed\s+{obj}$", "developed", 0.88, (), None, None),
        (rf"^{subj}\s+built\s+{obj}$", "built", 0.88, (), None, None),
        (rf"^{subj}\s+designed\s+{obj}$", "designed", 0.88, (), None, None),
        (rf"^{subj}\s+(?:wrote|authored)\s+{obj}$", "authored", 0.90, (), None, None),
        (rf"^{subj}\s+published\s+{obj}$", "published", 0.88, (), None, None),
        # Employment, ownership & collaboration
        (rf"^{subj}\s+(?:works|worked)\s+(?:at|for)\s+{obj}$", "works_at", 0.90, (), "person", "organization"),
        (rf"^{subj}\s+joined\s+{obj}$", "works_at", 0.85, (), "person", "organization"),
        (rf"^{subj}\s+(?:leads|led)\s+{obj}$", "leads", 0.88, (), None, None),
        (rf"^{subj}\s+(?:manages|managed)\s+{obj}$", "manages", 0.88, (), None, None),
        (rf"^{subj}\s+(?:owns|owned)\s+{obj}$", "owns", 0.88, (), None, None),
        (rf"^{subj}\s+(?:maintains|maintained)\s+{obj}$", "maintains", 0.88, (), None, None),
        (rf"^{subj}\s+acquired\s+{obj}$", "acquired", 0.90, (), "organization", "organization"),
        (rf"^{subj}\s+(?:collaborates|collaborated|works|worked)\s+with\s+{obj}$", "collaborates_with", 0.88, (), None, None),
        (rf"^{subj}\s+(?:advised|mentored)\s+{obj}$", "advised", 0.88, (), "person", "person"),
        (rf"^{subj}\s+(?:reports|reported)\s+to\s+{obj}$", "reports_to", 0.90, (), "person", "person"),
        (rf"^{subj}\s+(?:studied|graduated)\s+(?:at|from)\s+{obj}$", "studied_at", 0.88, (), "person", "organization"),
        (rf"^{subj}\s+(?:lives|lived)\s+in\s+{obj}$", "lives_in", 0.88, (), "person", "location"),
        # Software / architecture / dependency relations
        (rf"^{subj}\s+(?:depends|depended|relies|relied)\s+on\s+{obj}$", "depends_on", 0.92, (), None, None),
        (rf"^{subj}\s+(?:uses|used)\s+{obj}$", "uses", 0.85, (), None, None),
        (rf"^{subj}\s+(?:requires|required)\s+{obj}$", "requires", 0.88, ("depends_on",), None, None),
        (rf"^{subj}\s+(?:calls|called|invokes|invoked)\s+{obj}$", "calls", 0.88, ("depends_on",), None, None),
        (rf"^{subj}\s+(?:connects|connected)\s+to\s+{obj}$", "connects_to", 0.86, (), None, None),
        (rf"^{subj}\s+(?:runs|ran)\s+on\s+{obj}$", "runs_on", 0.88, ("depends_on",), None, None),
        # Biomedical & scientific relations
        (rf"^{subj}\s+(?:treats|treated|cures|cured)\s+{obj}$", "treats", 0.90, (), None, None),
        (rf"^{subj}\s+(?:inhibits|inhibited|blocks|blocked)\s+{obj}$", "inhibits", 0.90, (), None, None),
        (rf"^{subj}\s+(?:activates|activated)\s+{obj}$", "activates", 0.88, (), None, None),
        (rf"^{subj}\s+(?:targets|targeted)\s+{obj}$", "targets", 0.88, (), None, None),
        (rf"^{subj}\s+(?:causes|caused)\s+{obj}$", "causes", 0.88, (), None, None),
        (rf"^{subj}\s+(?:prevents|prevented)\s+{obj}$", "prevents", 0.88, (), None, None),
        (rf"^{subj}\s+(?:interacts|interacted)\s+with\s+{obj}$", "interacts_with", 0.88, (), None, None),
        (rf"^{subj}\s+(?:cites|cited)\s+{obj}$", "cites", 0.90, (), None, None),
        (rf"^{subj}\s+(?:extends|extended|improves|improved)\s+{obj}$", "extends", 0.86, (), None, None),
        (rf"^{subj}\s+(?:contains|contained|includes|included)\s+{obj}$", "contains", 0.85, (), None, None),
        (rf"^{subj}\s+(?:supports|supported|provides|provided)\s+{obj}$", "provides", 0.84, (), None, None),
        # General copula / taxonomy (must come after specific `is ...` patterns)
        (rf"^{subj}\s+(?:is|was|are|were)\s+(?:an?|the)\s+(?P<role>[A-Za-z][A-Za-z0-9\-\s]{{1,35}}?)\s+(?:at|in)\s+{obj}$", "__role_at__", 0.88, (), None, None),
        (rf"^{subj}\s+(?:is|was|are|were)\s+(?:an?)\s+{obj}$", "is_a", 0.90, (), None, None),
    ]

    passive_specs: list[tuple[str, str, float, tuple[str, ...]]] = [
        (rf"^{subj}\s+(?:was|were|is)\s+created\s+by\s+{obj}$", "created", 0.90, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+invented\s+by\s+{obj}$", "invented", 0.90, ("created",)),
        (rf"^{subj}\s+(?:was|were|is)\s+discovered\s+by\s+{obj}$", "discovered", 0.90, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+(?:co-)?founded\s+by\s+{obj}$", "founded", 0.90, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+(?:written|authored)\s+by\s+{obj}$", "authored", 0.90, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+developed\s+by\s+{obj}$", "developed", 0.88, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+maintained\s+by\s+{obj}$", "maintains", 0.88, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+owned\s+by\s+{obj}$", "owns", 0.88, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+managed\s+by\s+{obj}$", "manages", 0.88, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+acquired\s+by\s+{obj}$", "acquired", 0.90, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+treated\s+(?:by|with)\s+{obj}$", "treats", 0.88, ()),
        (rf"^{subj}\s+(?:was|were|is)\s+caused\s+by\s+{obj}$", "causes", 0.88, ()),
    ]

    patterns: list[RelationPattern] = []
    for regex_str, pred, conf, extra in passive_specs:
        patterns.append(
            RelationPattern(
                regex=re.compile(regex_str, re.IGNORECASE),
                predicate=pred,
                confidence=conf,
                extra_predicates=extra,
                swap_subject_object=True,
            )
        )
    for regex_str, pred, conf, extra, stype, otype in specs:
        patterns.append(
            RelationPattern(
                regex=re.compile(regex_str, re.IGNORECASE),
                predicate=pred,
                confidence=conf,
                extra_predicates=extra,
                subject_type=stype,
                object_type=otype,
            )
        )
    return patterns


class TextKnowledgeExtractor(BaseExtractor):
    """Rule- and pattern-based English text extractor with coreference & negation handling."""

    name = "text_extractor"

    def __init__(self, extra_patterns: Sequence[RelationPattern] = ()) -> None:
        self.patterns: list[RelationPattern] = [*extra_patterns, *_default_relation_patterns()]

    def register_pattern(
        self,
        regex_str: str,
        predicate: str,
        *,
        confidence: float = 0.85,
        extra_predicates: tuple[str, ...] = (),
        subject_type: str | None = None,
        object_type: str | None = None,
    ) -> None:
        """Register a custom extraction regex with named groups `(?P<subj>...)` and `(?P<obj>...)`."""
        self.patterns.insert(
            0,
            RelationPattern(
                regex=re.compile(regex_str, re.IGNORECASE),
                predicate=predicate,
                confidence=confidence,
                extra_predicates=extra_predicates,
                subject_type=subject_type,
                object_type=object_type,
            ),
        )

    def extract(self, text: str, graph: KnowledgeGraph | None = None) -> ExtractionResult:
        result = ExtractionResult()
        sentences = _split_sentences(text)
        last_subject: str | None = None

        for raw_sentence in sentences:
            sentence = _TRAILING_PUNCT_RE.sub("", raw_sentence.strip())
            if not sentence:
                continue

            # Resolve leading pronoun to most recent subject entity
            if last_subject is not None and _PRONOUN_SUBJECT_RE.match(sentence):
                sentence = _PRONOUN_SUBJECT_RE.sub(last_subject, sentence, count=1)

            # Skip negated sentences rather than asserting false positive triples
            if _NEGATION_RE.search(sentence):
                result.negated_statements.append(raw_sentence)
                continue

            # Extract appositives: "Ada Lovelace, a mathematician, designed Analytical Engine"
            appos = _APPOSITIVE_RE.match(sentence)
            if appos:
                subj_raw = _clean_mention(appos.group(1))
                role_raw = _clean_mention(appos.group(2))
                rest = appos.group(3).strip()
                if subj_raw and role_raw:
                    result.facts.append(
                        ExtractedFact(
                            subject=subj_raw,
                            predicate="is_a",
                            obj=role_raw,
                            confidence=0.90,
                            evidence=raw_sentence,
                        )
                    )
                    last_subject = subj_raw
                sentence = f"{subj_raw} {rest}"

            matched_any = False
            for pat in self.patterns:
                m = pat.regex.match(sentence)
                if not m:
                    continue

                raw_subj = m.group("subj")
                raw_obj = m.group("obj")
                subjects = _split_conjunction(raw_subj) if pat.split_subjects else [_clean_mention(raw_subj)]
                objects = _split_conjunction(raw_obj) if pat.split_objects else [_clean_mention(raw_obj)]
                if not subjects or not objects:
                    continue
                if pat.swap_subject_object:
                    # Keep the grammatical subject for pronoun coreference, but emit (agent, pred, patient)
                    grammatical_subject = subjects[0]
                    subjects, objects = objects, subjects
                else:
                    grammatical_subject = subjects[0]

                if pat.predicate == "__role_at__":
                    role = _clean_mention(m.group("role"))
                    for s in subjects:
                        if role:
                            result.facts.append(
                                ExtractedFact(
                                    subject=s,
                                    predicate="is_a",
                                    obj=role,
                                    confidence=pat.confidence,
                                    evidence=raw_sentence,
                                )
                            )
                        for o in objects:
                            result.facts.append(
                                ExtractedFact(
                                    subject=s,
                                    predicate="works_at",
                                    obj=o,
                                    confidence=pat.confidence,
                                    evidence=raw_sentence,
                                )
                            )
                    last_subject = subjects[0]
                    matched_any = True
                    break

                for s in subjects:
                    for o in objects:
                        if normalize_id(s) == normalize_id(o) and pat.predicate != "is_a":
                            continue
                        stypes = {pat.subject_type} if pat.subject_type else set()
                        otypes = {pat.object_type} if pat.object_type else set()
                        result.facts.append(
                            ExtractedFact(
                                subject=s,
                                predicate=pat.predicate,
                                obj=o,
                                confidence=pat.confidence,
                                evidence=raw_sentence,
                                subject_types=stypes,
                                object_types=otypes,
                            )
                        )
                        for extra_pred in pat.extra_predicates:
                            result.facts.append(
                                ExtractedFact(
                                    subject=s,
                                    predicate=extra_pred,
                                    obj=o,
                                    confidence=round(pat.confidence * 0.95, 4),
                                    evidence=raw_sentence,
                                    subject_types=stypes,
                                    object_types=otypes,
                                )
                            )

                last_subject = grammatical_subject
                matched_any = True
                break

            if not matched_any:
                # Even if no relation matched, remember a capitalized leading entity if clear
                lead = re.match(r"^([A-Z][A-Za-z0-9\-]+(?:\s+[A-Z][A-Za-z0-9\-]+){0,3})\b", sentence)
                if lead and lead.group(1).lower() not in _STOP_PHRASES:
                    last_subject = lead.group(1)

        return result


class KnowledgeGenerator:
    """High-level interface to generate & ingest knowledge into a KnowledgeGraph."""

    def __init__(
        self,
        graph: KnowledgeGraph,
        *,
        text_extractor: BaseExtractor | None = None,
    ) -> None:
        self.graph = graph
        self.text_extractor: BaseExtractor = (
            text_extractor if text_extractor is not None else TextKnowledgeExtractor()
        )

    def from_text(
        self,
        text: str,
        *,
        source: str = "text",
        extractor: BaseExtractor | None = None,
        run_reasoner: bool | None = None,
    ) -> GenerationReport:
        """Extract entities and semantic facts from unstructured text and insert into graph."""
        active_extractor = extractor if extractor is not None else self.text_extractor
        extracted = active_extractor.extract(text, self.graph)
        report = GenerationReport(
            source=source,
            negated_skipped=list(extracted.negated_statements),
        )

        prev_auto = self.graph.auto_reason
        self.graph.auto_reason = False
        try:
            for ent in extracted.entities:
                existed = self.graph.has_entity(ent.label)
                added = self.graph.add_entity(
                    ent.label,
                    label=ent.label,
                    types=ent.types,
                    aliases=ent.aliases,
                    attributes=ent.attributes,
                    source=source,
                )
                if not existed:
                    report.entities_added.append(added.id)

            for fact in extracted.facts:
                pred = normalize_id(fact.predicate)
                subj_existed = self.graph.has_entity(fact.subject)
                subj_ent = self.graph.add_entity(
                    fact.subject,
                    label=fact.subject if not subj_existed else None,
                    types=fact.subject_types,
                    source=source,
                )
                if not subj_existed:
                    report.entities_added.append(subj_ent.id)

                if pred != "is_a":
                    obj_existed = self.graph.has_entity(fact.obj)
                    obj_ent = self.graph.add_entity(
                        fact.obj,
                        label=fact.obj if not obj_existed else None,
                        types=fact.object_types,
                        source=source,
                    )
                    if not obj_existed:
                        report.entities_added.append(obj_ent.id)

                triple = self.graph.add_triple(
                    subj_ent.id,
                    pred,
                    fact.obj if pred == "is_a" else obj_ent.id,
                    confidence=fact.confidence,
                    source=source,
                    extractor=active_extractor.name,
                    evidence=fact.evidence,
                )
                if triple.key not in report.triples_added:
                    report.triples_added.append(triple.key)
        finally:
            self.graph.auto_reason = prev_auto

        should_reason = self.graph.auto_reason if run_reasoner is None else run_reasoner
        if should_reason:
            report.inferred_triples_added = self.graph.reason()

        return report

    def from_records(
        self,
        records: Iterable[dict[str, Any]],
        mapping: RecordMapping,
        *,
        source: str = "structured_records",
        run_reasoner: bool | None = None,
    ) -> GenerationReport:
        """Ingest structured dictionary/JSON records using a declarative `RecordMapping`."""
        report = GenerationReport(source=source)
        prev_auto = self.graph.auto_reason
        self.graph.auto_reason = False
        try:
            for rec in records:
                raw_label = str(rec.get(mapping.label_field, "")).strip()
                raw_id = str(rec[mapping.id_field]).strip() if mapping.id_field and mapping.id_field in rec else None
                if not raw_label and not raw_id:
                    continue
                label = raw_label or raw_id or ""

                aliases: list[str] = []
                if mapping.aliases_field and mapping.aliases_field in rec:
                    val = rec[mapping.aliases_field]
                    if isinstance(val, str):
                        aliases = [val]
                    elif isinstance(val, Iterable):
                        aliases = [str(a) for a in val]

                attrs = {
                    k: rec[k]
                    for k in mapping.attribute_fields
                    if k in rec and rec[k] is not None
                }
                types = [mapping.entity_type] if mapping.entity_type else []

                lookup_key = raw_id if raw_id is not None else label
                existed = self.graph.has_entity(lookup_key)
                ent = self.graph.add_entity(
                    label,
                    label=label,
                    entity_id=raw_id,
                    types=types,
                    aliases=aliases,
                    attributes=attrs,
                    source=source,
                )
                if not existed:
                    report.entities_added.append(ent.id)

                for field_name, (predicate, target_type) in mapping.relations.items():
                    raw_val = rec.get(field_name)
                    if raw_val is None:
                        continue
                    targets = (
                        list(raw_val)
                        if isinstance(raw_val, (list, tuple, set))
                        else [raw_val]
                    )
                    for target in targets:
                        if target is None or target == "":
                            continue
                        if isinstance(target, dict):
                            t_id = str(target.get("id", "")).strip() or None
                            t_label = str(target.get("label") or target.get("name") or t_id or "").strip()
                        else:
                            t_id = None
                            t_label = str(target).strip()
                        if not t_label:
                            continue

                        pred = normalize_id(predicate)
                        if pred == "is_a":
                            triple = self.graph.add_triple(
                                ent.id,
                                "is_a",
                                t_label,
                                confidence=mapping.confidence,
                                source=source,
                                extractor="structured_ingestor",
                            )
                        else:
                            t_lookup = t_id if t_id is not None else t_label
                            t_existed = self.graph.has_entity(t_lookup)
                            t_ent = self.graph.add_entity(
                                t_label,
                                label=t_label if not t_existed else None,
                                entity_id=t_id,
                                types=[target_type] if target_type else (),
                                source=source,
                            )
                            if not t_existed:
                                report.entities_added.append(t_ent.id)
                            triple = self.graph.add_triple(
                                ent.id,
                                pred,
                                t_ent.id,
                                confidence=mapping.confidence,
                                source=source,
                                extractor="structured_ingestor",
                            )
                        if triple.key not in report.triples_added:
                            report.triples_added.append(triple.key)
        finally:
            self.graph.auto_reason = prev_auto

        should_reason = self.graph.auto_reason if run_reasoner is None else run_reasoner
        if should_reason:
            report.inferred_triples_added = self.graph.reason()
        return report

    def from_triples(
        self,
        triples: Iterable[tuple[str, str, str]],
        *,
        source: str = "triple_import",
        confidence: float = 1.0,
        run_reasoner: bool | None = None,
    ) -> GenerationReport:
        """Ingest raw `(subject, predicate, obj)` tuples in batch."""
        report = GenerationReport(source=source)
        prev_auto = self.graph.auto_reason
        self.graph.auto_reason = False
        try:
            for s, p, o in triples:
                s_existed = self.graph.has_entity(s)
                pred = normalize_id(p)
                o_existed = True if pred == "is_a" else self.graph.has_entity(o)
                triple = self.graph.add_triple(
                    s,
                    pred,
                    o,
                    confidence=confidence,
                    source=source,
                    extractor="triple_import",
                )
                if not s_existed and triple.subject not in report.entities_added:
                    report.entities_added.append(triple.subject)
                if not o_existed and triple.obj not in report.entities_added:
                    report.entities_added.append(triple.obj)
                report.triples_added.append(triple.key)
        finally:
            self.graph.auto_reason = prev_auto

        should_reason = self.graph.auto_reason if run_reasoner is None else run_reasoner
        if should_reason:
            report.inferred_triples_added = self.graph.reason()
        return report

    def generate_inferred(self) -> int:
        """Generate new knowledge via ontology axioms and deductive Horn rules."""
        return self.graph.reason()

    def generate_predicted_links(
        self,
        *,
        predicate: str,
        method: str = "adamic_adar",
        top_k: int = 10,
        min_score: float = 0.2,
        commit: bool = False,
        source: str = "link_predictor",
    ) -> list[tuple[str, str, str, float]]:
        """Predict candidate missing edges and optionally commit them to the graph."""
        from .analytics import GraphAnalytics

        predictions = GraphAnalytics(self.graph).predict_links(
            predicate=predicate,
            method=method,
            top_k=top_k,
        )
        filtered = [p for p in predictions if p[3] >= min_score]
        if commit and filtered:
            max_score = max(p[3] for p in filtered)
            prev_auto = self.graph.auto_reason
            self.graph.auto_reason = False
            try:
                for s, p, o, score in filtered:
                    # Normalize link score into a calibrated confidence in (0.3, 0.85]
                    norm_conf = round(0.3 + 0.55 * (score / max(max_score, 1e-9)), 4)
                    self.graph.add_triple(
                        s,
                        p,
                        o,
                        confidence=min(0.85, max(0.3, norm_conf)),
                        source=source,
                        extractor=f"link_predictor:{method}",
                        metadata={"raw_prediction_score": score},
                    )
            finally:
                self.graph.auto_reason = prev_auto
            if self.graph.auto_reason:
                self.graph.reason()
        return filtered

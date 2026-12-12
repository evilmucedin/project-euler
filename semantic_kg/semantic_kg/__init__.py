"""semantic_kg: A zero-dependency Python library for semantic knowledge graphs."""

from .analytics import GraphAnalytics, GraphRAGContext, SemanticSearch
from .generator import (
    BaseExtractor,
    ExtractedEntity,
    ExtractedFact,
    ExtractionResult,
    GenerationReport,
    KnowledgeGenerator,
    RecordMapping,
    RelationPattern,
    TextKnowledgeExtractor,
)
from .graph import KnowledgeGraph
from .io import (
    from_json,
    load_json,
    save_json,
    to_dot,
    to_json,
    to_markdown,
    to_ntriples,
    to_turtle,
)
from .models import (
    Entity,
    PathStep,
    Provenance,
    SemanticPath,
    Triple,
    TripleKey,
    ValidationIssue,
    normalize_id,
)
from .ontology import ClassDef, InferenceRule, Ontology, RelationDef
from .query import QueryEngine
from .reasoner import Reasoner

__all__ = [
    "BaseExtractor",
    "ClassDef",
    "Entity",
    "ExtractedEntity",
    "ExtractedFact",
    "ExtractionResult",
    "GenerationReport",
    "GraphAnalytics",
    "GraphRAGContext",
    "InferenceRule",
    "KnowledgeGenerator",
    "KnowledgeGraph",
    "Ontology",
    "PathStep",
    "Provenance",
    "QueryEngine",
    "Reasoner",
    "RecordMapping",
    "RelationDef",
    "RelationPattern",
    "SemanticPath",
    "SemanticSearch",
    "TextKnowledgeExtractor",
    "Triple",
    "TripleKey",
    "ValidationIssue",
    "from_json",
    "load_json",
    "normalize_id",
    "save_json",
    "to_dot",
    "to_json",
    "to_markdown",
    "to_ntriples",
    "to_turtle",
]

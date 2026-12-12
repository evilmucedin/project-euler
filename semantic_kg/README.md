# `semantic_kg` — Semantic Knowledge Graph Library in Python

A zero-dependency Python 3.10+ library for **generating**, **maintaining**, **reasoning over**, **querying**, and **evaluating** semantic knowledge graphs.

## Why Knowledge Graphs?

Unlike flat tables or plain keyword search, a semantic knowledge graph links entities through typed, provenance-backed relationships and logical rules:

- **Multi-hop discovery & GraphRAG**: answer questions whose target entity shares zero keywords with the prompt by propagating relevance along semantic links (verified quantitatively in `tests/test_quality_benchmarks.py`).
- **Deductive knowledge generation**: infer new facts automatically via ontologies (class hierarchies, transitive/symmetric/inverse/sub-relations) and custom Horn/Datalog rules — with full recursive proof trees.
- **Safe live updates (DRed Truth Maintenance)**: when a fact is deleted or a source document is retracted, inferred consequences that depended solely on it are automatically retracted while facts supported by an alternative derivation survive with updated confidence.
- **Consistency & contradiction detection**: flag disjoint class conflicts, concurrent functional-relation collisions (while allowing non-overlapping historical timelines), asymmetry violations, and domain/range mismatches.

## Architecture

| Module | Responsibility |
| --- | --- |
| `semantic_kg/models.py` | `Entity`, `Triple`, `Provenance`, `ValidationIssue`, `SemanticPath`, noisy-OR confidence aggregation |
| `semantic_kg/ontology.py` | `Ontology`, `ClassDef`, `RelationDef`, `InferenceRule` (Horn/Datalog rules with `distinct` guards) |
| `semantic_kg/graph.py` | `KnowledgeGraph` with 6-index triple store (`S/P/O/SP/PO/SO`), alias resolution, entity merging, temporal windows, snapshots & diffs |
| `semantic_kg/reasoner.py` | Forward-chaining `Reasoner`, DRed Truth Maintenance System (cycle-safe retraction + re-derivation), ontology validator |
| `semantic_kg/generator.py` | `KnowledgeGenerator`, `TextKnowledgeExtractor` (active/passive voice, appositives, coreference, conjunctions, negation filtering), `RecordMapping` structured ingestion, pluggable `BaseExtractor` protocol, predictive link generation |
| `semantic_kg/query.py` | `QueryEngine` (SPARQL-style `?var` conjunctive queries, `OPTIONAL`, filters, aggregations, shortest/top-K semantic paths, natural-language explanations, k-hop subgraph extraction) |
| `semantic_kg/analytics.py` | `GraphAnalytics` (PageRank, Personalized PageRank, centrality, community detection, 4 link predictors including semantic `relation_path`, `quality_report`) & `SemanticSearch` (hybrid BM25 + spreading activation + `GraphRAGContext`) |
| `semantic_kg/io.py` | Lossless JSON save/load, W3C N-Triples, Turtle, Graphviz DOT, and Markdown exports |

## Quick Start

```python
from semantic_kg import InferenceRule, KnowledgeGenerator, KnowledgeGraph, Ontology

ont = Ontology()
ont.define_relation("depends_on", transitive=True)
ont.define_relation("calls", sub_relation_of=["depends_on"])
ont.define_relation("owns", inverse_of="owned_by")
ont.add_rule(
    InferenceRule(
        name="team_impacted",
        body=(("?svc", "depends_on", "?dep"), ("?svc", "owned_by", "?team")),
        head=("?team", "impacted_by", "?dep"),
    )
)

kg = KnowledgeGraph(name="topology", ontology=ont)
gen = KnowledgeGenerator(kg)
gen.from_text(
    "Checkout Service calls Payments Service. "
    "Payments Service depends on Ledger DB. "
    "Checkout Service is owned by Team Checkout.",
    source="arch_doc",
)

# Transitive + Horn-rule inference happened automatically:
assert kg.has_triple("Team Checkout", "impacted_by", "Ledger DB")

# Explain why (recursive proof tree with sources):
proof = kg.explain_triple("Team Checkout", "impacted_by", "Ledger DB")

# Remove an outdated dependency — DRed automatically retracts stale inferences:
kg.remove_triple("Payments Service", "depends_on", "Ledger DB")
assert not kg.has_triple("Team Checkout", "impacted_by", "Ledger DB")
```

## Running Tests & Demo

No third-party dependencies are required — everything runs on the Python standard library:

```sh
# Run the full test suite (unit tests, real-world use cases, and quality benchmarks)
python3 -m unittest discover -s semantic_kg/tests -t semantic_kg -v

# Run the end-to-end interactive demo
python3 semantic_kg/examples/demo.py
```

### What the Tests Cover

- `tests/test_core_crud.py` — Entity/triple CRUD, 6-index consistency invariants, noisy-OR multi-source confidence, temporal validity, entity merging, snapshots & diffs.
- `tests/test_ontology_reasoning.py` — Class hierarchies, transitive/symmetric/inverse/sub-relations, Horn rules, DRed cascading retraction, alternative-derivation survival, cyclic-support immunity, recursive proof trees, and contradiction detection.
- `tests/test_knowledge_generation.py` — Active & passive text extraction, appositives, pronoun coreference, conjunction splitting, negation skipping, alias linking, custom patterns, pluggable extractors, structured record ingestion, and predictive link generation.
- `tests/test_query_and_search.py` — Multi-hop conjunctive queries, filters, `OPTIONAL`, aggregations, path finding, connection explanations, subgraph extraction, and GraphRAG context building.
- `tests/test_analytics_and_io.py` — PageRank, Personalized PageRank, community detection, semantic `relation_path` link prediction, quality health report, lossless JSON round-trip, N-Triples, Turtle, DOT, and Markdown.
- `tests/test_use_cases.py` — Four end-to-end domain scenarios demonstrating practical utility:
  1. Scientific literature & cross-disciplinary discovery
  2. Microservices outage blast-radius analysis & safe DB migration
  3. Biomedical drug repurposing, safety conflicts & retracted-paper cleanup
  4. Dynamic organizational knowledge base built from memos + GraphRAG
- `tests/test_quality_benchmarks.py` — Quantitative quality verification:
  1. Text extraction Precision / Recall / F1 on a gold-standard corpus
  2. Multi-hop GraphRAG hybrid search vs flat BM25 keyword search (MRR & Recall@3)
  3. Held-out link prediction Hits@1 & MRR
  4. 120-step randomized DRed truth-maintenance fuzz test verified against a from-scratch oracle
  5. 2,000+ triple scalability & latency benchmark

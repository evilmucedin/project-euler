"""Runnable end-to-end showcase of the semantic_kg library."""

from __future__ import annotations

from pathlib import Path
import sys

# Allow running directly as `python3 semantic_kg/examples/demo.py`
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from semantic_kg import (
    InferenceRule,
    KnowledgeGenerator,
    KnowledgeGraph,
    Ontology,
    to_dot,
)


def main() -> None:
    # 1. Define a compact semantic ontology + custom Horn rule
    ont = Ontology()
    ont.define_class("Person", disjoint_with=["Organization", "System"])
    ont.define_class("Engineer", parents=["Person"])
    ont.define_relation("depends_on", transitive=True)
    ont.define_relation("calls", sub_relation_of=["depends_on"])
    ont.define_relation("located_in", transitive=True)
    ont.add_rule(
        InferenceRule(
            name="oncall_impacted_by_dependency",
            body=(
                ("?svc", "depends_on", "?dep"),
                ("?eng", "maintains", "?svc"),
            ),
            head=("?eng", "impacted_by", "?dep"),
            confidence_factor=0.95,
            description="An engineer maintaining a service is impacted by its transitive dependencies.",
        )
    )

    kg = KnowledgeGraph(name="engineering_demo", ontology=ont)
    gen = KnowledgeGenerator(kg)

    # 2. Generate knowledge directly from natural-language notes
    notes = (
        "Elena, an engineer, maintains Checkout API. "
        "Checkout API calls Payments Service. "
        "Payments Service depends on Ledger DB. "
        "Ledger DB runs on US-East Cluster. "
        "US-East Cluster is located in Virginia. "
        "Virginia is located in United States. "
        "Search Service does not depend on Ledger DB."
    )
    report = gen.from_text(notes, source="architecture_notes")
    print("=== Knowledge Generation ===")
    print(f"Entities added: {len(report.entities_added)}")
    print(f"Asserted triples added: {len(report.triples_added)}")
    print(f"Inferred triples generated: {report.inferred_triples_added}")
    print(f"Negated statements safely skipped: {report.negated_skipped}")

    # 3. Query & explain inferred knowledge
    print("\n=== Multi-Hop Inferred Fact & Proof Tree ===")
    proof = kg.explain_triple("Elena", "impacted_by", "Ledger DB")
    print(f"Fact: {proof['readable']} (confidence={proof['confidence']:.3f})")
    for deriv in proof["derivations"]:
        print(f"  Derived via rule: {deriv['rule']}")
        for prem in deriv["premises"]:
            print(f"    Premise: {prem['readable']} (asserted={prem['asserted']})")

    # 4. GraphRAG context retrieval
    print("\n=== GraphRAG Context Retrieval ===")
    ctx = kg.retrieve_context("Who is impacted if Ledger DB fails?", top_entities=5)
    print(ctx.to_prompt_text())

    # 5. Live data removal + automatic DRed truth maintenance
    print("\n=== Live Migration (Remove Old Dependency) ===")
    kg.remove_triple("Payments Service", "depends_on", "Ledger DB")
    kg.add_triple("Payments Service", "depends_on", "New Ledger DB", source="migration_plan")
    print(
        f"Elena still impacted by Ledger DB? {kg.has_triple('Elena', 'impacted_by', 'Ledger DB')}"
    )
    print(
        f"Elena now impacted by New Ledger DB? {kg.has_triple('Elena', 'impacted_by', 'New Ledger DB')}"
    )

    # 6. Quality audit + DOT export preview
    print("\n=== Quality Audit ===")
    audit = kg.quality_report()
    print(
        f"Health score: {audit['health_score']} | "
        f"Errors: {audit['validation_errors']} | "
        f"Entities: {audit['entity_count']} | Triples: {audit['triple_count']}"
    )
    print("\n=== Graphviz DOT Preview ===")
    print(to_dot(kg).splitlines()[0], "... (", len(to_dot(kg).splitlines()), "lines )")


if __name__ == "__main__":
    main()

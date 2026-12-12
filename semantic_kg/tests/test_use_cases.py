"""End-to-end real-world use-case tests demonstrating WHY semantic knowledge graphs are useful.

Each test tells a complete practical story:
1. Scientific Literature & Research Discovery (multi-hop queries, cross-field bridges, collaborator recommendation)
2. Software Architecture Blast-Radius & Incident Response (transitive dependencies, SPOF detection, safe migration)
3. Biomedical Drug Repurposing & Clinical Safety (Horn-rule hypothesis generation, explainability, paper retraction)
4. Dynamic Company Knowledge Base & GraphRAG (generating a KG from text memos, answering multi-hop questions, live updates)
"""

from __future__ import annotations

import unittest

from semantic_kg import (
    InferenceRule,
    KnowledgeGenerator,
    KnowledgeGraph,
    Ontology,
    RecordMapping,
)


class TestRealWorldUseCases(unittest.TestCase):
    def test_use_case_1_scientific_research_discovery(self) -> None:
        """Discover hidden connections, multi-hop experts, and likely future collaborators."""
        ont = Ontology()
        ont.define_class("Researcher", parents=["Person"])
        ont.define_relation("coauthored_with", symmetric=True)
        ont.define_relation("cites", transitive=False)
        ont.add_rule(
            InferenceRule(
                name="shared_paper_coauthor",
                body=(("?a", "authored", "?paper"), ("?b", "authored", "?paper")),
                head=("?a", "coauthored_with", "?b"),
                confidence_factor=1.0,
                distinct=(("?a", "?b"),),
            )
        )
        ont.add_rule(
            InferenceRule(
                name="researcher_topic_expertise",
                body=(("?a", "authored", "?paper"), ("?paper", "about", "?topic")),
                head=("?a", "expert_in", "?topic"),
                confidence_factor=0.95,
            )
        )

        kg = KnowledgeGraph(name="research_kg", ontology=ont)
        gen = KnowledgeGenerator(kg)

        papers = [
            {
                "id": "p_attention",
                "title": "Attention Is All You Need",
                "authors": ["Ashish Vaswani", "Noam Shazeer"],
                "topics": ["Transformers", "Sequence Modeling"],
                "cites": [],
            },
            {
                "id": "p_alphafold",
                "title": "AlphaFold 2",
                "authors": ["John Jumper", "Demis Hassabis"],
                "topics": ["Protein Folding", "Transformers"],
                "cites": ["p_attention"],
            },
            {
                "id": "p_esm",
                "title": "ESM-2 Language Models for Proteins",
                "authors": ["Alexander Rives", "John Jumper"],
                "topics": ["Protein Folding", "Language Models"],
                "cites": ["p_attention", "p_alphafold"],
            },
            {
                "id": "p_gnn_drug",
                "title": "Graph Networks for Molecular Design",
                "authors": ["Regina Barzilay", "Alexander Rives"],
                "topics": ["Drug Discovery", "Graph Neural Networks"],
                "cites": ["p_esm"],
            },
        ]
        gen.from_records(
            papers,
            RecordMapping(
                entity_type="Paper",
                id_field="id",
                label_field="title",
                relations={
                    "authors": ("has_author", "Researcher"),
                    "topics": ("about", "Topic"),
                    "cites": ("cites", "Paper"),
                },
            ),
            source="arxiv_catalog",
        )
        # Define inverse so has_author automatically implies authored!
        ont.define_relation("has_author", inverse_of="authored")
        kg.reason()

        # 1. Reasoner automatically inferred expertise and co-authorship!
        self.assertTrue(kg.has_triple("John Jumper", "coauthored_with", "Alexander Rives"))
        self.assertTrue(kg.has_triple("Regina Barzilay", "expert_in", "Drug Discovery"))

        # 2. Multi-hop query: find researchers whose work builds (in 2 citation hops) on Attention
        downstream = kg.query(
            [
                ("?researcher", "authored", "?paper"),
                ("?paper", "cites", "?mid"),
                ("?mid", "cites", "p_attention"),
            ]
        )
        self.assertIn("regina_barzilay", {r["?researcher"] for r in downstream})

        # 3. Cross-disciplinary bridge explanation: how does Vaswani connect to Drug Discovery?
        bridge = kg.explain_connection("Ashish Vaswani", "Drug Discovery", max_hops=5, directed=False)
        self.assertIn("Ashish Vaswani", bridge)
        self.assertIn("Drug Discovery", bridge)
        self.assertNotIn("No connection found", bridge)

        # 4. Collaborator recommendation via link prediction: Demis Hassabis & Alexander Rives
        #    share John Jumper, Protein Folding, and AlphaFold citations!
        recs = kg.predict_links("Demis Hassabis", predicate="coauthored_with", method="adamic_adar", top_k=5)
        recommended_ids = [r[2] for r in recs]
        self.assertIn("alexander_rives", recommended_ids)

    def test_use_case_2_microservices_blast_radius_and_safe_migration(self) -> None:
        """Analyze outage blast radius, detect single points of failure, and simulate DB migration."""
        ont = Ontology()
        ont.define_relation("depends_on", transitive=True)
        ont.define_relation("calls", sub_relation_of=["depends_on"])
        ont.define_relation("reads_from", sub_relation_of=["depends_on"])
        ont.add_rule(
            InferenceRule(
                name="team_impacted_by_dependency",
                body=(
                    ("?svc", "depends_on", "?dep"),
                    ("?svc", "owned_by", "?team"),
                ),
                head=("?team", "impacted_by", "?dep"),
                confidence_factor=1.0,
            )
        )

        kg = KnowledgeGraph(name="prod_topology", ontology=ont)
        # Architecture topology
        kg.add_triple("Web Storefront", "calls", "Checkout Service")
        kg.add_triple("Mobile App", "calls", "Checkout Service")
        kg.add_triple("Checkout Service", "calls", "Payments Service")
        kg.add_triple("Checkout Service", "calls", "Inventory Service")
        kg.add_triple("Payments Service", "reads_from", "Legacy Ledger DB")
        kg.add_triple("Inventory Service", "reads_from", "Legacy Ledger DB")
        kg.add_triple("Analytics Pipeline", "reads_from", "Legacy Ledger DB")

        kg.add_triple("Web Storefront", "owned_by", "Team Storefront")
        kg.add_triple("Mobile App", "owned_by", "Team Mobile")
        kg.add_triple("Checkout Service", "owned_by", "Team Checkout")
        kg.add_triple("Payments Service", "owned_by", "Team Payments")
        kg.add_triple("Inventory Service", "owned_by", "Team Inventory")
        kg.add_triple("Analytics Pipeline", "owned_by", "Team Data")

        # 1. Blast-radius query: if Legacy Ledger DB goes down, WHICH services and teams are impacted?
        impacted_services = {
            r["?svc"] for r in kg.query([("?svc", "depends_on", "Legacy Ledger DB")])
        }
        self.assertEqual(
            impacted_services,
            {
                "web_storefront",
                "mobile_app",
                "checkout_service",
                "payments_service",
                "inventory_service",
                "analytics_pipeline",
            },
        )
        impacted_teams = {
            r["?team"] for r in kg.query([("?team", "impacted_by", "Legacy Ledger DB")])
        }
        self.assertEqual(len(impacted_teams), 6)

        # 2. Centrality pinpoints Legacy Ledger DB as the #1 single point of failure!
        pr = kg.pagerank(predicates=["depends_on"])
        top_spof = next(iter(pr.keys()))
        self.assertEqual(top_spof, "legacy_ledger_db")

        # 3. What-if snapshot: migrate Payments and Inventory off Legacy Ledger DB to New Ledger DB
        before_migration = kg.snapshot()
        kg.remove_triple("Payments Service", "reads_from", "Legacy Ledger DB")
        kg.remove_triple("Inventory Service", "reads_from", "Legacy Ledger DB")
        kg.add_triple("Payments Service", "reads_from", "New Ledger DB")
        kg.add_triple("Inventory Service", "reads_from", "New Ledger DB")

        # DRed TMS automatically recalculated transitive blast radius!
        remaining_legacy_blast = {
            r["?svc"] for r in kg.query([("?svc", "depends_on", "Legacy Ledger DB")])
        }
        self.assertEqual(remaining_legacy_blast, {"analytics_pipeline"})
        remaining_legacy_teams = {
            r["?team"] for r in kg.query([("?team", "impacted_by", "Legacy Ledger DB")])
        }
        self.assertEqual(remaining_legacy_teams, {"team_data"})

        # And Web Storefront is now cleanly routed to New Ledger DB
        self.assertTrue(kg.has_triple("Web Storefront", "depends_on", "New Ledger DB"))
        self.assertFalse(kg.has_triple("Web Storefront", "depends_on", "Legacy Ledger DB"))

        # Rollback works if we were only simulating
        kg.restore(before_migration)
        self.assertTrue(kg.has_triple("Web Storefront", "depends_on", "Legacy Ledger DB"))

    def test_use_case_3_biomedical_drug_repurposing_and_retraction(self) -> None:
        """Generate mechanistic drug-repurposing candidates with proofs, and react to retracted papers."""
        ont = Ontology()
        ont.define_class("Drug", disjoint_with=["Disease", "Protein"])
        ont.define_class("Disease", disjoint_with=["Protein"])
        ont.add_rule(
            InferenceRule(
                name="mechanistic_repurposing",
                body=(
                    ("?drug", "inhibits", "?protein"),
                    ("?protein", "implicated_in", "?disease"),
                ),
                head=("?drug", "candidate_treatment_for", "?disease"),
                confidence_factor=0.85,
            )
        )
        ont.add_rule(
            InferenceRule(
                name="safety_conflict_flag",
                body=(
                    ("?drug", "candidate_treatment_for", "?disease"),
                    ("?drug", "contraindicated_for", "?disease"),
                ),
                head=("?drug", "has_safety_conflict_for", "?disease"),
                confidence_factor=1.0,
            )
        )

        kg = KnowledgeGraph(name="biomed_kg", ontology=ont)
        kg.add_entity("Imatinib", types={"Drug"})
        kg.add_entity("Drug X", types={"Drug"})
        kg.add_entity("BCR-ABL", types={"Protein"})
        kg.add_entity("Protein Z", types={"Protein"})
        kg.add_entity("CML", types={"Disease"})
        kg.add_entity("Condition Y", types={"Disease"})

        kg.add_triple("Imatinib", "inhibits", "BCR-ABL", confidence=0.98, source="drugbank")
        kg.add_triple("BCR-ABL", "implicated_in", "CML", confidence=0.95, source="curated_omim")

        kg.add_triple("Drug X", "inhibits", "Protein Z", confidence=0.80, source="assay_2025")
        kg.add_triple("Protein Z", "implicated_in", "Condition Y", confidence=0.75, source="preprint_99")
        kg.add_triple("Drug X", "contraindicated_for", "Condition Y", confidence=0.95, source="fda_label")

        # 1. Both mechanistic candidates were generated automatically
        self.assertTrue(kg.has_triple("Imatinib", "candidate_treatment_for", "CML"))
        self.assertTrue(kg.has_triple("Drug X", "candidate_treatment_for", "Condition Y"))

        # 2. Safety conflict rule flagged Drug X automatically!
        self.assertTrue(kg.has_triple("Drug X", "has_safety_conflict_for", "Condition Y"))
        self.assertFalse(kg.has_triple("Imatinib", "has_safety_conflict_for", "CML"))

        # 3. Full mechanistic proof explains WHY Imatinib is a candidate for CML
        proof = kg.explain_triple("Imatinib", "candidate_treatment_for", "CML")
        self.assertEqual(proof["derivations"][0]["rule"], "mechanistic_repurposing")

        # 4. Suppose preprint_99 is later retracted for bad data -> DRed TMS cleans up BOTH
        #    the candidate treatment AND the downstream safety conflict automatically!
        kg.retract_source("preprint_99")
        self.assertFalse(kg.has_triple("Protein Z", "implicated_in", "Condition Y"))
        self.assertFalse(kg.has_triple("Drug X", "candidate_treatment_for", "Condition Y"))
        self.assertFalse(kg.has_triple("Drug X", "has_safety_conflict_for", "Condition Y"))
        # Unrelated validated discovery remains intact
        self.assertTrue(kg.has_triple("Imatinib", "candidate_treatment_for", "CML"))

    def test_use_case_4_dynamic_org_kb_from_text_and_graphrag(self) -> None:
        """Build a live org KG directly from text memos, answer GraphRAG queries, and handle org changes."""
        ont = Ontology()
        ont.define_relation("located_in", transitive=True)
        ont.add_rule(
            InferenceRule(
                name="project_escalation_contact",
                body=(
                    ("?person", "leads", "?project"),
                    ("?person", "reports_to", "?manager"),
                ),
                head=("?manager", "escalation_contact_for", "?project"),
                confidence_factor=0.95,
            )
        )

        kg = KnowledgeGraph(name="org_kb", ontology=ont)
        gen = KnowledgeGenerator(kg)

        memo = (
            "Elena Rostova leads Project Aurora. "
            "She reports to Marcus Vance. "
            "Project Aurora depends on Vector Index. "
            "Vector Index runs on GPU Cluster West. "
            "GPU Cluster West is located in Oregon. "
            "Oregon is located in United States."
        )
        gen.from_text(memo, source="q1_org_memo")

        # 1. Multi-hop inferred knowledge immediately available
        self.assertTrue(kg.has_triple("Marcus Vance", "escalation_contact_for", "Project Aurora"))
        self.assertTrue(kg.has_triple("GPU Cluster West", "located_in", "United States"))

        # 2. GraphRAG retrieves a focused multi-hop context connecting Project Aurora and Marcus Vance
        ctx = kg.retrieve_context("Who is the escalation contact for Project Aurora?", top_entities=5)
        prompt = ctx.to_prompt_text()
        self.assertIn("Marcus Vance", prompt)
        self.assertIn("Elena Rostova", prompt)
        self.assertIn("escalation contact for", prompt)

        # 3. Org change: Elena moves off Project Aurora; Priya Nair takes over and reports to Samira Chen
        kg.remove_triple("Elena Rostova", "leads", "Project Aurora")
        gen.from_text(
            "Priya Nair leads Project Aurora. She reports to Samira Chen.",
            source="q2_org_update",
        )

        # Old escalation contact automatically retracted; new escalation contact automatically inferred!
        self.assertFalse(kg.has_triple("Marcus Vance", "escalation_contact_for", "Project Aurora"))
        self.assertTrue(kg.has_triple("Samira Chen", "escalation_contact_for", "Project Aurora"))

        updated_ctx = kg.retrieve_context("Who handles escalations for Project Aurora?", top_entities=6)
        updated_prompt = updated_ctx.to_prompt_text()
        self.assertIn("Samira Chen", updated_prompt)
        self.assertNotIn("Marcus Vance escalation contact for Project Aurora", updated_prompt)


if __name__ == "__main__":
    unittest.main()

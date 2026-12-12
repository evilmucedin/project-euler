"""Tests for ontology axioms, Horn rules, DRed truth maintenance, proofs, and validation."""

from __future__ import annotations

import unittest

from semantic_kg import InferenceRule, KnowledgeGraph, Ontology


class TestOntologyAndReasoning(unittest.TestCase):
    def test_class_hierarchy_and_relation_axioms(self) -> None:
        ont = Ontology()
        ont.define_class("Person")
        ont.define_class("Scientist", parents=["Person"])
        ont.define_class("Physicist", parents=["Scientist"])

        ont.define_relation("located_in", transitive=True)
        ont.define_relation("collaborates_with", symmetric=True)
        ont.define_relation("advised", inverse_of="advised_by")
        ont.define_relation("ceo_of", sub_relation_of=["leads", "works_at"])

        kg = KnowledgeGraph(ontology=ont)
        kg.add_entity("Marie Curie", types={"Physicist"})
        kg.add_triple("Sorbonne", "located_in", "Paris")
        kg.add_triple("Paris", "located_in", "France")
        kg.add_triple("France", "located_in", "Europe")
        kg.add_triple("Marie Curie", "collaborates_with", "Pierre Curie")
        kg.add_triple("Henri Becquerel", "advised", "Marie Curie")
        kg.add_triple("Jane Doe", "ceo_of", "Quantum Labs")

        # Subclass inheritance
        self.assertTrue(kg.has_triple("Marie Curie", "is_a", "scientist"))
        self.assertTrue(kg.has_triple("Marie Curie", "is_a", "person"))
        self.assertEqual(
            kg.entity_types("Marie Curie"), {"physicist", "scientist", "person"}
        )

        # Transitive closure (3 hops)
        self.assertTrue(kg.has_triple("Sorbonne", "located_in", "France"))
        self.assertTrue(kg.has_triple("Sorbonne", "located_in", "Europe"))
        self.assertTrue(kg.has_triple("Paris", "located_in", "Europe"))
        self.assertTrue(kg.get_triple("Sorbonne", "located_in", "Europe").inferred)  # type: ignore[union-attr]

        # Symmetric & inverse & sub-relation
        self.assertTrue(kg.has_triple("Pierre Curie", "collaborates_with", "Marie Curie"))
        self.assertTrue(kg.has_triple("Marie Curie", "advised_by", "Henri Becquerel"))
        self.assertTrue(kg.has_triple("Jane Doe", "leads", "Quantum Labs"))
        self.assertTrue(kg.has_triple("Jane Doe", "works_at", "Quantum Labs"))

    def test_custom_horn_rule_and_distinct_guard(self) -> None:
        ont = Ontology()
        ont.add_rule(
            InferenceRule(
                name="colleague_rule",
                body=(
                    ("?a", "works_at", "?org"),
                    ("?b", "works_at", "?org"),
                ),
                head=("?a", "colleague_of", "?b"),
                confidence_factor=0.9,
                distinct=(("?a", "?b"),),
                description="Two distinct people working at the same organization are colleagues.",
            )
        )
        kg = KnowledgeGraph(ontology=ont)
        kg.add_triple("Alice", "works_at", "OpenLab", confidence=0.9)
        kg.add_triple("Bob", "works_at", "OpenLab", confidence=0.8)

        self.assertTrue(kg.has_triple("Alice", "colleague_of", "Bob"))
        self.assertTrue(kg.has_triple("Bob", "colleague_of", "Alice"))
        # Distinct guard prevents self-colleague inference
        self.assertFalse(kg.has_triple("Alice", "colleague_of", "Alice"))

        t = kg.get_triple("Alice", "colleague_of", "Bob")
        assert t is not None
        # 0.9 * 0.9 * 0.8 = 0.648
        self.assertAlmostEqual(t.confidence, 0.648, places=5)

    def test_dred_truth_maintenance_cascading_retraction(self) -> None:
        ont = Ontology()
        ont.define_relation("depends_on", transitive=True)
        kg = KnowledgeGraph(ontology=ont)

        kg.add_triple("Frontend", "depends_on", "API")
        kg.add_triple("API", "depends_on", "Auth Service")
        kg.add_triple("Auth Service", "depends_on", "Users DB")

        self.assertTrue(kg.has_triple("Frontend", "depends_on", "Users DB"))

        # Remove middle link -> cascading retraction removes Frontend -> Users DB and API -> Users DB
        kg.remove_triple("API", "depends_on", "Auth Service")
        self.assertFalse(kg.has_triple("Frontend", "depends_on", "Auth Service"))
        self.assertFalse(kg.has_triple("Frontend", "depends_on", "Users DB"))
        self.assertFalse(kg.has_triple("API", "depends_on", "Users DB"))
        # Remaining asserted edges stay intact
        self.assertTrue(kg.has_triple("Frontend", "depends_on", "API"))
        self.assertTrue(kg.has_triple("Auth Service", "depends_on", "Users DB"))

    def test_dred_alternative_derivation_survives_retraction(self) -> None:
        ont = Ontology()
        ont.define_relation("depends_on", transitive=True)
        kg = KnowledgeGraph(ontology=ont)

        # Diamond dependency: Frontend reaches Users DB via TWO paths (API and Billing)
        kg.add_triple("Frontend", "depends_on", "API", confidence=0.9)
        kg.add_triple("API", "depends_on", "Users DB", confidence=0.9)
        kg.add_triple("Frontend", "depends_on", "Billing", confidence=0.7)
        kg.add_triple("Billing", "depends_on", "Users DB", confidence=0.8)

        # Initially max derivation confidence is 0.9 * 0.9 = 0.81
        dep = kg.get_triple("Frontend", "depends_on", "Users DB")
        assert dep is not None
        self.assertAlmostEqual(dep.confidence, 0.81, places=5)

        # Remove the API -> Users DB link: Frontend -> Users DB must SURVIVE via Billing!
        kg.remove_triple("API", "depends_on", "Users DB")
        dep_after = kg.get_triple("Frontend", "depends_on", "Users DB")
        self.assertIsNotNone(dep_after)
        assert dep_after is not None
        self.assertTrue(dep_after.inferred)
        # Confidence updates accurately to the surviving path: 0.7 * 0.8 = 0.56
        self.assertAlmostEqual(dep_after.confidence, 0.56, places=5)

        # Now remove the second path too -> Frontend -> Users DB must disappear completely
        kg.remove_triple("Billing", "depends_on", "Users DB")
        self.assertFalse(kg.has_triple("Frontend", "depends_on", "Users DB"))

    def test_dred_prevents_phantom_cyclic_support(self) -> None:
        """Removing a symmetric or inverse edge must retract both directions cleanly."""
        ont = Ontology()
        ont.define_relation("similar_to", symmetric=True)
        ont.define_relation("manages", inverse_of="managed_by")
        kg = KnowledgeGraph(ontology=ont)

        kg.add_triple("Model A", "similar_to", "Model B")
        self.assertTrue(kg.has_triple("Model B", "similar_to", "Model A"))

        # Remove asserted edge: both directions must vanish (no cyclic mutual support!)
        kg.remove_triple("Model A", "similar_to", "Model B")
        self.assertFalse(kg.has_triple("Model A", "similar_to", "Model B"))
        self.assertFalse(kg.has_triple("Model B", "similar_to", "Model A"))

        kg.add_triple("Alice", "manages", "Bob")
        self.assertTrue(kg.has_triple("Bob", "managed_by", "Alice"))
        kg.remove_triple("Alice", "manages", "Bob")
        self.assertFalse(kg.has_triple("Alice", "manages", "Bob"))
        self.assertFalse(kg.has_triple("Bob", "managed_by", "Alice"))

    def test_explain_triple_builds_recursive_proof_tree(self) -> None:
        ont = Ontology()
        ont.add_rule(
            InferenceRule(
                name="drug_candidate",
                body=(
                    ("?drug", "inhibits", "?target"),
                    ("?target", "implicated_in", "?disease"),
                ),
                head=("?drug", "candidate_for", "?disease"),
                confidence_factor=0.85,
            )
        )
        kg = KnowledgeGraph(ontology=ont)
        kg.add_triple(
            "Imatinib",
            "inhibits",
            "BCR-ABL",
            source="drugbank",
            evidence="Imatinib selectively inhibits BCR-ABL tyrosine kinase.",
        )
        kg.add_triple(
            "BCR-ABL",
            "implicated_in",
            "CML",
            source="pubmed_1234",
            evidence="BCR-ABL fusion drives chronic myeloid leukemia.",
        )

        proof = kg.explain_triple("Imatinib", "candidate_for", "CML")
        self.assertTrue(proof["found"])
        self.assertFalse(proof["asserted"])
        self.assertEqual(len(proof["derivations"]), 1)
        deriv = proof["derivations"][0]
        self.assertEqual(deriv["rule"], "drug_candidate")
        self.assertEqual(len(deriv["premises"]), 2)
        premise_sources = {
            s["source"]
            for p in deriv["premises"]
            for s in p["sources"]
        }
        self.assertEqual(premise_sources, {"drugbank", "pubmed_1234"})

    def test_ontology_validation_detects_all_contradictions(self) -> None:
        ont = Ontology()
        ont.define_class("Person", disjoint_with=["Organization"])
        ont.define_class("Engineer", parents=["Person"])
        ont.define_class("Company", parents=["Organization"])
        ont.define_relation("born_in", functional=True, domain="Person", range="City")
        ont.define_relation("parent_of", asymmetric=True, domain="Person", range="Person")

        kg = KnowledgeGraph(ontology=ont)
        # 1. Disjoint class violation (inherited: Engineer < Person disjoint Organization > Company)
        kg.add_entity("Entity X", types={"Engineer", "Company"})

        # 2. Functional violation (two concurrent birthplaces)
        kg.add_entity("Alice", types={"Person"})
        kg.add_entity("Paris", types={"City"})
        kg.add_entity("London", types={"City"})
        kg.add_triple("Alice", "born_in", "Paris")
        kg.add_triple("Alice", "born_in", "London")

        # 3. Valid non-overlapping temporal functional relation (should NOT trigger violation!)
        ont.define_relation("ceo_of", functional=True)
        kg.add_triple("Bob", "ceo_of", "OldCo", valid_from="2015-01-01", valid_until="2019-12-31")
        kg.add_triple("Bob", "ceo_of", "NewCo", valid_from="2020-01-01")

        # 4. Asymmetry violation
        kg.add_entity("Carol", types={"Person"})
        kg.add_entity("Dave", types={"Person"})
        kg.add_triple("Carol", "parent_of", "Dave")
        kg.add_triple("Dave", "parent_of", "Carol")

        # 5. Domain violation (Company born_in Paris -> disjoint with Person => error)
        kg.add_entity("Acme", types={"Company"})
        kg.add_triple("Acme", "born_in", "Paris")

        # 6. Invalid temporal window
        kg.add_triple(
            "Carol", "works_at", "Acme", valid_from="2025-01-01", valid_until="2020-01-01"
        )

        issues = kg.validate()
        codes = {i.code for i in issues}
        self.assertIn("disjoint_classes", codes)
        self.assertIn("functional_violation", codes)
        self.assertIn("asymmetry_violation", codes)
        self.assertIn("domain_violation", codes)
        self.assertIn("invalid_temporal_window", codes)

        # Ensure non-overlapping temporal ceo_of did NOT raise functional_violation
        func_issues = [i for i in issues if i.code == "functional_violation"]
        self.assertEqual(len(func_issues), 1)
        self.assertEqual(func_issues[0].entities, ("alice",))


if __name__ == "__main__":
    unittest.main()

"""Tests for knowledge generation from raw text, structured records, and link prediction."""

from __future__ import annotations

import unittest

from semantic_kg import (
    BaseExtractor,
    ExtractedEntity,
    ExtractedFact,
    ExtractionResult,
    KnowledgeGenerator,
    KnowledgeGraph,
    Ontology,
    RecordMapping,
    TextKnowledgeExtractor,
)


class TestKnowledgeGeneration(unittest.TestCase):
    def test_text_extraction_coreference_appositives_conjunctions_and_negation(self) -> None:
        ont = Ontology()
        ont.define_relation("located_in", transitive=True)
        kg = KnowledgeGraph(ontology=ont)
        gen = KnowledgeGenerator(kg)

        text = (
            "Ada Lovelace, a mathematician, designed the Analytical Engine. "
            "She collaborated with Charles Babbage. "
            "Paris is the capital of France. "
            "France is located in Europe. "
            "Checkout Service depends on Auth DB, Redis Cache, and Billing API. "
            "Aspirin does not treat viral infections."
        )
        report = gen.from_text(text, source="intro_doc")

        # Appositive + main verb
        self.assertTrue(kg.has_triple("Ada Lovelace", "is_a", "mathematician"))
        self.assertTrue(kg.has_triple("Ada Lovelace", "designed", "Analytical Engine"))

        # Coreference ("She" -> Ada Lovelace)
        self.assertTrue(kg.has_triple("Ada Lovelace", "collaborates_with", "Charles Babbage"))

        # Composite pattern + ontology transitive inference (Paris -> France -> Europe)
        self.assertTrue(kg.has_triple("Paris", "capital_of", "France"))
        self.assertTrue(kg.has_triple("Paris", "located_in", "France"))
        self.assertTrue(kg.has_triple("Paris", "located_in", "Europe"))
        self.assertGreater(report.inferred_triples_added, 0)

        # Conjunction splitting
        self.assertTrue(kg.has_triple("Checkout Service", "depends_on", "Auth DB"))
        self.assertTrue(kg.has_triple("Checkout Service", "depends_on", "Redis Cache"))
        self.assertTrue(kg.has_triple("Checkout Service", "depends_on", "Billing API"))

        # Negation was NOT falsely asserted
        self.assertFalse(kg.has_triple("Aspirin", "treats", "Viral Infections"))
        self.assertEqual(len(report.negated_skipped), 1)
        self.assertIn("Aspirin", report.negated_skipped[0])

    def test_passive_voice_extraction_and_coreference(self) -> None:
        kg = KnowledgeGraph()
        gen = KnowledgeGenerator(kg)
        text = (
            "Python was created by Guido van Rossum. "
            "It is a programming language. "
            "Radium was discovered by Marie Curie."
        )
        gen.from_text(text, source="passive_doc")
        self.assertTrue(kg.has_triple("Guido van Rossum", "created", "Python"))
        self.assertTrue(kg.has_triple("Python", "is_a", "programming_language"))
        self.assertTrue(kg.has_triple("Marie Curie", "discovered", "Radium"))

    def test_alias_linking_avoids_duplicate_entities_during_extraction(self) -> None:
        kg = KnowledgeGraph()
        kg.add_entity("Albert Einstein", types={"Physicist"}, aliases={"Einstein"})
        gen = KnowledgeGenerator(kg)

        gen.from_text("Einstein worked at Princeton University.", source="bio")
        self.assertEqual(kg.entity_count, 2)  # Albert Einstein + Princeton University (no duplicate!)
        self.assertTrue(kg.has_triple("Albert Einstein", "works_at", "Princeton University"))

    def test_custom_pattern_registration_and_pluggable_extractor(self) -> None:
        kg = KnowledgeGraph()
        extractor = TextKnowledgeExtractor()
        extractor.register_pattern(
            r"^(?P<subj>[A-Za-z0-9\s]+?)\s+orbits\s+(?P<obj>[A-Za-z0-9\s]+?)$",
            "orbits",
            confidence=0.95,
            subject_type="celestial_body",
            object_type="celestial_body",
        )
        gen = KnowledgeGenerator(kg, text_extractor=extractor)
        gen.from_text("Earth orbits the Sun. Moon orbits Earth.", source="astronomy")

        self.assertTrue(kg.has_triple("Earth", "orbits", "Sun"))
        self.assertTrue(kg.has_triple("Moon", "orbits", "Earth"))

        # Pluggable custom extractor (e.g., wrapping an LLM or external NLP service)
        class MockLLMExtractor(BaseExtractor):
            name = "mock_llm"

            def extract(self, text: str, graph: KnowledgeGraph | None = None) -> ExtractionResult:
                return ExtractionResult(
                    entities=[
                        ExtractedEntity(label="Mars", types={"Planet"}, attributes={"moons": 2})
                    ],
                    facts=[
                        ExtractedFact("Mars", "orbits", "Sun", confidence=0.99, evidence=text)
                    ],
                )

        gen.from_text("Red planet fact.", source="llm_call", extractor=MockLLMExtractor())
        self.assertTrue(kg.has_triple("Mars", "orbits", "Sun"))
        self.assertEqual(kg.get_entity("Mars").attributes["moons"], 2)  # type: ignore[union-attr]

    def test_structured_record_ingestion(self) -> None:
        kg = KnowledgeGraph()
        gen = KnowledgeGenerator(kg)

        records = [
            {
                "id": "svc_checkout",
                "name": "Checkout Service",
                "aliases": ["Checkout"],
                "tier": 1,
                "owner": "Payments Team",
                "dependencies": ["Auth Service", "Orders DB"],
            },
            {
                "id": "svc_auth",
                "name": "Auth Service",
                "tier": 1,
                "owner": "Identity Team",
                "dependencies": ["Users DB"],
            },
        ]
        mapping = RecordMapping(
            entity_type="Service",
            id_field="id",
            label_field="name",
            aliases_field="aliases",
            attribute_fields=("tier",),
            relations={
                "owner": ("owned_by", "Team"),
                "dependencies": ("depends_on", "Service"),
            },
        )
        report = gen.from_records(records, mapping, source="service_catalog")

        self.assertIn("svc_checkout", report.entities_added)
        self.assertEqual(kg.get_entity("Checkout").id, "svc_checkout")  # type: ignore[union-attr]
        self.assertEqual(kg.get_entity("svc_checkout").attributes["tier"], 1)  # type: ignore[union-attr]
        self.assertTrue(kg.has_triple("svc_checkout", "owned_by", "Payments Team"))
        self.assertTrue(kg.has_triple("svc_checkout", "depends_on", "Auth Service"))
        self.assertTrue(kg.has_triple("svc_auth", "depends_on", "Users DB"))

    def test_predictive_knowledge_generation_commit(self) -> None:
        kg = KnowledgeGraph()
        # Two dense triangles sharing neighbors -> strong Adamic-Adar prediction between Alice & Dave
        for a, b in [
            ("Alice", "Bob"),
            ("Alice", "Carol"),
            ("Alice", "Eve"),
            ("Dave", "Bob"),
            ("Dave", "Carol"),
            ("Dave", "Eve"),
        ]:
            kg.add_triple(a, "collaborates_with", b)

        gen = KnowledgeGenerator(kg)
        preds = gen.generate_predicted_links(
            predicate="collaborates_with",
            method="adamic_adar",
            top_k=3,
            commit=True,
        )
        self.assertTrue(any({p[0], p[2]} == {"alice", "dave"} for p in preds))
        # Committed with calibrated confidence and predictor provenance
        t = kg.get_triple("alice", "collaborates_with", "dave") or kg.get_triple(
            "dave", "collaborates_with", "alice"
        )
        self.assertIsNotNone(t)
        assert t is not None
        self.assertTrue(0.3 <= t.confidence <= 0.85)
        self.assertEqual(t.asserted_provenances[0].source, "link_predictor")


if __name__ == "__main__":
    unittest.main()

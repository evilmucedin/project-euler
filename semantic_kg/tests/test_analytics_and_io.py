"""Tests for graph analytics, community detection, link prediction, quality report, and I/O."""

from __future__ import annotations

from pathlib import Path
import tempfile
import unittest

from semantic_kg import (
    GraphAnalytics,
    InferenceRule,
    KnowledgeGraph,
    Ontology,
    from_json,
    load_json,
    save_json,
    to_dot,
    to_json,
    to_markdown,
    to_ntriples,
    to_turtle,
)


class TestAnalyticsAndIO(unittest.TestCase):
    def test_pagerank_and_personalized_pagerank(self) -> None:
        kg = KnowledgeGraph()
        # Hub-and-spoke: every satellite points to Core DB
        for svc in ("API", "Checkout", "Search", "Billing", "Analytics"):
            kg.add_triple(svc, "depends_on", "Core DB")
        kg.add_triple("Core DB", "runs_on", "Storage Cluster")

        pr = kg.pagerank()
        self.assertAlmostEqual(sum(pr.values()), 1.0, places=4)
        # Core DB and Storage Cluster should be the top-ranked nodes
        top_two = list(pr.keys())[:2]
        self.assertEqual(set(top_two), {"core_db", "storage_cluster"})

        # Personalized PageRank seeded on Checkout activates Core DB strongly
        ppr = GraphAnalytics(kg).personalized_pagerank(["Checkout"])
        self.assertGreater(ppr["core_db"], ppr["storage_cluster"])
        self.assertGreater(ppr["checkout"], ppr["search"])

    def test_community_detection_recovers_planted_clusters(self) -> None:
        kg = KnowledgeGraph()
        # Two dense cliques bridged by one weak edge
        cluster_a = ["A1", "A2", "A3", "A4"]
        cluster_b = ["B1", "B2", "B3", "B4"]
        for i, u in enumerate(cluster_a):
            for v in cluster_a[i + 1 :]:
                kg.add_triple(u, "works_with", v, confidence=1.0)
        for i, u in enumerate(cluster_b):
            for v in cluster_b[i + 1 :]:
                kg.add_triple(u, "works_with", v, confidence=1.0)
        kg.add_triple("A1", "works_with", "B1", confidence=0.1)

        communities = GraphAnalytics(kg).detect_communities(seed=7)
        self.assertEqual(len(communities), 2)
        comm_sets = [c for c in communities]
        self.assertIn({"a1", "a2", "a3", "a4"}, comm_sets)
        self.assertIn({"b1", "b2", "b3", "b4"}, comm_sets)

    def test_relation_path_semantic_link_prediction(self) -> None:
        kg = KnowledgeGraph()
        # Pattern: whenever Person works_at Company and Company located_in Country,
        # Person pays_tax_in Country.
        training_examples = [
            ("Alice", "Acme", "Germany"),
            ("Bob", "BetaCorp", "France"),
            ("Carol", "GammaInc", "Japan"),
            ("Dave", "DeltaLtd", "Canada"),
        ]
        for person, company, country in training_examples:
            kg.add_triple(person, "works_at", company)
            kg.add_triple(company, "located_in", country)
            kg.add_triple(person, "pays_tax_in", country)

        # Held-out entity: Eve works at Epsilon which is located in Italy (missing pays_tax_in!)
        kg.add_triple("Eve", "works_at", "Epsilon")
        kg.add_triple("Epsilon", "located_in", "Italy")

        preds = kg.predict_links("Eve", predicate="pays_tax_in", method="relation_path", top_k=3)
        self.assertGreater(len(preds), 0)
        self.assertEqual(preds[0][:3], ("eve", "pays_tax_in", "italy"))

    def test_quality_report_reflects_graph_health(self) -> None:
        ont = Ontology()
        ont.define_class("Person", disjoint_with=["Company"])
        ont.define_relation("born_in", functional=True)
        kg = KnowledgeGraph(ontology=ont)

        kg.add_entity("Alice", types={"Person"})
        kg.add_entity("Paris", types={"City"})
        kg.add_triple("Alice", "born_in", "Paris", source="registry")
        healthy = kg.quality_report()
        self.assertEqual(healthy["validation_errors"], 0)
        self.assertEqual(healthy["orphan_entities"], [])
        self.assertGreaterEqual(healthy["health_score"], 0.95)

        # Introduce an orphan node + a contradiction -> health score should drop clearly
        kg.add_entity("Lonely Node")
        kg.add_entity("London", types={"City"})
        kg.add_triple("Alice", "born_in", "London", source="bad_import")
        kg.add_entity("Alice", types={"Company"})
        degraded = kg.quality_report()
        self.assertGreaterEqual(degraded["validation_errors"], 2)
        self.assertIn("lonely_node", degraded["orphan_entities"])
        self.assertLess(degraded["health_score"], healthy["health_score"])

    def test_lossless_json_roundtrip_and_standard_exports(self) -> None:
        ont = Ontology()
        ont.define_class("Scientist", parents=["Person"])
        ont.define_relation("located_in", transitive=True)
        ont.add_rule(
            InferenceRule(
                name="work_country",
                body=(("?p", "works_at", "?o"), ("?o", "located_in", "?c")),
                head=("?p", "based_in", "?c"),
                confidence_factor=0.9,
            )
        )
        kg = KnowledgeGraph(name="export_demo", ontology=ont)
        kg.add_entity("Marie Curie", types={"Scientist"}, aliases={"M. Curie"}, attributes={"nobels": 2})
        kg.add_triple("Marie Curie", "works_at", "Sorbonne", source="wiki", valid_from="1891-01-01")
        kg.add_triple("Sorbonne", "located_in", "Paris", source="wiki")
        kg.add_triple("Paris", "located_in", "France", source="wiki")

        # Lossless JSON string and disk round-trip
        json_str = to_json(kg)
        reloaded = from_json(json_str)
        self.assertEqual(reloaded.stats(), kg.stats())
        self.assertEqual(reloaded.get_entity("M. Curie").attributes["nobels"], 2)  # type: ignore[union-attr]
        self.assertTrue(reloaded.has_triple("Marie Curie", "based_in", "France"))
        self.assertIn("work_country", reloaded.ontology.rules)

        with tempfile.TemporaryDirectory() as tmpdir:
            path = Path(tmpdir) / "kg.json"
            save_json(kg, path)
            from_disk = load_json(path)
            self.assertEqual(from_disk.stats(), kg.stats())

        # W3C N-Triples, Turtle, Graphviz DOT, Markdown exports
        nt = to_ntriples(kg)
        self.assertIn("rdf-syntax-ns#type", nt)
        self.assertIn("http://example.org/kg/rel/based_in", nt)

        ttl = to_turtle(kg)
        self.assertIn("@prefix ent:", ttl)
        self.assertIn("ent:marie_curie", ttl)

        dot = to_dot(kg)
        self.assertIn('digraph "export_demo"', dot)
        self.assertIn('style="dashed"', dot)  # inferred edges rendered dashed!

        md = to_markdown(kg)
        self.assertIn("# Knowledge Graph: export_demo", md)
        self.assertIn("Marie Curie", md)


if __name__ == "__main__":
    unittest.main()

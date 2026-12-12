"""Tests for conjunctive queries, path finding, explanations, subgraphs, and hybrid search."""

from __future__ import annotations

import unittest

from semantic_kg import KnowledgeGraph, Ontology, QueryEngine


def _build_research_graph() -> KnowledgeGraph:
    ont = Ontology()
    ont.define_relation("located_in", transitive=True)
    kg = KnowledgeGraph(name="research_mini", ontology=ont)

    kg.add_entity("Alice", types={"Researcher"}, attributes={"h_index": 32})
    kg.add_entity("Bob", types={"Researcher"}, attributes={"h_index": 18})
    kg.add_entity("Carol", types={"Researcher"}, attributes={"h_index": 45})
    kg.add_entity("MIT", types={"University"})
    kg.add_entity("Stanford", types={"University"})

    kg.add_triple("MIT", "located_in", "Cambridge")
    kg.add_triple("Cambridge", "located_in", "USA")
    kg.add_triple("Stanford", "located_in", "California")
    kg.add_triple("California", "located_in", "USA")

    kg.add_triple("Alice", "works_at", "MIT", confidence=0.95)
    kg.add_triple("Bob", "works_at", "MIT", confidence=0.90)
    kg.add_triple("Carol", "works_at", "Stanford", confidence=0.98)

    kg.add_triple("Alice", "authored", "Paper GNN", confidence=1.0)
    kg.add_triple("Bob", "authored", "Paper GNN", confidence=1.0)
    kg.add_triple("Carol", "authored", "Paper Transformers", confidence=1.0)
    kg.add_triple("Paper GNN", "about", "Graph Neural Networks")
    kg.add_triple("Paper Transformers", "about", "Attention Mechanisms")
    kg.add_triple("Paper GNN", "cites", "Paper Transformers")
    kg.add_triple("Alice", "advised", "Bob")
    return kg


class TestQueryAndSearch(unittest.TestCase):
    def test_conjunctive_query_filters_optional_and_aggregation(self) -> None:
        kg = _build_research_graph()

        # Multi-hop query: researchers in USA who authored a paper citing Paper Transformers
        rows = kg.query(
            [
                ("?person", "works_at", "?uni"),
                ("?uni", "located_in", "USA"),
                ("?person", "authored", "?paper"),
                ("?paper", "cites", "Paper Transformers"),
            ],
            order_by="?person",
        )
        self.assertEqual([r["?person"] for r in rows], ["alice", "bob"])

        # Filter using entity attributes
        senior = kg.query(
            [("?person", "is_a", "Researcher")],
            filters=[lambda r: kg.get_entity(r["?person"]).attributes["h_index"] >= 30],  # type: ignore[union-attr]
            order_by="?person",
        )
        self.assertEqual([r["?person"] for r in senior], ["alice", "carol"])

        # OPTIONAL clause: list every researcher and optionally who they advised
        opt_rows = kg.query(
            [("?person", "is_a", "Researcher")],
            optional=[("?person", "advised", "?student")],
            order_by="?person",
        )
        by_person = {r["?person"]: r["?student"] for r in opt_rows}
        self.assertEqual(by_person, {"alice": "bob", "bob": None, "carol": None})

        # Aggregation: count researchers per university
        qe = QueryEngine(kg)
        agg = qe.aggregate(
            [("?person", "works_at", "?uni")],
            group_by="?uni",
            count_var="?person",
            collect_var="?person",
        )
        self.assertEqual(agg["mit"]["count"], 2)
        self.assertEqual(agg["mit"]["values"], ["alice", "bob"])
        self.assertEqual(agg["stanford"]["count"], 1)

    def test_path_finding_and_explanations(self) -> None:
        kg = _build_research_graph()
        path = kg.shortest_path("Alice", "Attention Mechanisms", directed=True)
        self.assertIsNotNone(path)
        assert path is not None
        self.assertEqual(
            path.nodes,
            ("alice", "paper_gnn", "paper_transformers", "attention_mechanisms"),
        )
        self.assertEqual(path.length, 3)

        # Undirected explanation connects Alice and Carol via shared citation chain
        explanation = kg.explain_connection("Alice", "Carol", max_hops=4, directed=False)
        self.assertIn("Alice", explanation)
        self.assertIn("Carol", explanation)
        self.assertIn("cites", explanation)

    def test_extract_subgraph_produces_isolated_neighborhood(self) -> None:
        kg = _build_research_graph()
        sub = kg.extract_subgraph(["Carol"], hops=1)
        self.assertTrue(sub.has_entity("Carol"))
        self.assertTrue(sub.has_entity("Stanford"))
        self.assertTrue(sub.has_entity("Paper Transformers"))
        # Alice is >1 hop away from Carol
        self.assertFalse(sub.has_entity("Alice"))

    def test_hybrid_search_and_graphrag_context(self) -> None:
        kg = _build_research_graph()
        ctx = kg.retrieve_context(
            "How is Alice connected to Attention Mechanisms?",
            top_entities=5,
            hops=3,
        )
        prompt = ctx.to_prompt_text()
        self.assertIn("Alice", prompt)
        self.assertIn("Attention Mechanisms", prompt)
        self.assertIn("Paper Transformers", prompt)
        self.assertGreater(len(ctx.triples), 0)
        self.assertGreater(len(ctx.paths), 0)


if __name__ == "__main__":
    unittest.main()

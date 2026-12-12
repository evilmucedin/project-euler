"""Quantitative quality & reliability benchmarks for semantic_kg.

Tests measurable quality across five dimensions:
1. Text Knowledge Extraction Precision / Recall / F1 (including negations, appositives, coreference)
2. Multi-Hop GraphRAG Hybrid Search vs Flat Lexical BM25 (MRR & Recall@3)
3. Link Prediction Quality (Hits@3 & MRR on held-out edges)
4. DRed Truth Maintenance Randomized Fuzz Testing (100% soundness & completeness equivalence)
5. Scalability & Latency Benchmark (2,000+ triples with reasoning, queries, PageRank, search)
"""

from __future__ import annotations

import random
import time
import unittest

from semantic_kg import (
    InferenceRule,
    KnowledgeGenerator,
    KnowledgeGraph,
    Ontology,
    SemanticSearch,
    normalize_id,
)
from tests.test_core_crud import assert_index_invariants


class TestQualityBenchmarks(unittest.TestCase):
    def test_benchmark_1_text_extraction_precision_recall_f1(self) -> None:
        """Evaluate extraction Precision, Recall, and F1 on a curated gold-standard corpus."""
        corpus = (
            "Guido van Rossum created Python. "
            "Python is a programming language. "
            "Marie Curie, a physicist, worked at Sorbonne. "
            "She collaborated with Pierre Curie. "
            "Paris is the capital of France. "
            "Berlin is located in Germany. "
            "Checkout API depends on Auth Service and Payments DB. "
            "Imatinib inhibits BCR-ABL. "
            "BCR-ABL is implicated in CML. "
            "Aspirin does not treat viral infections. "
            "SQLite is not a distributed database."
        )
        expected_gold = {
            ("guido_van_rossum", "created", "python"),
            ("python", "is_a", "programming_language"),
            ("marie_curie", "is_a", "physicist"),
            ("marie_curie", "works_at", "sorbonne"),
            ("marie_curie", "collaborates_with", "pierre_curie"),
            ("paris", "capital_of", "france"),
            ("paris", "located_in", "france"),
            ("berlin", "located_in", "germany"),
            ("checkout_api", "depends_on", "auth_service"),
            ("checkout_api", "depends_on", "payments_db"),
            ("imatinib", "inhibits", "bcr_abl"),
            ("bcr_abl", "implicated_in", "cml"),
        }

        kg = KnowledgeGraph(auto_reason=False)
        gen = KnowledgeGenerator(kg)
        report = gen.from_text(corpus, source="gold_benchmark")

        # Filter out auxiliary type hints generated from pattern metadata if not in gold core set,
        # or evaluate all non-auto-type facts directly:
        extracted = {
            t.key
            for t in kg.triples(include_inferred=False)
            if not (t.predicate == "is_a" and t.key[2] in {"person", "organization", "city", "country", "location"})
        }

        tp = len(extracted & expected_gold)
        fp = len(extracted - expected_gold)
        fn = len(expected_gold - extracted)
        precision = tp / (tp + fp) if (tp + fp) else 0.0
        recall = tp / (tp + fn) if (tp + fn) else 0.0
        f1 = (2 * precision * recall / (precision + recall)) if (precision + recall) else 0.0

        self.assertEqual(len(report.negated_skipped), 2)
        self.assertGreaterEqual(precision, 0.90, f"Low precision={precision:.3f}, fp={extracted - expected_gold}")
        self.assertGreaterEqual(recall, 0.90, f"Low recall={recall:.3f}, fn={expected_gold - extracted}")
        self.assertGreaterEqual(f1, 0.90, f"Low F1={f1:.3f}")

    def test_benchmark_2_graph_search_beats_flat_keyword_search_on_multihop(self) -> None:
        """Quantitatively verify hybrid graph spreading activation beats flat BM25 on 2-hop QA."""
        kg = KnowledgeGraph(name="multihop_eval")

        # Build 6 independent 2-hop chains:
        #   Symptom/Cause -> Mechanism -> Solution (answer entity shares NO keywords with Symptom!)
        chains = [
            ("Kestrel Outage", "triggered_by", "Shard Lock", "resolved_by", "Runbook Alpha"),
            ("Solar Flare", "disrupts", "Ionosphere Layer", "monitored_by", "Observatory Delta"),
            ("Glacier Melt", "alters", "Salinity Current", "modeled_by", "Simulator Borealis"),
            ("Enzyme Deficit", "causes", "Metabolite Buildup", "treated_by", "Compound Vesper"),
            ("BGP Flap", "destabilizes", "Border Router", "mitigated_by", "Daemon Sentinel"),
            ("Sensor Drift", "corrupts", "Kalman Filter", "recalibrated_by", "Tool Meridian"),
        ]
        for seed, r1, bridge, r2, target in chains:
            kg.add_entity(seed, types={"Symptom"})
            kg.add_entity(bridge, types={"Mechanism"})
            kg.add_entity(target, types={"Solution"})
            kg.add_triple(seed, r1, bridge)
            kg.add_triple(bridge, r2, target)

        search = SemanticSearch(kg)
        # Questions mention ONLY the Symptom (2 hops away from the Solution!)
        eval_queries = [
            ("Kestrel Outage", "runbook_alpha"),
            ("Solar Flare", "observatory_delta"),
            ("Glacier Melt", "simulator_borealis"),
            ("Enzyme Deficit", "compound_vesper"),
            ("BGP Flap", "daemon_sentinel"),
            ("Sensor Drift", "tool_meridian"),
        ]

        def compute_mrr_and_recall(use_graph: bool) -> tuple[float, float]:
            rr_total = 0.0
            hits_at_3 = 0
            for q, expected_id in eval_queries:
                if use_graph:
                    ranked = search.search(q, top_k=5, graph_weight=0.80, entity_type="Solution")
                else:
                    ranked = search.lexical_search(q, top_k=5, entity_type="Solution")
                ids = [eid for eid, _ in ranked]
                if expected_id in ids:
                    rank = ids.index(expected_id) + 1
                    rr_total += 1.0 / rank
                    if rank <= 3:
                        hits_at_3 += 1
            n = len(eval_queries)
            return rr_total / n, hits_at_3 / n

        bm25_mrr, bm25_r3 = compute_mrr_and_recall(use_graph=False)
        graph_mrr, graph_r3 = compute_mrr_and_recall(use_graph=True)

        # Flat keyword search gets 0 because Solutions share zero words with Symptoms!
        self.assertEqual(bm25_mrr, 0.0)
        self.assertEqual(bm25_r3, 0.0)
        # Hybrid graph search propagates activation across 2 hops and nails every single query!
        self.assertGreaterEqual(graph_mrr, 0.95, f"Expected near-perfect graph MRR, got {graph_mrr}")
        self.assertEqual(graph_r3, 1.0)

    def test_benchmark_3_link_prediction_hits_and_mrr(self) -> None:
        """Hold out true edges and verify semantic + topological link predictors recover them."""
        kg = KnowledgeGraph()
        # Create 8 entities in a clean 2-hop schema: author -> paper -> venue => author published_at venue
        pairs = [
            (f"Author {i}", f"Paper {i}", f"Venue {i % 4}")
            for i in range(12)
        ]
        # Add all base relations; hold out the last 4 `published_at` edges for evaluation
        for i, (author, paper, venue) in enumerate(pairs):
            kg.add_triple(author, "wrote", paper)
            kg.add_triple(paper, "accepted_at", venue)
            if i < 8:
                kg.add_triple(author, "published_at", venue)

        held_out = [
            (normalize_id(author), "published_at", normalize_id(venue))
            for author, _, venue in pairs[8:]
        ]

        hits_at_1 = 0
        mrr_sum = 0.0
        for subj, pred, expected_obj in held_out:
            preds = kg.predict_links(subj, predicate=pred, method="relation_path", top_k=5)
            ranked_objs = [o for _, _, o, _ in preds]
            if expected_obj in ranked_objs:
                rank = ranked_objs.index(expected_obj) + 1
                mrr_sum += 1.0 / rank
                if rank == 1:
                    hits_at_1 += 1

        mrr = mrr_sum / len(held_out)
        self.assertEqual(hits_at_1, len(held_out))
        self.assertAlmostEqual(mrr, 1.0, places=5)

    def test_benchmark_4_dred_truth_maintenance_randomized_fuzz(self) -> None:
        """Prove 100% DRed soundness & completeness across 120 random add/remove/retract operations."""
        def make_ontology() -> Ontology:
            ont = Ontology()
            ont.define_class("Base")
            ont.define_class("Mid", parents=["Base"])
            ont.define_class("Leaf", parents=["Mid"])
            ont.define_relation("part_of", transitive=True)
            ont.define_relation("peer_of", symmetric=True)
            ont.define_relation("parent_of", inverse_of="child_of")
            ont.define_relation("leads", sub_relation_of=["member_of"])
            ont.add_rule(
                InferenceRule(
                    name="co_member",
                    body=(("?x", "member_of", "?g"), ("?y", "member_of", "?g")),
                    head=("?x", "teammate_of", "?y"),
                    confidence_factor=0.85,
                    distinct=(("?x", "?y"),),
                )
            )
            return ont

        rng = random.Random(2026)
        nodes = [f"n{i}" for i in range(9)]
        preds = ["part_of", "peer_of", "parent_of", "leads", "member_of"]
        sources = ["src_a", "src_b", "src_c"]

        kg = KnowledgeGraph(ontology=make_ontology(), auto_reason=True)

        for step in range(120):
            op = rng.random()
            if op < 0.50:
                # Add a random asserted triple (or type)
                u = rng.choice(nodes)
                if rng.random() < 0.15:
                    cls = rng.choice(["Leaf", "Mid", "Base"])
                    kg.add_triple(u, "is_a", cls, confidence=rng.choice([0.8, 0.9, 1.0]), source=rng.choice(sources))
                else:
                    v = rng.choice([x for x in nodes if x != u])
                    p = rng.choice(preds)
                    kg.add_triple(u, p, v, confidence=rng.choice([0.75, 0.9, 1.0]), source=rng.choice(sources))
            elif op < 0.78:
                # Remove a random asserted triple
                asserted = [t.key for t in kg.triples(include_inferred=False)]
                if asserted:
                    s, p, o = rng.choice(asserted)
                    src = rng.choice([None, *sources])
                    kg.remove_triple(s, p, o, source=src)
            elif op < 0.90:
                # Retract an entire source
                kg.retract_source(rng.choice(sources))
            else:
                # Remove a random entity
                if kg.entity_count > 3:
                    kg.remove_entity(rng.choice(list(kg._entities.keys())))

            # Verify secondary index invariants at every step
            assert_index_invariants(self, kg)

            # Build a ground-truth graph from scratch using ONLY currently asserted facts
            oracle = KnowledgeGraph(ontology=make_ontology(), auto_reason=False)
            for ent in kg.entities():
                oracle.add_entity(ent.label, entity_id=ent.id, aliases=ent.aliases)
            for triple in kg.triples(include_inferred=False):
                for prov in triple.asserted_provenances:
                    oracle.add_triple(
                        triple.subject,
                        triple.predicate,
                        triple.obj,
                        confidence=prov.confidence,
                        source=prov.source,
                        extractor=prov.extractor,
                    )
            oracle.reason()

            # Compare EVERY triple key and EVERY confidence against the from-scratch oracle!
            inc_map = {k: round(t.confidence, 5) for k, t in kg._triples.items()}
            ora_map = {k: round(t.confidence, 5) for k, t in oracle._triples.items()}
            self.assertEqual(
                inc_map,
                ora_map,
                f"DRed mismatch at step {step}: "
                f"extra={set(inc_map) - set(ora_map)}, missing={set(ora_map) - set(inc_map)}",
            )

    def test_benchmark_5_scale_and_latency(self) -> None:
        """Verify indexing, reasoning, querying, PageRank, and search scale cleanly to 2,000+ triples."""
        ont = Ontology()
        ont.define_relation("belongs_to", sub_relation_of=["connected_to"])
        ont.define_relation("collaborates_with", symmetric=True)

        kg = KnowledgeGraph(name="scale_test", ontology=ont, auto_reason=False)
        t0 = time.perf_counter()

        rng = random.Random(12345)
        n_users = 200
        n_projects = 40
        n_teams = 10

        for i in range(n_teams):
            kg.add_entity(f"Team {i}", types={"Team"})
        for j in range(n_projects):
            kg.add_entity(f"Project {j}", types={"Project"})
            kg.add_triple(f"Project {j}", "belongs_to", f"Team {j % n_teams}", source="bulk")
        for u in range(n_users):
            kg.add_entity(f"Engineer {u}", types={"Engineer"})
            kg.add_triple(f"Engineer {u}", "belongs_to", f"Team {u % n_teams}", source="bulk")
            for _ in range(4):
                proj = f"Project {rng.randrange(n_projects)}"
                kg.add_triple(f"Engineer {u}", "contributes_to", proj, source="bulk")
            peer = f"Engineer {(u + 1) % n_users}"
            kg.add_triple(f"Engineer {u}", "collaborates_with", peer, source="bulk")

        inferred = kg.reason()
        build_elapsed = time.perf_counter() - t0

        self.assertGreaterEqual(kg.triple_count, 1800)
        self.assertGreater(inferred, 200)
        assert_index_invariants(self, kg)

        # Multi-hop query latency check
        q0 = time.perf_counter()
        rows = kg.query(
            [
                ("?eng", "belongs_to", "Team 3"),
                ("?eng", "contributes_to", "?proj"),
                ("?proj", "belongs_to", "Team 3"),
            ]
        )
        query_elapsed = time.perf_counter() - q0
        self.assertGreater(len(rows), 0)

        # PageRank & hybrid search latency check
        a0 = time.perf_counter()
        pr = kg.pagerank()
        hits = kg.search("Engineer 10 Project", top_k=5)
        analytics_elapsed = time.perf_counter() - a0

        self.assertAlmostEqual(sum(pr.values()), 1.0, places=4)
        self.assertGreater(len(hits), 0)

        # Generous upper bounds so CI never flakes while catching accidental O(N^3) regressions
        self.assertLess(build_elapsed, 5.0, f"Bulk build + reason too slow: {build_elapsed:.2f}s")
        self.assertLess(query_elapsed, 1.0, f"Multi-hop query too slow: {query_elapsed:.2f}s")
        self.assertLess(analytics_elapsed, 3.0, f"Analytics + search too slow: {analytics_elapsed:.2f}s")


if __name__ == "__main__":
    unittest.main()

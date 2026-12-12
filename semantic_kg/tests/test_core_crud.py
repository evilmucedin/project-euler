"""Unit tests for core CRUD operations, indexing invariants, aliases, merging, and snapshots."""

from __future__ import annotations

import unittest

from semantic_kg import KnowledgeGraph


def assert_index_invariants(test: unittest.TestCase, kg: KnowledgeGraph) -> None:
    """Verify all six triple-store secondary indexes stay 100% consistent with `_triples`."""
    all_keys = set(kg._triples.keys())
    from_s = {k for s_set in kg._by_s.values() for k in s_set}
    from_p = {k for p_set in kg._by_p.values() for k in p_set}
    from_o = {k for o_set in kg._by_o.values() for k in o_set}
    from_sp = {k for sp_set in kg._by_sp.values() for k in sp_set}
    from_po = {k for po_set in kg._by_po.values() for k in po_set}
    from_so = {k for so_set in kg._by_so.values() for k in so_set}

    test.assertEqual(from_s, all_keys)
    test.assertEqual(from_p, all_keys)
    test.assertEqual(from_o, all_keys)
    test.assertEqual(from_sp, all_keys)
    test.assertEqual(from_po, all_keys)
    test.assertEqual(from_so, all_keys)


class TestCoreCRUD(unittest.TestCase):
    def test_entity_add_lookup_aliases_and_update(self) -> None:
        kg = KnowledgeGraph(name="crud_test")
        e = kg.add_entity(
            "Albert Einstein",
            types={"Physicist"},
            aliases={"Einstein", "A. Einstein"},
            attributes={"born": 1879},
        )
        self.assertEqual(e.id, "albert_einstein")
        self.assertEqual(kg.entity_count, 1)

        # Lookup by id, label, and alias all resolve to the same entity
        self.assertIs(kg.get_entity("albert_einstein"), e)
        self.assertIs(kg.get_entity("Albert Einstein"), e)
        self.assertIs(kg.get_entity("Einstein"), e)
        self.assertIs(kg.get_entity("A. Einstein"), e)
        self.assertIn("physicist", e.types)

        # Update entity attributes, aliases, and types
        kg.update_entity(
            "Einstein",
            add_types={"Nobel Laureate"},
            remove_types={"Physicist"},
            add_aliases={"Prof. Einstein"},
            set_attributes={"died": 1955},
            remove_attributes={"born"},
        )
        self.assertIs(kg.get_entity("Prof. Einstein"), e)
        self.assertEqual(e.attributes, {"died": 1955})
        self.assertIn("nobel_laureate", e.types)
        self.assertNotIn("physicist", e.types)
        assert_index_invariants(self, kg)

    def test_triple_add_confidence_noisy_or_and_temporal_queries(self) -> None:
        kg = KnowledgeGraph()
        kg.add_entity("Alice", types={"Person"})
        kg.add_entity("Acme Corp", types={"Organization"}, aliases={"Acme"})

        # Two independent sources corroborate the same fact -> noisy-OR boosts confidence
        kg.add_triple("Alice", "works_at", "Acme", confidence=0.7, source="hr_v1")
        kg.add_triple("Alice", "works_at", "Acme Corp", confidence=0.6, source="linkedin")

        triple = kg.get_triple("alice", "works_at", "acme_corp")
        self.assertIsNotNone(triple)
        assert triple is not None
        # 1 - (1 - 0.7) * (1 - 0.6) = 1 - 0.12 = 0.88
        self.assertAlmostEqual(triple.confidence, 0.88, places=6)
        self.assertEqual(len(triple.asserted_provenances), 2)

        # Retract one source -> triple survives with remaining source's confidence
        removed = kg.remove_triple("Alice", "works_at", "Acme", source="hr_v1")
        self.assertTrue(removed)
        triple = kg.get_triple("alice", "works_at", "acme_corp")
        assert triple is not None
        self.assertAlmostEqual(triple.confidence, 0.6, places=6)

        # Temporal validity filtering
        kg.add_triple(
            "Alice",
            "lives_in",
            "Boston",
            valid_from="2018-01-01",
            valid_until="2021-12-31",
            source="records",
        )
        kg.add_triple(
            "Alice",
            "lives_in",
            "Seattle",
            valid_from="2022-01-01",
            source="records",
        )
        in_2020 = kg.triples(subject="Alice", predicate="lives_in", as_of="2020-06-15")
        in_2024 = kg.triples(subject="Alice", predicate="lives_in", as_of="2024-03-01")
        self.assertEqual([t.obj for t in in_2020], ["boston"])
        self.assertEqual([t.obj for t in in_2024], ["seattle"])
        assert_index_invariants(self, kg)

    def test_remove_triple_retract_source_and_remove_entity(self) -> None:
        kg = KnowledgeGraph()
        kg.add_triple("Python", "created_by", "Guido van Rossum", source="doc_a")
        kg.add_triple("Python", "used_for", "Data Science", source="doc_a")
        kg.add_triple("Python", "used_for", "Web Development", source="doc_b")
        kg.add_triple("Rust", "used_for", "Systems Programming", source="doc_b")

        # Retract all facts from doc_a
        retracted = kg.retract_source("doc_a")
        self.assertEqual(retracted, 2)
        self.assertFalse(kg.has_triple("Python", "created_by", "Guido van Rossum"))
        self.assertFalse(kg.has_triple("Python", "used_for", "Data Science"))
        self.assertTrue(kg.has_triple("Python", "used_for", "Web Development"))
        assert_index_invariants(self, kg)

        # Remove entity deletes all incident triples cleanly
        self.assertTrue(kg.remove_entity("Python"))
        self.assertFalse(kg.has_entity("Python"))
        self.assertEqual(kg.triples(subject="Python"), [])
        self.assertEqual(kg.triples(obj="Python"), [])
        self.assertTrue(kg.has_triple("Rust", "used_for", "Systems Programming"))
        self.assertFalse(kg.remove_entity("nonexistent"))
        assert_index_invariants(self, kg)

    def test_merge_entities_rewrites_edges_and_preserves_aliases(self) -> None:
        kg = KnowledgeGraph()
        kg.add_entity("NYC", types={"City"}, attributes={"population": 8_300_000})
        kg.add_entity("New York City", types={"Metropolis"}, attributes={"state": "NY"})
        kg.add_triple("Columbia University", "located_in", "NYC", source="s1")
        kg.add_triple("NYC", "part_of", "United States", source="s1")
        kg.add_triple("New York City", "part_of", "United States", source="s2")
        kg.add_triple("New York City", "borders", "New Jersey", source="s2")

        merged = kg.merge_entities("NYC", "New York City")
        self.assertEqual(merged.id, "new_york_city")
        self.assertFalse(kg.has_entity("nyc") and kg.get_entity("nyc").id == "nyc")
        # Old alias/id now resolves to merged canonical entity!
        self.assertIs(kg.get_entity("NYC"), merged)
        self.assertIn("NYC", merged.aliases)
        self.assertEqual(merged.attributes["state"], "NY")
        self.assertEqual(merged.attributes["population"], 8_300_000)
        self.assertTrue({"city", "metropolis"}.issubset(merged.types))

        # Edges rewritten cleanly & duplicate edge merged provenances
        self.assertTrue(kg.has_triple("Columbia University", "located_in", "New York City"))
        us_triple = kg.get_triple("New York City", "part_of", "United States")
        assert us_triple is not None
        self.assertEqual({p.source for p in us_triple.asserted_provenances}, {"s1", "s2"})

        # Custom-ID entity merge survives subsequent alias index rebuilds
        kg.add_entity("Legacy DB", entity_id="db_legacy_01")
        kg.add_entity("Primary DB", entity_id="db_primary_01")
        kg.merge_entities("db_legacy_01", "db_primary_01")
        kg.update_entity("db_primary_01", set_attributes={"tier": 1})
        self.assertEqual(kg.get_entity("db_legacy_01").id, "db_primary_01")  # type: ignore[union-attr]
        assert_index_invariants(self, kg)

    def test_update_entity_remove_types_with_auto_reason_disabled(self) -> None:
        kg = KnowledgeGraph(auto_reason=False)
        kg.add_entity("Alice", types={"Intern", "Engineer"})
        kg.update_entity("Alice", remove_types={"Intern"})
        self.assertFalse(kg.has_triple("Alice", "is_a", "intern"))
        self.assertTrue(kg.has_triple("Alice", "is_a", "engineer"))
        assert_index_invariants(self, kg)

    def test_snapshot_restore_and_diff(self) -> None:
        kg = KnowledgeGraph(name="versioned")
        kg.add_triple("Service A", "depends_on", "DB 1")
        kg.add_triple("Service B", "depends_on", "DB 1")
        snap = kg.snapshot()

        # Mutate in a "what-if" simulation
        kg.remove_entity("DB 1")
        kg.add_triple("Service A", "depends_on", "DB 2")
        self.assertFalse(kg.has_entity("DB 1"))
        self.assertTrue(kg.has_triple("Service A", "depends_on", "DB 2"))

        # Compare mutated graph against a restored copy
        before_kg = KnowledgeGraph(name="versioned")
        before_kg.restore(snap)
        diff = before_kg.diff(kg)
        self.assertEqual(diff["removed_entities"], ["db_1"])
        self.assertEqual(diff["added_entities"], ["db_2"])
        self.assertIn(("service_a", "depends_on", "db_2"), diff["added_triples"])
        self.assertIn(("service_a", "depends_on", "db_1"), diff["removed_triples"])

        # Rollback original graph
        kg.restore(snap)
        self.assertTrue(kg.has_entity("DB 1"))
        self.assertFalse(kg.has_entity("DB 2"))
        self.assertEqual(kg.diff(before_kg)["added_triples"], [])
        self.assertEqual(kg.diff(before_kg)["removed_triples"], [])
        assert_index_invariants(self, kg)


if __name__ == "__main__":
    unittest.main()

"""Query engine: conjunctive pattern matching, path finding, explanations, and subgraphs."""

from __future__ import annotations

from collections import defaultdict, deque
from typing import Any, Callable, Iterable, Sequence

from .graph import KnowledgeGraph
from .models import PathStep, SemanticPath, Triple, normalize_id


class QueryEngine:
    """Executes structured pattern queries, path searches, and subgraph extraction."""

    def __init__(self, graph: KnowledgeGraph) -> None:
        self.graph = graph

    def _normalize_term(self, term: str, *, is_predicate: bool = False, predicate_hint: str | None = None) -> str:
        if term.startswith("?"):
            return term
        if is_predicate:
            return normalize_id(term)
        if predicate_hint == "is_a":
            return normalize_id(term)
        return self.graph.resolve_entity_id(term)

    def _estimate_cardinality(
        self,
        pattern: tuple[str, str, str],
        bound_vars: set[str],
    ) -> int:
        """Heuristic selectivity score for join ordering (lower = more selective)."""
        s, p, o = pattern
        s_bound = not s.startswith("?") or s in bound_vars
        p_bound = not p.startswith("?") or p in bound_vars
        o_bound = not o.startswith("?") or o in bound_vars

        if s_bound and p_bound and o_bound:
            return 1
        if s_bound and p_bound:
            if not s.startswith("?") and not p.startswith("?"):
                return max(1, len(self.graph._by_sp.get((s, p), ())))
            return 5
        if p_bound and o_bound:
            if not p.startswith("?") and not o.startswith("?"):
                return max(1, len(self.graph._by_po.get((p, o), ())))
            return 5
        if s_bound and o_bound:
            return 8
        if s_bound:
            return max(2, len(self.graph._by_s.get(s, ()))) if not s.startswith("?") else 20
        if o_bound:
            return max(2, len(self.graph._by_o.get(o, ()))) if not o.startswith("?") else 20
        if p_bound:
            return max(3, len(self.graph._by_p.get(p, ()))) if not p.startswith("?") else 50
        return max(10, len(self.graph._triples))

    def _order_patterns(
        self,
        patterns: list[tuple[str, str, str]],
    ) -> list[tuple[str, str, str]]:
        """Greedy selectivity-based join ordering to keep multi-hop queries fast."""
        remaining = list(patterns)
        ordered: list[tuple[str, str, str]] = []
        bound: set[str] = set()
        while remaining:
            best_idx = min(
                range(len(remaining)),
                key=lambda i: self._estimate_cardinality(remaining[i], bound),
            )
            chosen = remaining.pop(best_idx)
            ordered.append(chosen)
            for term in chosen:
                if term.startswith("?"):
                    bound.add(term)
        return ordered

    def _match_single(
        self,
        pattern: tuple[str, str, str],
        env: dict[str, Any],
        *,
        min_confidence: float,
        include_inferred: bool,
        as_of: str | None,
    ) -> list[tuple[dict[str, Any], Triple]]:
        ps, pp, po = pattern
        s_val = env.get(ps) if ps.startswith("?") else ps
        p_val = env.get(pp) if pp.startswith("?") else pp
        o_val = env.get(po) if po.startswith("?") else po

        matches: list[tuple[dict[str, Any], Triple]] = []
        for key in self.graph._match_keys(s_val, p_val, o_val):
            triple = self.graph._triples[key]
            if not include_inferred and triple.inferred:
                continue
            if triple.confidence < min_confidence:
                continue
            if not triple.is_valid_at(as_of):
                continue

            new_env = dict(env)
            ok = True
            for pat, val in ((ps, key[0]), (pp, key[1]), (po, key[2])):
                if pat.startswith("?"):
                    existing = new_env.get(pat)
                    if existing is not None and existing != val:
                        ok = False
                        break
                    new_env[pat] = val
            if ok:
                matches.append((new_env, triple))
        return matches

    def query(
        self,
        patterns: Sequence[tuple[str, str, str]],
        *,
        filters: Sequence[Callable[[dict[str, Any]], bool]] = (),
        optional: Sequence[tuple[str, str, str]] = (),
        order_by: str | None = None,
        descending: bool = False,
        limit: int | None = None,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
        as_of: str | None = None,
    ) -> list[dict[str, Any]]:
        """Execute a SPARQL-style conjunctive graph pattern query.

        Returns a list of variable binding dictionaries. Each row also includes
        `"_confidence"` (product of matched triple confidences).
        """
        if not patterns:
            return []

        norm_patterns = [
            (
                self._normalize_term(s),
                self._normalize_term(p, is_predicate=True),
                self._normalize_term(
                    o,
                    predicate_hint=(normalize_id(p) if not p.startswith("?") else None),
                ),
            )
            for s, p, o in patterns
        ]
        ordered = self._order_patterns(norm_patterns)

        # Evaluate required patterns
        rows: list[tuple[dict[str, Any], float]] = [({}, 1.0)]
        for pat in ordered:
            next_rows: list[tuple[dict[str, Any], float]] = []
            for env, conf in rows:
                for new_env, triple in self._match_single(
                    pat,
                    env,
                    min_confidence=min_confidence,
                    include_inferred=include_inferred,
                    as_of=as_of,
                ):
                    next_rows.append((new_env, round(conf * triple.confidence, 10)))
            rows = next_rows
            if not rows:
                return []

        # Evaluate OPTIONAL patterns (left outer join)
        if optional:
            norm_opt = [
                (
                    self._normalize_term(s),
                    self._normalize_term(p, is_predicate=True),
                    self._normalize_term(
                        o,
                        predicate_hint=(normalize_id(p) if not p.startswith("?") else None),
                    ),
                )
                for s, p, o in optional
            ]
            for opt_pat in norm_opt:
                opt_vars = [t for t in opt_pat if t.startswith("?")]
                next_rows = []
                for env, conf in rows:
                    opt_matches = self._match_single(
                        opt_pat,
                        env,
                        min_confidence=min_confidence,
                        include_inferred=include_inferred,
                        as_of=as_of,
                    )
                    if opt_matches:
                        for new_env, _ in opt_matches:
                            next_rows.append((new_env, conf))
                    else:
                        padded = dict(env)
                        for v in opt_vars:
                            padded.setdefault(v, None)
                        next_rows.append((padded, conf))
                rows = next_rows

        # Attach confidence metadata and apply filters
        results: list[dict[str, Any]] = []
        for env, conf in rows:
            row = dict(env)
            row["_confidence"] = conf
            if all(fn(row) for fn in filters):
                results.append(row)

        if order_by is not None:
            results.sort(
                key=lambda r: (r.get(order_by) is None, r.get(order_by, "")),
                reverse=descending,
            )

        if limit is not None:
            results = results[:limit]

        return results

    def aggregate(
        self,
        patterns: Sequence[tuple[str, str, str]],
        *,
        group_by: str,
        count_var: str | None = None,
        collect_var: str | None = None,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
        as_of: str | None = None,
    ) -> dict[str, dict[str, Any]]:
        """Group query results by `group_by` variable and compute counts/collections."""
        rows = self.query(
            patterns,
            min_confidence=min_confidence,
            include_inferred=include_inferred,
            as_of=as_of,
        )
        grouped: dict[str, list[dict[str, Any]]] = defaultdict(list)
        for row in rows:
            key = row.get(group_by)
            if key is not None:
                grouped[str(key)].append(row)

        summary: dict[str, dict[str, Any]] = {}
        for key, group_rows in grouped.items():
            entry: dict[str, Any] = {
                "count": (
                    len({r[count_var] for r in group_rows if count_var in r})
                    if count_var
                    else len(group_rows)
                ),
                "avg_confidence": round(
                    sum(r["_confidence"] for r in group_rows) / len(group_rows), 6
                ),
            }
            if collect_var:
                entry["values"] = sorted(
                    {str(r[collect_var]) for r in group_rows if r.get(collect_var) is not None}
                )
            summary[key] = entry
        return summary

    # ------------------------------------------------------------------
    # Multi-hop Path Finding & Natural Language Explanations
    # ------------------------------------------------------------------

    def find_paths(
        self,
        source: str,
        target: str,
        *,
        max_hops: int = 4,
        predicates: Iterable[str] | None = None,
        directed: bool = True,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
        include_types: bool = False,
        limit: int = 10,
    ) -> list[SemanticPath]:
        """Find simple semantic paths connecting `source` to `target`, ranked by score."""
        src_id = self.graph.resolve_entity_id(source)
        tgt_id = self.graph.resolve_entity_id(target)
        if src_id == tgt_id:
            return [SemanticPath(nodes=(src_id,), steps=(), score=1.0)]

        allowed_preds = {normalize_id(p) for p in predicates} if predicates is not None else None
        direction = "out" if directed else "both"

        found: list[SemanticPath] = []
        # BFS over simple paths (ordered by hop length naturally)
        queue: deque[tuple[str, tuple[str, ...], tuple[PathStep, ...], float]] = deque(
            [(src_id, (src_id,), (), 1.0)]
        )

        while queue:
            curr, nodes, steps, conf_prod = queue.popleft()
            if len(steps) >= max_hops:
                continue

            for edge_dir, pred, nxt, conf in self.graph.neighbors(
                curr,
                direction=direction,
                min_confidence=min_confidence,
                include_inferred=include_inferred,
                include_types=include_types,
            ):
                if allowed_preds is not None and pred not in allowed_preds:
                    continue
                if nxt in nodes:
                    continue

                if edge_dir == "out":
                    t = self.graph._triples[(curr, pred, nxt)]
                    step = PathStep(
                        subject=curr,
                        predicate=pred,
                        obj=nxt,
                        direction="forward",
                        confidence=conf,
                        inferred=t.inferred,
                    )
                else:
                    t = self.graph._triples[(nxt, pred, curr)]
                    step = PathStep(
                        subject=nxt,
                        predicate=pred,
                        obj=curr,
                        direction="backward",
                        confidence=conf,
                        inferred=t.inferred,
                    )

                next_nodes = (*nodes, nxt)
                next_steps = (*steps, step)
                next_conf = conf_prod * conf

                if nxt == tgt_id:
                    # Score rewards high confidence and shorter paths
                    score = round(next_conf / (1.0 + 0.15 * (len(next_steps) - 1)), 8)
                    found.append(SemanticPath(nodes=next_nodes, steps=next_steps, score=score))
                    if len(found) >= limit * 4:
                        break
                elif len(next_steps) < max_hops:
                    queue.append((nxt, next_nodes, next_steps, next_conf))

            if len(found) >= limit * 4:
                break

        found.sort(key=lambda p: (p.length, -p.score))
        return found[:limit]

    def shortest_path(
        self,
        source: str,
        target: str,
        *,
        max_hops: int = 6,
        predicates: Iterable[str] | None = None,
        directed: bool = True,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
    ) -> SemanticPath | None:
        """Return the highest-confidence shortest path from `source` to `target`, or None."""
        paths = self.find_paths(
            source,
            target,
            max_hops=max_hops,
            predicates=predicates,
            directed=directed,
            min_confidence=min_confidence,
            include_inferred=include_inferred,
            limit=1,
        )
        return paths[0] if paths else None

    def format_path(self, path: SemanticPath) -> str:
        """Render a `SemanticPath` as a readable human explanation."""
        if not path.steps:
            return self.graph.get_label(path.nodes[0])
        parts: list[str] = []
        for step in path.steps:
            s_lbl = self.graph.get_label(step.subject)
            o_lbl = self.graph.get_label(step.obj)
            rel = step.predicate.replace("_", " ")
            tag = " [inferred]" if step.inferred else ""
            if step.direction == "forward":
                parts.append(f"{s_lbl} --({rel}{tag})--> {o_lbl}")
            else:
                parts.append(f"{o_lbl} <--({rel}{tag})-- {s_lbl}")
        return " ; ".join(parts)

    def explain_connection(
        self,
        source: str,
        target: str,
        *,
        max_hops: int = 4,
        directed: bool = False,
        limit: int = 3,
    ) -> str:
        """Produce a natural-language explanation of how two entities are connected."""
        src_lbl = self.graph.get_label(source)
        tgt_lbl = self.graph.get_label(target)
        paths = self.find_paths(
            source, target, max_hops=max_hops, directed=directed, limit=limit
        )
        if not paths:
            return f"No connection found between {src_lbl} and {tgt_lbl} within {max_hops} hops."
        lines = [
            f"Connections between {src_lbl} and {tgt_lbl} ({len(paths)} shown):"
        ]
        for idx, path in enumerate(paths, start=1):
            lines.append(
                f"  {idx}. (hops={path.length}, score={path.score:.3f}) {self.format_path(path)}"
            )
        return "\n".join(lines)

    # ------------------------------------------------------------------
    # Subgraph Extraction
    # ------------------------------------------------------------------

    def extract_subgraph(
        self,
        seed_entities: Iterable[str],
        *,
        hops: int = 2,
        predicates: Iterable[str] | None = None,
        min_confidence: float = 0.0,
        include_inferred: bool = True,
    ) -> KnowledgeGraph:
        """Extract a standalone k-hop neighborhood subgraph around `seed_entities`."""
        allowed_preds = {normalize_id(p) for p in predicates} if predicates is not None else None
        visited: set[str] = set()
        frontier: deque[tuple[str, int]] = deque()
        for seed in seed_entities:
            sid = self.graph.resolve_entity_id(seed)
            if sid in self.graph._entities and sid not in visited:
                visited.add(sid)
                frontier.append((sid, 0))

        while frontier:
            curr, dist = frontier.popleft()
            if dist >= hops:
                continue
            for _, pred, nxt, _ in self.graph.neighbors(
                curr,
                direction="both",
                min_confidence=min_confidence,
                include_inferred=include_inferred,
                include_types=False,
            ):
                if allowed_preds is not None and pred not in allowed_preds:
                    continue
                if nxt in self.graph._entities and nxt not in visited:
                    visited.add(nxt)
                    frontier.append((nxt, dist + 1))

        sub = KnowledgeGraph(
            name=f"{self.graph.name}_subgraph",
            ontology=self.graph.ontology,
            auto_reason=False,
        )
        for eid in visited:
            orig = self.graph._entities[eid]
            sub.add_entity(
                orig.label,
                entity_id=orig.id,
                label=orig.label,
                aliases=orig.aliases,
                attributes=orig.attributes,
            )

        for key, triple in self.graph._triples.items():
            s, p, o = key
            if not include_inferred and triple.inferred:
                continue
            if triple.confidence < min_confidence:
                continue
            if allowed_preds is not None and p != "is_a" and p not in allowed_preds:
                continue
            if s in visited and (o in visited or p == "is_a"):
                if triple.is_asserted:
                    for prov in triple.asserted_provenances:
                        sub.add_triple(
                            s,
                            p,
                            o,
                            confidence=prov.confidence,
                            source=prov.source,
                            extractor=prov.extractor,
                            evidence=prov.evidence,
                            valid_from=triple.valid_from,
                            valid_until=triple.valid_until,
                            metadata=triple.metadata,
                        )
                elif include_inferred and triple.inferred_provenances:
                    best = max(triple.inferred_provenances, key=lambda x: x.confidence)
                    sub._add_inferred_triple(key, best)
        return sub

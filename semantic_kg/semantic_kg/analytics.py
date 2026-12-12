"""Graph analytics, link prediction, hybrid semantic search, GraphRAG, and quality metrics."""

from __future__ import annotations

from collections import Counter, defaultdict
from dataclasses import dataclass, field
import math
import random
import re
from typing import Any, Iterable

from .graph import KnowledgeGraph
from .models import SemanticPath, Triple, normalize_id
from .query import QueryEngine

_TOKEN_RE = re.compile(r"[a-z0-9]+")
_STOPWORDS = {
    "a", "an", "and", "are", "as", "at", "be", "by", "do", "does", "for",
    "from", "has", "have", "how", "in", "is", "it", "of", "on", "or", "that",
    "the", "to", "was", "were", "what", "when", "where", "which", "who",
    "why", "with", "about", "can", "could", "should", "would", "if", "into",
}


def _tokenize(text: str) -> list[str]:
    tokens = _TOKEN_RE.findall(text.lower())
    result: list[str] = []
    for tok in tokens:
        if tok in _STOPWORDS or len(tok) < 2:
            continue
        # Light plural stripping for better lexical recall
        if len(tok) > 4 and tok.endswith("ies"):
            tok = tok[:-3] + "y"
        elif len(tok) > 4 and tok.endswith("s") and not tok.endswith("ss"):
            tok = tok[:-1]
        result.append(tok)
    return result


class GraphAnalytics:
    """Structural and semantic analytics over a KnowledgeGraph."""

    def __init__(self, graph: KnowledgeGraph) -> None:
        self.graph = graph

    def _entity_edges(
        self,
        predicates: Iterable[str] | None = None,
        *,
        include_inferred: bool = True,
    ) -> list[Triple]:
        allowed = {normalize_id(p) for p in predicates} if predicates is not None else None
        edges: list[Triple] = []
        for triple in self.graph._triples.values():
            if triple.predicate == "is_a":
                continue
            if not include_inferred and triple.inferred:
                continue
            if allowed is not None and triple.predicate not in allowed:
                continue
            if triple.subject in self.graph._entities and triple.obj in self.graph._entities:
                edges.append(triple)
        return edges

    def pagerank(
        self,
        *,
        damping: float = 0.85,
        max_iter: int = 100,
        tol: float = 1e-7,
        predicates: Iterable[str] | None = None,
    ) -> dict[str, float]:
        """Compute confidence-weighted PageRank centrality over entities."""
        nodes = sorted(self.graph._entities.keys())
        n = len(nodes)
        if n == 0:
            return {}

        out_weights: dict[str, list[tuple[str, float]]] = defaultdict(list)
        out_total: dict[str, float] = defaultdict(float)
        for t in self._entity_edges(predicates):
            out_weights[t.subject].append((t.obj, t.confidence))
            out_total[t.subject] += t.confidence

        ranks = {node: 1.0 / n for node in nodes}
        base = (1.0 - damping) / n

        for _ in range(max_iter):
            new_ranks = {node: base for node in nodes}
            dangling_mass = sum(ranks[node] for node in nodes if out_total[node] == 0.0)
            dangling_share = damping * dangling_mass / n
            for node in nodes:
                new_ranks[node] += dangling_share

            for src, targets in out_weights.items():
                total_w = out_total[src]
                if total_w <= 0.0:
                    continue
                src_rank = ranks[src]
                for dst, w in targets:
                    new_ranks[dst] += damping * src_rank * (w / total_w)

            diff = sum(abs(new_ranks[node] - ranks[node]) for node in nodes)
            ranks = new_ranks
            if diff < tol:
                break

        return {k: round(v, 8) for k, v in sorted(ranks.items(), key=lambda kv: (-kv[1], kv[0]))}

    def personalized_pagerank(
        self,
        seeds: dict[str, float] | Iterable[str],
        *,
        damping: float = 0.85,
        max_iter: int = 100,
        tol: float = 1e-7,
        directed: bool = False,
        predicates: Iterable[str] | None = None,
    ) -> dict[str, float]:
        """Compute Personalized PageRank (spreading activation) from `seeds`."""
        nodes = sorted(self.graph._entities.keys())
        if not nodes:
            return {}

        if isinstance(seeds, dict):
            raw_seeds = {
                self.graph.resolve_entity_id(k): float(v)
                for k, v in seeds.items()
                if float(v) > 0.0
            }
        else:
            raw_seeds = {self.graph.resolve_entity_id(k): 1.0 for k in seeds}

        raw_seeds = {k: v for k, v in raw_seeds.items() if k in self.graph._entities}
        if not raw_seeds:
            return {node: 0.0 for node in nodes}

        seed_sum = sum(raw_seeds.values())
        teleport = {node: raw_seeds.get(node, 0.0) / seed_sum for node in nodes}

        adj: dict[str, list[tuple[str, float]]] = defaultdict(list)
        out_total: dict[str, float] = defaultdict(float)
        for t in self._entity_edges(predicates):
            adj[t.subject].append((t.obj, t.confidence))
            out_total[t.subject] += t.confidence
            if not directed:
                adj[t.obj].append((t.subject, t.confidence))
                out_total[t.obj] += t.confidence

        ranks = dict(teleport)
        for _ in range(max_iter):
            new_ranks = {node: (1.0 - damping) * teleport[node] for node in nodes}
            dangling_mass = sum(ranks[node] for node in nodes if out_total[node] == 0.0)
            if dangling_mass > 0.0:
                for node in nodes:
                    new_ranks[node] += damping * dangling_mass * teleport[node]

            for src, targets in adj.items():
                total_w = out_total[src]
                if total_w <= 0.0:
                    continue
                src_rank = ranks[src]
                for dst, w in targets:
                    new_ranks[dst] += damping * src_rank * (w / total_w)

            diff = sum(abs(new_ranks[node] - ranks[node]) for node in nodes)
            ranks = new_ranks
            if diff < tol:
                break

        return {k: round(v, 8) for k, v in sorted(ranks.items(), key=lambda kv: (-kv[1], kv[0]))}

    def degree_centrality(
        self,
        *,
        direction: str = "both",
        predicates: Iterable[str] | None = None,
    ) -> dict[str, float]:
        """Compute normalized degree centrality for each entity."""
        nodes = list(self.graph._entities.keys())
        n = len(nodes)
        if n <= 1:
            return {node: 0.0 for node in nodes}

        counts: dict[str, int] = {node: 0 for node in nodes}
        for t in self._entity_edges(predicates):
            if direction in ("out", "both"):
                counts[t.subject] += 1
            if direction in ("in", "both"):
                counts[t.obj] += 1

        denom = (n - 1) if direction in ("out", "in") else 2 * (n - 1)
        return {
            k: round(v / denom, 8)
            for k, v in sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))
        }

    def connected_components(self) -> list[set[str]]:
        """Return weakly connected components of entities, sorted largest first."""
        adj: dict[str, set[str]] = {eid: set() for eid in self.graph._entities}
        for t in self._entity_edges():
            adj[t.subject].add(t.obj)
            adj[t.obj].add(t.subject)

        visited: set[str] = set()
        components: list[set[str]] = []
        for eid in sorted(adj.keys()):
            if eid in visited:
                continue
            comp: set[str] = set()
            stack = [eid]
            while stack:
                curr = stack.pop()
                if curr in visited:
                    continue
                visited.add(curr)
                comp.add(curr)
                stack.extend(adj[curr] - visited)
            components.append(comp)

        components.sort(key=lambda c: (-len(c), min(c)))
        return components

    def detect_communities(
        self,
        *,
        max_iter: int = 50,
        seed: int = 42,
        predicates: Iterable[str] | None = None,
    ) -> list[set[str]]:
        """Detect entity communities using deterministic weighted label propagation."""
        nodes = sorted(self.graph._entities.keys())
        if not nodes:
            return []

        adj: dict[str, list[tuple[str, float]]] = {n: [] for n in nodes}
        for t in self._entity_edges(predicates):
            if t.subject == t.obj:
                continue
            adj[t.subject].append((t.obj, t.confidence))
            adj[t.obj].append((t.subject, t.confidence))

        labels = {n: n for n in nodes}
        rng = random.Random(seed)
        order = list(nodes)

        for _ in range(max_iter):
            rng.shuffle(order)
            changed = False
            for node in order:
                neighbors = adj[node]
                if not neighbors:
                    continue
                scores: dict[str, float] = defaultdict(float)
                for nbr, weight in neighbors:
                    scores[labels[nbr]] += weight
                best_label = min(
                    scores.keys(),
                    key=lambda lbl: (-scores[lbl], lbl),
                )
                if labels[node] != best_label:
                    labels[node] = best_label
                    changed = True
            if not changed:
                break

        groups: dict[str, set[str]] = defaultdict(set)
        for node, lbl in labels.items():
            groups[lbl].add(node)
        communities = list(groups.values())
        communities.sort(key=lambda c: (-len(c), min(c)))
        return communities

    def predict_links(
        self,
        *,
        entity_id: str | None = None,
        predicate: str | None = None,
        method: str = "adamic_adar",
        top_k: int = 10,
    ) -> list[tuple[str, str, str, float]]:
        """Predict missing semantic links `(subject, predicate, obj, score)`.

        Supported methods:
        - `"common_neighbors"`: shared neighbor count
        - `"adamic_adar"`: inverse-log-degree weighted shared neighbors
        - `"resource_allocation"`: inverse-degree weighted shared neighbors
        - `"relation_path"`: Path Ranking Algorithm (PRA)-style 2-hop relation-path scoring
        """
        pred_norm = normalize_id(predicate) if predicate is not None else "related_to"
        target_eid = self.graph.resolve_entity_id(entity_id) if entity_id is not None else None

        if method == "relation_path":
            if predicate is None:
                raise ValueError("method='relation_path' requires `predicate` to be specified")
            return self._predict_links_relation_path(target_eid, pred_norm, top_k)

        # Build undirected adjacency for topological predictors
        adj: dict[str, set[str]] = {eid: set() for eid in self.graph._entities}
        existing_pairs: set[tuple[str, str]] = set()
        for t in self._entity_edges():
            if t.subject == t.obj:
                continue
            if predicate is None or t.predicate == pred_norm:
                existing_pairs.add((t.subject, t.obj))
                existing_pairs.add((t.obj, t.subject))
            adj[t.subject].add(t.obj)
            adj[t.obj].add(t.subject)

        nodes = sorted(self.graph._entities.keys())
        if target_eid is not None:
            if target_eid not in adj:
                return []
            candidate_pairs = [
                (target_eid, other)
                for other in nodes
                if other != target_eid and (target_eid, other) not in existing_pairs
            ]
        else:
            candidate_pairs = []
            for i, u in enumerate(nodes):
                for v in nodes[i + 1 :]:
                    if (u, v) not in existing_pairs:
                        candidate_pairs.append((u, v))

        scored: list[tuple[str, str, str, float]] = []
        for u, v in candidate_pairs:
            common = adj[u] & adj[v]
            if not common:
                continue
            if method == "common_neighbors":
                score = float(len(common))
            elif method == "adamic_adar":
                score = sum(
                    1.0 / math.log(max(len(adj[z]), 2))
                    for z in common
                )
            elif method == "resource_allocation":
                score = sum(1.0 / max(len(adj[z]), 1) for z in common)
            else:
                raise ValueError(f"Unknown link prediction method: {method!r}")
            if score > 0.0:
                scored.append((u, pred_norm, v, round(score, 6)))

        scored.sort(key=lambda item: (-item[3], item[0], item[2]))
        return scored[:top_k]

    def _predict_links_relation_path(
        self,
        entity_id: str | None,
        predicate: str,
        top_k: int,
    ) -> list[tuple[str, str, str, float]]:
        """PRA-inspired 2-hop relation-path link predictor."""
        existing = {(k[0], k[2]) for k in self.graph._by_p.get(predicate, ())}
        if not existing:
            return []

        # Build directed + inverse-tagged adjacency for all non-is_a edges
        adj: dict[str, list[tuple[str, str]]] = defaultdict(list)
        for t in self._entity_edges():
            adj[t.subject].append((t.predicate, t.obj))
            adj[t.obj].append((f"inv:{t.predicate}", t.subject))

        # Count how often each 2-hop relation path (r1, r2) connects a positive pair vs any pair
        pos_path_counts: Counter[tuple[str, str]] = Counter()
        total_path_counts: Counter[tuple[str, str]] = Counter()
        pair_paths: dict[tuple[str, str], Counter[tuple[str, str]]] = defaultdict(Counter)

        sources = [entity_id] if entity_id is not None else sorted(self.graph._entities.keys())
        # First pass over all sources to learn empirical path precision for `predicate`
        for u in self.graph._entities:
            for r1, mid in adj.get(u, ()):
                for r2, v in adj.get(mid, ()):
                    if u == v:
                        continue
                    # Avoid trivial cycle using the target predicate itself
                    if r1 in (predicate, f"inv:{predicate}") and r2 in (predicate, f"inv:{predicate}"):
                        continue
                    path_sig = (r1, r2)
                    total_path_counts[path_sig] += 1
                    if (u, v) in existing:
                        pos_path_counts[path_sig] += 1

        # Compute smoothed precision weight per 2-hop relation signature
        path_weights: dict[tuple[str, str], float] = {}
        for path_sig, pos_cnt in pos_path_counts.items():
            # Laplace-smoothed precision
            path_weights[path_sig] = pos_cnt / (total_path_counts[path_sig] + 1.0)

        if not path_weights:
            return []

        # Score candidate pairs
        for u in sources:
            if u not in self.graph._entities:
                continue
            for r1, mid in adj.get(u, ()):
                for r2, v in adj.get(mid, ()):
                    if u == v or (u, v) in existing:
                        continue
                    path_sig = (r1, r2)
                    if path_sig in path_weights:
                        pair_paths[(u, v)][path_sig] += 1

        scored: list[tuple[str, str, str, float]] = []
        for (u, v), path_cnts in pair_paths.items():
            score = sum(
                path_weights[sig] * math.log1p(cnt)
                for sig, cnt in path_cnts.items()
            )
            if score > 0.0:
                scored.append((u, predicate, v, round(score, 6)))

        scored.sort(key=lambda item: (-item[3], item[0], item[2]))
        return scored[:top_k]

    def quality_report(self) -> dict[str, Any]:
        """Compute a comprehensive health and quality audit of the knowledge graph."""
        n_entities = len(self.graph._entities)
        n_triples = len(self.graph._triples)
        asserted = sum(1 for t in self.graph._triples.values() if t.is_asserted)
        inferred_only = sum(1 for t in self.graph._triples.values() if t.inferred)

        entity_edges = self._entity_edges()
        possible_edges = n_entities * (n_entities - 1)
        density = (len(entity_edges) / possible_edges) if possible_edges > 0 else 0.0

        components = self.connected_components()
        largest_comp = len(components[0]) if components else 0
        largest_ratio = (largest_comp / n_entities) if n_entities > 0 else 1.0

        connected_nodes: set[str] = set()
        for t in entity_edges:
            connected_nodes.add(t.subject)
            connected_nodes.add(t.obj)
        orphans = sorted(set(self.graph._entities.keys()) - connected_nodes)
        orphan_rate = (len(orphans) / n_entities) if n_entities > 0 else 0.0

        confidences = [t.confidence for t in self.graph._triples.values()]
        avg_conf = (sum(confidences) / len(confidences)) if confidences else 1.0
        min_conf = min(confidences) if confidences else 1.0

        with_prov = sum(1 for t in self.graph._triples.values() if len(t.provenances) > 0)
        prov_cov = (with_prov / n_triples) if n_triples > 0 else 1.0

        typed_entities = sum(1 for e in self.graph._entities.values() if len(e.types) > 0)
        type_cov = (typed_entities / n_entities) if n_entities > 0 else 1.0

        issues = self.graph.validate()
        errors = [i for i in issues if i.severity == "error"]
        warnings = [i for i in issues if i.severity == "warning"]

        # Composite health score in [0.0, 1.0]
        error_penalty = min(0.5, 0.15 * len(errors))
        warning_penalty = min(0.15, 0.02 * len(warnings))
        raw_score = (
            0.35 * avg_conf
            + 0.25 * prov_cov
            + 0.20 * (1.0 - orphan_rate)
            + 0.20 * type_cov
            - error_penalty
            - warning_penalty
        )
        health_score = round(max(0.0, min(1.0, raw_score)), 4)

        return {
            "entity_count": n_entities,
            "triple_count": n_triples,
            "asserted_count": asserted,
            "inferred_only_count": inferred_only,
            "inference_expansion_ratio": round(inferred_only / max(asserted, 1), 4),
            "density": round(density, 6),
            "connected_components": len(components),
            "largest_component_ratio": round(largest_ratio, 4),
            "orphan_entities": orphans,
            "orphan_rate": round(orphan_rate, 4),
            "avg_confidence": round(avg_conf, 4),
            "min_confidence": round(min_conf, 4),
            "provenance_coverage": round(prov_cov, 4),
            "typed_entity_coverage": round(type_cov, 4),
            "validation_errors": len(errors),
            "validation_warnings": len(warnings),
            "issues": issues,
            "health_score": health_score,
        }


@dataclass
class GraphRAGContext:
    """Structured evidence package retrieved from the KG to answer a natural-language question."""

    question: str
    seed_entities: list[str] = field(default_factory=list)
    ranked_entities: list[tuple[str, float]] = field(default_factory=list)
    triples: list[Triple] = field(default_factory=list)
    paths: list[SemanticPath] = field(default_factory=list)
    graph: KnowledgeGraph | None = None

    def to_prompt_text(self) -> str:
        """Render retrieved facts and connecting paths as a clean LLM/human context block."""
        lines = [f"Question: {self.question}", ""]
        if self.ranked_entities:
            lines.append("Relevant Entities:")
            for eid, score in self.ranked_entities:
                lbl = self.graph.get_label(eid) if self.graph else eid
                ent = self.graph.get_entity(eid) if self.graph else None
                types_str = f" [{', '.join(sorted(ent.types))}]" if ent and ent.types else ""
                lines.append(f"  - {lbl}{types_str} (score={score:.3f})")
            lines.append("")

        if self.paths and self.graph is not None:
            qe = QueryEngine(self.graph)
            lines.append("Connecting Paths:")
            for path in self.paths:
                lines.append(f"  - {qe.format_path(path)}")
            lines.append("")

        if self.triples:
            lines.append("Supporting Facts:")
            for t in self.triples:
                s_lbl = self.graph.get_label(t.subject) if self.graph else t.subject
                o_lbl = self.graph.get_label(t.obj) if self.graph else t.obj
                rel = t.predicate.replace("_", " ")
                tag = "inferred" if t.inferred else "asserted"
                lines.append(
                    f"  - {s_lbl} {rel} {o_lbl} (confidence={t.confidence:.2f}, {tag})"
                )
        return "\n".join(lines)


class SemanticSearch:
    """Hybrid lexical (BM25) + graph spreading-activation search and GraphRAG retrieval."""

    def __init__(self, graph: KnowledgeGraph) -> None:
        self.graph = graph
        self._docs: dict[str, list[str]] = {}
        self._tf: dict[str, Counter[str]] = {}
        self._df: Counter[str] = Counter()
        self._avgdl: float = 1.0
        self._build_index()

    def _build_index(self) -> None:
        self._docs.clear()
        self._tf.clear()
        self._df.clear()

        for eid, ent in self.graph._entities.items():
            # Boost label and aliases so exact entity mentions score strongly
            parts: list[str] = [ent.label, ent.label, ent.label]
            for alias in ent.aliases:
                parts.extend([alias, alias])
            for t in ent.types:
                parts.append(t.replace("_", " "))
            for k, v in ent.attributes.items():
                parts.append(f"{k} {v}")

            # Include immediate incident triple verbalizations
            for key in self.graph._by_s.get(eid, ()):
                tr = self.graph._triples[key]
                parts.append(f"{tr.predicate.replace('_', ' ')} {self.graph.get_label(tr.obj)}")
            for key in self.graph._by_o.get(eid, ()):
                tr = self.graph._triples[key]
                parts.append(f"{self.graph.get_label(tr.subject)} {tr.predicate.replace('_', ' ')}")

            tokens = _tokenize(" ".join(parts))
            self._docs[eid] = tokens
            tf = Counter(tokens)
            self._tf[eid] = tf
            for tok in tf:
                self._df[tok] += 1

        if self._docs:
            self._avgdl = max(
                sum(len(d) for d in self._docs.values()) / len(self._docs),
                1.0,
            )

    def lexical_search(
        self,
        query_text: str,
        *,
        top_k: int = 10,
        entity_type: str | None = None,
    ) -> list[tuple[str, float]]:
        """Rank entities purely by BM25 lexical similarity over entity profiles."""
        q_tokens = _tokenize(query_text)
        if not q_tokens or not self._docs:
            return []

        n_docs = len(self._docs)
        k1 = 1.5
        b = 0.75
        target_type = normalize_id(entity_type) if entity_type else None

        scores: list[tuple[str, float]] = []
        for eid, doc_tokens in self._docs.items():
            if target_type is not None:
                ent = self.graph._entities[eid]
                if not any(self.graph.ontology.is_subclass_of(t, target_type) for t in ent.types):
                    continue
            tf = self._tf[eid]
            dl = len(doc_tokens)
            score = 0.0
            for tok in q_tokens:
                freq = tf.get(tok, 0)
                if freq == 0:
                    continue
                df = self._df[tok]
                idf = math.log(1.0 + (n_docs - df + 0.5) / (df + 0.5))
                denom = freq + k1 * (1.0 - b + b * dl / self._avgdl)
                score += idf * (freq * (k1 + 1.0) / denom)
            if score > 0.0:
                scores.append((eid, round(score, 6)))

        scores.sort(key=lambda kv: (-kv[1], kv[0]))
        return scores[:top_k]

    def search(
        self,
        query_text: str,
        *,
        top_k: int = 5,
        graph_weight: float = 0.45,
        entity_type: str | None = None,
    ) -> list[tuple[str, float]]:
        """Hybrid semantic search combining BM25 lexical relevance with Personalized PageRank."""
        # Step 1: lexical match across ALL entities (so query mentions of other types act as seeds!)
        lex_all = self.lexical_search(query_text, top_k=max(10, top_k * 2))
        if not lex_all:
            return []

        lex_map = dict(lex_all)
        max_lex = max(lex_map.values(), default=1.0)
        lex_norm = {eid: val / max_lex for eid, val in lex_map.items()}

        # Step 2: spreading activation via Personalized PageRank from top lexical seeds
        seed_weights = dict(lex_all[:5])
        ppr = GraphAnalytics(self.graph).personalized_pagerank(
            seed_weights, damping=0.80, directed=False
        )
        max_ppr = max(ppr.values(), default=1.0)
        ppr_norm = {eid: val / max(max_ppr, 1e-12) for eid, val in ppr.items()}

        target_type = normalize_id(entity_type) if entity_type else None
        combined: list[tuple[str, float]] = []
        for eid in self.graph._entities:
            if target_type is not None:
                ent = self.graph._entities[eid]
                if not any(self.graph.ontology.is_subclass_of(t, target_type) for t in ent.types):
                    continue
            l_score = lex_norm.get(eid, 0.0)
            g_score = ppr_norm.get(eid, 0.0)
            total = (1.0 - graph_weight) * l_score + graph_weight * g_score
            if total > 1e-6:
                combined.append((eid, round(total, 6)))

        combined.sort(key=lambda kv: (-kv[1], kv[0]))
        return combined[:top_k]

    def retrieve_context(
        self,
        question: str,
        *,
        top_entities: int = 5,
        hops: int = 2,
        max_facts: int = 25,
    ) -> GraphRAGContext:
        """Retrieve a compact, multi-hop GraphRAG evidence subgraph for `question`."""
        lex_hits = self.lexical_search(question, top_k=4)
        seed_entities = [eid for eid, _ in lex_hits]
        ranked = self.search(question, top_k=top_entities, graph_weight=0.45)
        ranked_ids = [eid for eid, _ in ranked]
        focus_set = set(seed_entities) | set(ranked_ids)

        qe = QueryEngine(self.graph)
        paths: list[SemanticPath] = []
        # Find connecting paths between pairs of seed entities to expose multi-hop bridges
        for i, src in enumerate(seed_entities):
            for dst in seed_entities[i + 1 :]:
                found = qe.find_paths(src, dst, max_hops=max(hops, 3), directed=False, limit=2)
                paths.extend(found)

        # Collect triples: prioritize path edges, then edges between ranked nodes, then neighborhood
        selected_keys: list[tuple[str, str, str]] = []
        seen: set[tuple[str, str, str]] = set()

        def add_key(k: tuple[str, str, str]) -> None:
            if k not in seen and k in self.graph._triples:
                seen.add(k)
                selected_keys.append(k)

        for path in paths:
            for step in path.steps:
                add_key((step.subject, step.predicate, step.obj))

        # Edges connecting any two focus entities
        for eid in ranked_ids:
            for key in self.graph._by_s.get(eid, ()):
                if key[2] in focus_set:
                    add_key(key)
            for key in self.graph._by_o.get(eid, ()):
                if key[0] in focus_set:
                    add_key(key)

        # High-confidence incident facts around top ranked entities
        for eid in ranked_ids:
            incident = list(self.graph._by_s.get(eid, ())) + list(self.graph._by_o.get(eid, ()))
            incident.sort(
                key=lambda k: (
                    0 if not self.graph._triples[k].inferred else 1,
                    -self.graph._triples[k].confidence,
                    k,
                )
            )
            for key in incident:
                if len(selected_keys) >= max_facts:
                    break
                add_key(key)
            if len(selected_keys) >= max_facts:
                break

        triples = [self.graph._triples[k] for k in selected_keys[:max_facts]]
        return GraphRAGContext(
            question=question,
            seed_entities=seed_entities,
            ranked_entities=ranked,
            triples=triples,
            paths=paths,
            graph=self.graph,
        )

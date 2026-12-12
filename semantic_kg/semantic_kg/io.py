"""Serialization and export utilities: JSON, N-Triples, Turtle, Graphviz DOT, Markdown."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from .graph import KnowledgeGraph


def to_json(graph: KnowledgeGraph, *, indent: int = 2) -> str:
    """Serialize the full knowledge graph (entities, triples, provenance, ontology) to JSON."""
    return json.dumps(graph.snapshot(), indent=indent, sort_keys=True)


def from_json(payload: str, *, auto_reason: bool = True) -> KnowledgeGraph:
    """Deserialize a KnowledgeGraph losslessly from JSON."""
    data = json.loads(payload)
    kg = KnowledgeGraph(name=data.get("name", "default"), auto_reason=auto_reason)
    kg.restore(data)
    return kg


def save_json(graph: KnowledgeGraph, path: str | Path, *, indent: int = 2) -> None:
    """Write the serialized KnowledgeGraph JSON to disk."""
    Path(path).write_text(to_json(graph, indent=indent), encoding="utf-8")


def load_json(path: str | Path, *, auto_reason: bool = True) -> KnowledgeGraph:
    """Load a KnowledgeGraph from a JSON file on disk."""
    return from_json(Path(path).read_text(encoding="utf-8"), auto_reason=auto_reason)


def _escape_nt_literal(val: Any) -> str:
    s = str(val).replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    return f'"{s}"'


def to_ntriples(
    graph: KnowledgeGraph,
    *,
    base_uri: str = "http://example.org/kg/",
    include_inferred: bool = True,
) -> str:
    """Export triples and entity labels in W3C N-Triples format."""
    base = base_uri.rstrip("/") + "/"
    lines: list[str] = []

    for eid, ent in sorted(graph._entities.items()):
        s_uri = f"<{base}entity/{eid}>"
        lines.append(
            f"{s_uri} <http://www.w3.org/2000/01/rdf-schema#label> "
            f"{_escape_nt_literal(ent.label)} ."
        )
        for attr_k, attr_v in sorted(ent.attributes.items()):
            lines.append(
                f"{s_uri} <{base}attr/{attr_k}> {_escape_nt_literal(attr_v)} ."
            )

    for key, triple in sorted(graph._triples.items()):
        if not include_inferred and triple.inferred:
            continue
        s, p, o = key
        s_uri = f"<{base}entity/{s}>"
        if p == "is_a":
            p_uri = "<http://www.w3.org/1999/02/22-rdf-syntax-ns#type>"
            o_uri = f"<{base}class/{o}>"
        else:
            p_uri = f"<{base}rel/{p}>"
            o_uri = f"<{base}entity/{o}>"
        lines.append(f"{s_uri} {p_uri} {o_uri} .")

    return "\n".join(lines) + ("\n" if lines else "")


def to_turtle(
    graph: KnowledgeGraph,
    *,
    base_uri: str = "http://example.org/kg/",
    include_inferred: bool = True,
) -> str:
    """Export the knowledge graph in human-readable W3C Turtle format."""
    base = base_uri.rstrip("/") + "/"
    lines: list[str] = [
        f"@prefix ent: <{base}entity/> .",
        f"@prefix rel: <{base}rel/> .",
        f"@prefix cls: <{base}class/> .",
        f"@prefix attr: <{base}attr/> .",
        "@prefix rdf: <http://www.w3.org/1999/02/22-rdf-syntax-ns#> .",
        "@prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .",
        "",
    ]

    for eid, ent in sorted(graph._entities.items()):
        preds: list[str] = [f"rdfs:label {_escape_nt_literal(ent.label)}"]
        for attr_k, attr_v in sorted(ent.attributes.items()):
            preds.append(f"attr:{attr_k} {_escape_nt_literal(attr_v)}")
        for key in sorted(graph._by_s.get(eid, ())):
            triple = graph._triples[key]
            if not include_inferred and triple.inferred:
                continue
            _, p, o = key
            if p == "is_a":
                preds.append(f"rdf:type cls:{o}")
            else:
                preds.append(f"rel:{p} ent:{o}")
        block = f"ent:{eid}\n    " + " ;\n    ".join(preds) + " ."
        lines.append(block)
        lines.append("")

    return "\n".join(lines)


def to_dot(
    graph: KnowledgeGraph,
    *,
    include_inferred: bool = True,
    include_types: bool = False,
) -> str:
    """Export the knowledge graph to Graphviz DOT format for visualization."""
    lines: list[str] = [f'digraph "{graph.name}" {{', "  rankdir=LR;"]
    for eid, ent in sorted(graph._entities.items()):
        types_tag = f"\\n[{', '.join(sorted(ent.types))}]" if ent.types else ""
        label = ent.label.replace('"', '\\"')
        lines.append(f'  "{eid}" [label="{label}{types_tag}"];')

    for key, triple in sorted(graph._triples.items()):
        if not include_inferred and triple.inferred:
            continue
        if not include_types and triple.predicate == "is_a":
            continue
        s, p, o = key
        style = ', style="dashed"' if triple.inferred else ""
        lines.append(f'  "{s}" -> "{o}" [label="{p}"{style}];')

    lines.append("}")
    return "\n".join(lines) + "\n"


def to_markdown(graph: KnowledgeGraph, *, include_inferred: bool = True) -> str:
    """Export a clean human-readable Markdown summary of the knowledge graph."""
    st = graph.stats()
    lines: list[str] = [
        f"# Knowledge Graph: {graph.name}",
        "",
        f"- **Entities**: {st['entities']}",
        f"- **Triples**: {st['triples']} "
        f"(asserted: {st['asserted_triples']}, inferred-only: {st['inferred_only_triples']})",
        f"- **Predicates**: {st['predicates']}",
        "",
        "## Entities",
        "",
    ]
    for eid, ent in sorted(graph._entities.items()):
        types_str = f" ({', '.join(sorted(ent.types))})" if ent.types else ""
        lines.append(f"- **{ent.label}** (`{eid}`){types_str}")

    lines.extend(["", "## Facts", ""])
    for key, triple in sorted(graph._triples.items()):
        if not include_inferred and triple.inferred:
            continue
        s, p, o = key
        tag = "inferred" if triple.inferred else "asserted"
        lines.append(
            f"- {graph.get_label(s)} **{p.replace('_', ' ')}** {graph.get_label(o)} "
            f"*(conf={triple.confidence:.2f}, {tag})*"
        )

    return "\n".join(lines) + "\n"

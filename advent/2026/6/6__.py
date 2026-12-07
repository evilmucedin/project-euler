#!/bin/python3

import sys
from typing import List

import matplotlib.pyplot as plt
import networkx as nx

sys.setrecursionlimit(100000)
FILE = sys.argv[1] if len(sys.argv) > 1 else "input.txt"


def read_lines_to_list() -> List[str]:
    lines: List[str] = []
    with open(FILE, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            lines.append(line)

    return lines


def part_one():
    lines = read_lines_to_list()

    G = nx.Graph()
    for line in lines:
        [id, lights] = line.split("-", 1)
        lights = lights.split(",")
        G.add_edges_from([(int(id), int(l)) for l in lights])

    answer = nx.center(G)[0]
    print(f"Part 1: {answer}")


def part_two():
    lines = read_lines_to_list()

    G = nx.DiGraph()
    for line in lines:
        [id, lights] = line.split("-", 1)
        lights = lights.split(",")
        G.add_edges_from([(int(id), int(l)) for l in lights])

    pos = nx.nx_agraph.graphviz_layout(G)
    nx.draw_networkx(
        G,
        pos,
        font_size=8,
        node_color=["green" if node in [1, 2, 3, 2026] else "grey" for node in G],
    )
    plt.show()

    print(f"Part 2: go look at the graph I guess")


part_one()
part_two()


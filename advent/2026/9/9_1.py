#!/usr/bin/env python3
"""Advent of Code 2026, Day 9, Part 1: Peaceful Parlor."""

import sys
from collections import deque

# Directions: up, right, down, left.
DIRS = [(-1, 0), (0, 1), (1, 0), (0, -1)]
OPP = [2, 3, 0, 1]

SHAPES = {
    "|": frozenset({0, 2}),
    "-": frozenset({1, 3}),
    "F": frozenset({1, 2}),
    "7": frozenset({2, 3}),
    "L": frozenset({0, 1}),
    "J": frozenset({0, 3}),
}
COST = {"|": 2, "-": 3, "F": 5, "7": 7, "L": 11, "J": 13}
OBSTACLE = frozenset({"#"})


def solve(text):
    grid = [line for line in text.splitlines() if line.strip()]
    h, w = len(grid), len(grid[0])
    dom = {}
    for r in range(h):
        for c in range(w):
            ch = grid[r][c]
            if ch == "#":
                dom[r, c] = {"#"}
            elif ch == ".":
                dom[r, c] = set(SHAPES)
            else:
                dom[r, c] = {ch}

    def conn(shape, d):
        return shape != "#" and d in SHAPES[shape]

    def possible(cell, d):
        """Set of booleans: can `cell` connect / not connect in direction d."""
        return {conn(s, d) for s in dom[cell]}

    def revise(cell):
        """Prune shapes of `cell` inconsistent with neighbours. True if changed."""
        r, c = cell
        keep = set()
        for s in dom[cell]:
            ok = True
            for d, (dr, dc) in enumerate(DIRS):
                nb = (r + dr, c + dc)
                want = conn(s, d)
                have = possible(nb, OPP[d]) if nb in dom else {False}
                if want not in have:
                    ok = False
                    break
            if ok:
                keep.add(s)
        if keep != dom[cell]:
            dom[cell] = keep
            return True
        return False

    queue = deque(cell for cell, d in dom.items() if len(d) > 1)
    queued = set(queue)
    while queue:
        cell = queue.popleft()
        queued.discard(cell)
        if revise(cell):
            if not dom[cell]:
                raise ValueError(f"contradiction at {cell}")
            r, c = cell
            for dr, dc in DIRS:
                nb = (r + dr, c + dc)
                if nb in dom and len(dom[nb]) > 1 and nb not in queued:
                    queue.append(nb)
                    queued.add(nb)

    total = 0
    for (r, c), d in dom.items():
        if len(d) == 1:
            (s,) = d
            if s in COST:
                total += COST[s] * (1 + r + 1000 * c)
    return total


EXAMPLES = [
    ("...#..\n......\nF...F.\nL..7..\n......\n...#..\n", 290521),
    ("F-7\n|#|\nL-J\n", 50104),
    (
        "..........\n.|.F..|...\n..|....-..\n...L.F-..J\nL...#...-.\n"
        ".....-...|\n..7#L..|..\n|.........\n..||..-.-.\n..........\n",
        1853455,
    ),
]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        print(solve(f.read()))


if __name__ == "__main__":
    for example, expected in EXAMPLES:
        got = solve(example)
        assert got == expected, (got, expected)
    main()

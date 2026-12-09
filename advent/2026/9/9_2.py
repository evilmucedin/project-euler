#!/usr/bin/env python3
"""Advent of Code 2026, Day 9, Part 2: Peaceful Parlor.

Every non-obstruction tile must lie on one closed loop (a Hamiltonian
cycle). Each edge between adjacent open tiles is a variable (unknown / on /
off). We propagate degree-2 constraints and forbid any edge that would close
a loop early, and backtrack when stuck.
"""

import sys

UNK, ON, OFF = 0, 1, 2
# Directions: up, right, down, left.
DIRS = [(-1, 0), (0, 1), (1, 0), (0, -1)]
SHAPES = {
    "|": (0, 2),
    "-": (1, 3),
    "F": (1, 2),
    "7": (2, 3),
    "L": (0, 1),
    "J": (0, 3),
}
SHAPE_OF = {frozenset(v): k for k, v in SHAPES.items()}
COST = {"|": 2, "-": 3, "F": 5, "7": 7, "L": 11, "J": 13}


class Contradiction(Exception):
    pass


class Board:
    def __init__(self, text):
        self.grid = [line for line in text.splitlines() if line.strip()]
        h, w = len(self.grid), len(self.grid[0])
        self.h, self.w = h, w
        self.cells = [(r, c) for r in range(h) for c in range(w) if self.grid[r][c] != "#"]
        self.index = {rc: i for i, rc in enumerate(self.cells)}
        self.n = len(self.cells)
        # Edges: endpoints a < b; per-cell adjacency lists of (edge, neighbour, dir).
        self.edges = []
        self.adj = [[] for _ in range(self.n)]
        self.edge_at = {}
        for i, (r, c) in enumerate(self.cells):
            for d, (dr, dc) in enumerate(DIRS):
                j = self.index.get((r + dr, c + dc))
                if j is None:
                    continue
                if i < j:
                    self.edge_at[i, j] = len(self.edges)
                    self.edges.append((i, j))
                e = self.edge_at[min(i, j), max(i, j)]
                self.adj[i].append((e, j, d))


class State:
    __slots__ = ("es", "on", "unk", "end", "total")

    def copy(self):
        s = State()
        s.es = self.es[:]
        s.on = self.on[:]
        s.unk = self.unk[:]
        s.end = self.end[:]
        s.total = self.total
        return s


def set_edge(board, st, e, val, queue):
    if st.es[e] == val:
        return
    if st.es[e] != UNK:
        raise Contradiction
    st.es[e] = val
    a, b = board.edges[e]
    for x in (a, b):
        st.unk[x] -= 1
        if val == ON:
            st.on[x] += 1
        queue.append(x)
    if val == ON:
        st.total += 1
        pa, pb = st.end[a], st.end[b]
        if pa == b:  # closes a loop
            if st.total != board.n:
                raise Contradiction
            return
        st.end[pa], st.end[pb] = pb, pa
        # Forbid an edge directly joining the two new ends early.
        if st.total < board.n - 1:
            key = (min(pa, pb), max(pa, pb))
            f = board.edge_at.get(key)
            if f is not None and st.es[f] == UNK:
                set_edge(board, st, f, OFF, queue)


def propagate(board, st, queue):
    while queue:
        x = queue.pop()
        on, unk = st.on[x], st.unk[x]
        if on > 2 or on + unk < 2:
            raise Contradiction
        if unk == 0:
            continue
        if on == 2:
            val = OFF
        elif on + unk == 2:
            val = ON
        else:
            continue
        for e, _, _ in board.adj[x]:
            if st.es[e] == UNK:
                set_edge(board, st, e, val, queue)


def choose(board, st):
    """Pick a cell to branch on: fewest unknown edges, preferring path ends."""
    best, best_key = None, None
    for x in range(board.n):
        unk = st.unk[x]
        if unk == 0:
            continue
        key = (unk - (st.on[x] == 1), unk)
        if best_key is None or key < best_key:
            best, best_key = x, key
            if key[0] <= 1:
                break
    return best


def solve_state(board, st):
    stack = [st]
    while stack:
        st = stack.pop()
        x = choose(board, st)
        if x is None:
            if st.total == board.n:
                return st
            continue
        options = [e for e, _, _ in board.adj[x] if st.es[e] == UNK]
        # Try each edge ON (the last pushed is tried first); also the
        # remaining "all off" case is implied by the cell needing degree 2.
        for e in reversed(options):
            child = st.copy()
            q = []
            try:
                set_edge(board, child, e, ON, q)
                propagate(board, child, q)
            except Contradiction:
                continue
            stack.append(child)
        # Branching on "edge e ON" for each unknown e is complete because the
        # cell still needs at least one more edge from among them.
    return None


def solve(text):
    board = Board(text)
    st = State()
    st.es = [UNK] * len(board.edges)
    st.on = [0] * board.n
    st.unk = [len(a) for a in board.adj]
    st.end = list(range(board.n))
    st.total = 0
    queue = list(range(board.n))
    for i, (r, c) in enumerate(board.cells):
        ch = board.grid[r][c]
        if ch == ".":
            continue
        want = set(SHAPES[ch])
        dirs = {d: e for e, _, d in board.adj[i]}
        if not want <= dirs.keys():
            raise ValueError(f"trace at {(r, c)} points off the board")
        for d, e in dirs.items():
            set_edge(board, st, e, ON if d in want else OFF, queue)
    propagate(board, st, queue)
    st = solve_state(board, st)
    if st is None:
        raise ValueError("no single loop exists")

    total = 0
    for i, (r, c) in enumerate(board.cells):
        shape = SHAPE_OF[frozenset(d for e, _, d in board.adj[i] if st.es[e] == ON)]
        total += COST[shape] * (1 + r + 1000 * c)
    return total


EXAMPLES = [
    ("...#..\n......\nF...F.\nL..7..\n......\n...#..\n", 662985),
    ("F-7\n|#|\nL-J\n", 50104),
    (
        "..........\n.|.F..|...\n..|....-..\n...L.F-..J\nL...#...-.\n"
        ".....-...|\n..7#L..|..\n|.........\n..||..-.-.\n..........\n",
        2663193,
    ),
]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        print(solve(f.read()))


if __name__ == "__main__":
    sys.setrecursionlimit(100000)
    for example, expected in EXAMPLES:
        got = solve(example)
        assert got == expected, (got, expected)
    main()

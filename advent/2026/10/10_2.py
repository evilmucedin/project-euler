#!/usr/bin/env python3
"""Advent of Code 2026, Day 10, Part 2: Icy Expanse (broadcast mode).

In every region each robot lives in its own walled-off compartment holding
exactly one shelter, so robots never interact. Each compartment is then a
deterministic automaton (cells x {U, D, L, R} -> cell), and the answer for a
region is the shortest instruction word that drives all automata to their
shelter simultaneously: a shortest path over the product of the robots' positions. It is found
with A*, using as a lower bound the maximum over robot pairs of the exact
two-robot distance (precomputed by reverse BFS on each pair's product).

Compartments with identical behaviour (same relabelled transition table,
start and shelter) are deduplicated, since they always move in lockstep.
"""

import heapq
import sys
from collections import defaultdict, deque

DIRS = ((-1, 0), (1, 0), (0, -1), (0, 1))  # U, D, L, R

EXAMPLE = """\
###################
#@#...#@....#@....#
#.#.#.#.###.#.#####
#...#.#.#.#.#.#...#
#.#####.#.#.#.#.#.#
#....S#...#S#...#S#
###################

#########################
#@..#.#@....#@..#.#@....#
#.###.#.#####.#.#.#####.#
#.....#.#...#.#.#.#.#...#
#####.#.#.###.###.#.#.###
#....S#....S#....S#....S#
#########################

#########################
#@..#...#@....#.#@......#
#.#.#.#.#.#####.#.#.#####
#.#...#.#.#.....#.#.....#
#.#######.#.###.#.#####.#
#...#...#.#...#.#.#...#.#
#.#.#.###.###.#.#.###.#.#
#.#....S#.....#S#...#..S#
#########################
"""


def automaton(grid, start):
    """Relabel the compartment reachable from `start` in BFS order (start=0).

    Returns (transitions, shelter) where transitions[d][i] is the cell
    reached from cell i under direction d (or i itself if blocked).
    """
    h, w = len(grid), len(grid[0])
    index = {start: 0}
    order = [start]
    q = deque([start])
    while q:
        r, c = q.popleft()
        for dr, dc in DIRS:
            n = (r + dr, c + dc)
            if 0 <= n[0] < h and 0 <= n[1] < w and grid[n[0]][n[1]] != "#" and n not in index:
                index[n] = len(order)
                order.append(n)
                q.append(n)
    trans = []
    for dr, dc in DIRS:
        row = []
        for r, c in order:
            n = (r + dr, c + dc)
            row.append(index.get(n, index[r, c]))
        trans.append(tuple(row))
    shelters = [index[p] for p in order if grid[p[0]][p[1]] == "S"]
    assert len(shelters) == 1, "each robot must have exactly one shelter"
    return tuple(trans), shelters[0]


def pair_distances(a, b):
    """Exact remaining-instruction counts for the two-robot product automaton.

    Maps (cell_a, cell_b) -> fewest broadcasts to bring both robots to their
    shelters at once; computed by reverse BFS from the joint goal.
    """
    (ta, sa), (tb, sb) = a, b
    rev = defaultdict(list)
    for x in range(len(ta[0])):
        for y in range(len(tb[0])):
            for k in range(4):
                rev[ta[k][x], tb[k][y]].append((x, y))
    goal = (sa, sb)
    dist = {goal: 0}
    q = deque([goal])
    while q:
        cur = q.popleft()
        for prev in rev[cur]:
            if prev not in dist:
                dist[prev] = dist[cur] + 1
                q.append(prev)
    return dist


def region_cost(block):
    grid = [line for line in block.splitlines() if line.strip()]
    robots = [(r, c) for r, row in enumerate(grid) for c, ch in enumerate(row) if ch == "@"]
    autos = sorted({automaton(grid, rb) for rb in robots})
    n = len(autos)
    goal = tuple(s for _, s in autos)
    start = (0,) * n
    if n == 1:
        pairs = [(0, 0, pair_distances(autos[0], autos[0]))]
    else:
        pairs = [(i, j, pair_distances(autos[i], autos[j]))
                 for i in range(n) for j in range(i + 1, n)]

    def h(state):
        best = 0
        for i, j, pd in pairs:
            v = pd.get((state[i], state[j]))
            if v is None:
                return None  # this pair can never finish together
            best = max(best, v)
        return best

    # A* search; h is a max of exact sub-problem distances, hence consistent.
    h0 = h(start)
    if h0 is None:
        raise ValueError("robots cannot all reach shelters simultaneously")
    dist = {start: 0}
    heap = [(h0, 0, start)]
    while heap:
        _, g, state = heapq.heappop(heap)
        if state == goal:
            return g
        if g > dist[state]:
            continue
        for k in range(4):
            nxt = tuple(autos[i][0][k][state[i]] for i in range(n))
            if g + 1 < dist.get(nxt, float("inf")):
                hn = h(nxt)
                if hn is not None:
                    dist[nxt] = g + 1
                    heapq.heappush(heap, (g + 1 + hn, g + 1, nxt))
    raise ValueError("robots cannot all reach shelters simultaneously")


def solve(text):
    result = 1
    for block in text.strip().split("\n\n"):
        result *= region_cost(block)
    return result


def main():
    costs = [region_cost(b) for b in EXAMPLE.strip().split("\n\n")]
    assert costs == [21, 16, 34], costs
    assert solve(EXAMPLE) == 21 * 16 * 34
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        print(solve(f.read()))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Advent of Code 2026, Day 10, Part 2: Icy Expanse (broadcast mode).

In every region each robot lives in its own walled-off compartment holding
exactly one shelter, so robots never interact. Each compartment is then a
deterministic automaton (cells x {U, D, L, R} -> cell), and the answer for a
region is the shortest instruction word that drives all automata to their
shelter simultaneously: a shortest path over the product of robot positions.

Compartments with identical behaviour (same relabelled transition table,
start and shelter) are deduplicated, since they always move in lockstep.

The shortest path is found with Dial's bucket-queue A* (LIFO tie-breaking
within each f-bucket prefers smaller h) using an adaptive consistent heuristic:
- Pairwise Pattern Database (exact 2-robot reverse-BFS distances) when all
  pairwise product sizes V_i * V_j <= PAIR_LIMIT.
- Lazy Tree-Path Shortest Common Supersequence (SCS) when n == 2 with large
  tree compartments (every tree path to the shelter must appear as a
  subsequence of any valid broadcast word).
- Directional-count 0-1 BFS lower bound sum_d max_i c_{i,d}(s_i) as a general
  linear-time fallback for large non-tree compartments.
"""

import sys
from collections import deque

DIRS = ((-1, 0), (1, 0), (0, -1), (0, 1))  # U, D, L, R
PAIR_LIMIT = 50_000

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


def _single_robot_distance(auto):
    trans, shelter = auto
    dist = [-1] * len(trans[0])
    dist[0] = 0
    q = deque([0])
    while q:
        u = q.popleft()
        if u == shelter:
            return dist[u]
        nd = dist[u] + 1
        for d in range(4):
            v = trans[d][u]
            if dist[v] == -1:
                dist[v] = nd
                q.append(v)
    raise ValueError("robots cannot all reach shelters simultaneously")


def _pair_distances(a, b):
    """Exact 2-robot distances to (shelter_a, shelter_b) via reverse BFS."""
    ta, sa = a
    tb, sb = b
    na, nb = len(ta[0]), len(tb[0])
    ra = [[[] for _ in range(na)] for _ in range(4)]
    rb = [[[] for _ in range(nb)] for _ in range(4)]
    for d in range(4):
        for u in range(na):
            ra[d][ta[d][u]].append(u)
        for v in range(nb):
            rb[d][tb[d][v]].append(v)
    dist = [-1] * (na * nb)
    goal = sa * nb + sb
    dist[goal] = 0
    q = deque([goal])
    while q:
        cur = q.popleft()
        nd = dist[cur] + 1
        x, y = divmod(cur, nb)
        for d in range(4):
            pxs = ra[d][x]
            if not pxs:
                continue
            pys = rb[d][y]
            if not pys:
                continue
            for px in pxs:
                base = px * nb
                for py in pys:
                    idx = base + py
                    if dist[idx] == -1:
                        dist[idx] = nd
                        q.append(idx)
    return dist


def _tree_to_shelter(auto):
    """If `auto` is a tree, return (parent, dir_to_parent, depth) rooted at shelter."""
    trans, shelter = auto
    v_count = len(trans[0])
    edge_count = sum(1 for d in range(4) for u in range(v_count) if trans[d][u] != u) // 2
    if edge_count != v_count - 1:
        return None
    rev = [[] for _ in range(v_count)]
    for d in range(4):
        row = trans[d]
        for u in range(v_count):
            v = row[u]
            if v != u:
                rev[v].append((u, d))
    parent = [-1] * v_count
    pdir = [-1] * v_count
    depth = [-1] * v_count
    depth[shelter] = 0
    q = deque([shelter])
    while q:
        v = q.popleft()
        for u, d in rev[v]:
            if depth[u] == -1:
                depth[u] = depth[v] + 1
                parent[u] = v
                pdir[u] = d
                q.append(u)
    return parent, pdir, depth


def _dir_counts_01bfs(auto):
    """For each direction d, compute min number of d-moves from u to shelter."""
    trans, shelter = auto
    v_count = len(trans[0])
    rev = [[] for _ in range(v_count)]
    for d in range(4):
        row = trans[d]
        for u in range(v_count):
            rev[row[u]].append((u, d))
    inf = 10**9
    counts = []
    for td in range(4):
        dist = [inf] * v_count
        dist[shelter] = 0
        dq = deque([shelter])
        while dq:
            v = dq.popleft()
            dv = dist[v]
            for u, d in rev[v]:
                nd = dv + (1 if d == td else 0)
                if nd < dist[u]:
                    dist[u] = nd
                    if d == td:
                        dq.append(u)
                    else:
                        dq.appendleft(u)
        counts.append(dist)
    return counts


def _dial_astar_tuple(trans, start, goal, heuristic):
    """Dial's bucket-queue A* over tuple states with a consistent heuristic."""
    h0 = heuristic(start)
    if h0 < 0:
        raise ValueError("robots cannot all reach shelters simultaneously")
    n = len(trans)
    buckets = {h0: [(0, start)]}
    g_best = {start: 0}
    cur_f = h0
    remaining = 1
    while remaining:
        while cur_f not in buckets or not buckets[cur_f]:
            cur_f += 1
        gc, s = buckets[cur_f].pop()
        remaining -= 1
        if gc > g_best[s]:
            continue
        if s == goal:
            return gc
        ng = gc + 1
        for k in range(4):
            ns = tuple(trans[i][k][s[i]] for i in range(n))
            prev = g_best.get(ns)
            if prev is None or ng < prev:
                nh = heuristic(ns)
                if nh < 0:
                    continue
                g_best[ns] = ng
                nf = ng + nh
                b = buckets.get(nf)
                if b is not None:
                    b.append((ng, ns))
                else:
                    buckets[nf] = [(ng, ns)]
                remaining += 1
    raise ValueError("robots cannot all reach shelters simultaneously")


def _solve_two_trees_scs(auto0, auto1, tree0, tree1):
    """Dial's bucket-queue A* for 2 large tree automata using lazy SCS heuristic."""
    t0, sh0 = auto0
    t1, sh1 = auto1
    p0, d0, dep0 = tree0
    p1, d1, dep1 = tree1
    v0, v1 = len(p0), len(p1)

    lcs = [-1] * (v0 * v1)
    for u in range(v0):
        lcs[u * v1 + sh1] = 0
    base_sh0 = sh0 * v1
    for v in range(v1):
        lcs[base_sh0 + v] = 0

    def get_scs(u, v):
        key = u * v1 + v
        val = lcs[key]
        if val == -1:
            stack = [(u, v, key)]
            while stack:
                cu, cv, ck = stack[-1]
                if lcs[ck] != -1:
                    stack.pop()
                    continue
                if d0[cu] == d1[cv]:
                    nu, nv = p0[cu], p1[cv]
                    nk = nu * v1 + nv
                    nv_val = lcs[nk]
                    if nv_val != -1:
                        lcs[ck] = 1 + nv_val
                        stack.pop()
                    else:
                        stack.append((nu, nv, nk))
                else:
                    nu, nv = p0[cu], p1[cv]
                    k1 = nu * v1 + cv
                    k2 = cu * v1 + nv
                    v1_val = lcs[k1]
                    v2_val = lcs[k2]
                    if v1_val != -1 and v2_val != -1:
                        lcs[ck] = v1_val if v1_val >= v2_val else v2_val
                        stack.pop()
                    else:
                        if v1_val == -1:
                            stack.append((nu, cv, k1))
                        if v2_val == -1:
                            stack.append((cu, nv, k2))
            val = lcs[key]
        return dep0[u] + dep1[v] - val

    h0 = get_scs(0, 0)
    goal_key = sh0 * v1 + sh1
    g_best = [-1] * (v0 * v1)
    g_best[0] = 0
    buckets = {h0: [(0, 0, 0)]}
    cur_f = h0
    remaining = 1
    while remaining:
        while cur_f not in buckets or not buckets[cur_f]:
            cur_f += 1
        gc, x, y = buckets[cur_f].pop()
        remaining -= 1
        key = x * v1 + y
        if gc > g_best[key]:
            continue
        if key == goal_key:
            return gc
        ng = gc + 1
        for k in range(4):
            nx = t0[k][x]
            ny = t1[k][y]
            nkey = nx * v1 + ny
            prev = g_best[nkey]
            if prev == -1 or ng < prev:
                g_best[nkey] = ng
                nf = ng + get_scs(nx, ny)
                b = buckets.get(nf)
                if b is not None:
                    b.append((ng, nx, ny))
                else:
                    buckets[nf] = [(ng, nx, ny)]
                remaining += 1
    raise ValueError("robots cannot all reach shelters simultaneously")


def region_cost(block):
    grid = [line for line in block.splitlines() if line.strip()]
    robots = [(r, c) for r, row in enumerate(grid) for c, ch in enumerate(row) if ch == "@"]
    autos = sorted({automaton(grid, rb) for rb in robots})
    n = len(autos)
    goal = tuple(s for _, s in autos)
    start = (0,) * n
    if start == goal:
        return 0
    if n == 1:
        return _single_robot_distance(autos[0])

    sizes = [len(a[0][0]) for a in autos]
    trans = [a[0] for a in autos]
    max_pair = max(sizes[i] * sizes[j] for i in range(n) for j in range(i + 1, n))

    if max_pair <= PAIR_LIMIT:
        pairs = [
            (i, j, sizes[j], _pair_distances(autos[i], autos[j]))
            for i in range(n)
            for j in range(i + 1, n)
        ]

        def h_pair(s):
            best = 0
            for i, j, nb, dist in pairs:
                v = dist[s[i] * nb + s[j]]
                if v < 0:
                    return -1
                if v > best:
                    best = v
            return best

        return _dial_astar_tuple(trans, start, goal, h_pair)

    if n == 2:
        tree0 = _tree_to_shelter(autos[0])
        tree1 = _tree_to_shelter(autos[1])
        if tree0 is not None and tree1 is not None:
            return _solve_two_trees_scs(autos[0], autos[1], tree0, tree1)

    counts = [_dir_counts_01bfs(a) for a in autos]

    def h_dir(s):
        return (
            max(counts[i][0][s[i]] for i in range(n))
            + max(counts[i][1][s[i]] for i in range(n))
            + max(counts[i][2][s[i]] for i in range(n))
            + max(counts[i][3][s[i]] for i in range(n))
        )

    return _dial_astar_tuple(trans, start, goal, h_dir)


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

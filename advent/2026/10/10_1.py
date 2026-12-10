#!/usr/bin/env python3
"""Advent of Code 2026, Day 10, Part 1: Icy Expanse.

Each region's answer is a minimum-cost assignment of robots to shelters,
with BFS maze distances as costs. Since robots and shelters are
interchangeable (unlabeled), a minimum-cost matching can always be realised
without collisions: whenever one robot would block another's route, the two
can swap their remaining routes/targets without increasing the total.
"""

import sys
from collections import deque
from functools import lru_cache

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


def bfs(grid, start):
    h, w = len(grid), len(grid[0])
    dist = {start: 0}
    q = deque([start])
    while q:
        r, c = q.popleft()
        for nr, nc in ((r - 1, c), (r + 1, c), (r, c - 1), (r, c + 1)):
            if 0 <= nr < h and 0 <= nc < w and grid[nr][nc] != "#" and (nr, nc) not in dist:
                dist[nr, nc] = dist[r, c] + 1
                q.append((nr, nc))
    return dist


def region_cost(block):
    grid = [line for line in block.splitlines() if line.strip()]
    robots, shelters = [], []
    for r, row in enumerate(grid):
        for c, ch in enumerate(row):
            if ch == "@":
                robots.append((r, c))
            elif ch == "S":
                shelters.append((r, c))
    inf = float("inf")
    cost = []
    for rb in robots:
        d = bfs(grid, rb)
        cost.append([d.get(s, inf) for s in shelters])

    n = len(robots)

    @lru_cache(maxsize=None)
    def best(i, used):
        # Assign robots i.. to unused shelters (bitmask `used`).
        if i == n:
            return 0
        return min(
            (cost[i][j] + best(i + 1, used | (1 << j))
             for j in range(len(shelters)) if not used >> j & 1),
            default=inf,
        )

    return best(0, 0)


def solve(text):
    result = 1
    for block in text.strip().split("\n\n"):
        result *= region_cost(block)
    return result


def main():
    costs = [region_cost(b) for b in EXAMPLE.strip().split("\n\n")]
    assert costs == [28, 36, 48], costs
    assert solve(EXAMPLE) == 48384
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        print(solve(f.read()))


if __name__ == "__main__":
    main()

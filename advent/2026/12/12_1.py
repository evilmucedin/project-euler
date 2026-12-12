#!/usr/bin/env python3
"""Advent of Code 2026, Day 12, Part 1: Unfathomable Workshop."""

from collections import deque
import heapq
import re
import sys

ROOM_HEADER_RE = re.compile(r'^Room "(.)":$')
DIRS = ("N", "S", "W", "E")

EXAMPLE = """\
Room "T":

92tt9
2929t
TTt2T
ttt29
99t9t

##.##
##..#
..#..
#...#
##.##


Room "t":

t9tt9
9t2tt
t9t9t
tt22t
9tt29

##.##
##..#
..#..
#..##
##.##


Room "9":

92229
ttt9t
t2ttt
t9t29
9tt9t

##.##
###.#
..#..
#.###
##.##


Room "2":

92299
222t2
222t2
9t222
29229

##.##
#..##
..#..
##..#
##.##
"""


def parse(text):
    """Parse room schematics into {name: (recursive_grid, mundane_grid)}."""
    blocks = re.split(r"\n\n+(?=Room )", text.strip())
    rooms = {}
    size = None
    for block in blocks:
        lines = [line.strip() for line in block.splitlines() if line.strip()]
        match = ROOM_HEADER_RE.match(lines[0])
        if not match:
            raise ValueError(f"Unrecognized room header: {lines[0]!r}")
        name = match.group(1)
        body = lines[1:]
        if len(body) % 2 != 0:
            raise ValueError(f"Room {name!r} has odd number of grid lines: {len(body)}")
        n = len(body) // 2
        if size is None:
            size = n
        elif n != size:
            raise ValueError(f"Room {name!r} has size {n}, expected {size}")
        rec = body[:n]
        mun = body[n:]
        if any(len(row) != n for row in rec) or any(len(row) != n for row in mun):
            raise ValueError(f"Room {name!r} grid is not {n}x{n}")
        rooms[name] = (rec, mun)
    return rooms, size


def compute_mundane_dists(rooms, n):
    """Compute shortest-path distances between the 4 single doorways of each mundane room."""
    mid = n // 2
    doors = {"N": (0, mid), "S": (n - 1, mid), "W": (mid, 0), "E": (mid, n - 1)}
    dists = {}
    for name, (_, mun) in rooms.items():
        top = [c for c in range(n) if mun[0][c] == "."]
        bot = [c for c in range(n) if mun[n - 1][c] == "."]
        left = [r for r in range(n) if mun[r][0] == "."]
        right = [r for r in range(n) if mun[r][n - 1] == "."]
        if (top, bot, left, right) != ([mid], [mid], [mid], [mid]):
            raise ValueError(f"Room {name!r} has unexpected doorway positions")

        dmap = {d: {} for d in DIRS}
        for d1, start in doors.items():
            queue = deque([(start, 0)])
            vis = {start: 0}
            while queue:
                (r, c), dist = queue.popleft()
                for dr, dc in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                    nr, nc = r + dr, c + dc
                    if 0 <= nr < n and 0 <= nc < n and mun[nr][nc] == "." and (nr, nc) not in vis:
                        vis[(nr, nc)] = dist + 1
                        queue.append(((nr, nc), dist + 1))
            for d2, end in doors.items():
                if d1 != d2 and end in vis:
                    dmap[d1][d2] = vis[end]
        dists[name] = dmap
    return dists


def cross_neighbor(r, c, d, n):
    if d == "N" and r > 0:
        return (r - 1, c, "S")
    if d == "S" and r < n - 1:
        return (r + 1, c, "N")
    if d == "W" and c > 0:
        return (r, c - 1, "E")
    if d == "E" and c < n - 1:
        return (r, c + 1, "W")
    return None


def verify_isolated_non_center_ports(rooms, n, conn):
    """Verify every non-center outer boundary port is a dead end (cannot reach any other boundary port).

    By induction on recursion depth, this guarantees that at every level only the single center
    doorway on each side of a room can participate in paths entering and exiting that room.
    """
    mid = n // 2
    boundary = set()
    non_mid = []
    for i in range(n):
        for port in ((0, i, "N"), (n - 1, i, "S"), (i, 0, "W"), (i, n - 1, "E")):
            boundary.add(port)
            if i != mid:
                non_mid.append(port)

    for name, (rec, _) in rooms.items():
        for start in non_mid:
            queue = deque([start])
            vis = {start}
            while queue:
                r, c, d = queue.popleft()
                for d2 in conn[rec[r][c]][d]:
                    nxt = (r, c, d2)
                    if nxt not in vis:
                        vis.add(nxt)
                        queue.append(nxt)
                nxt = cross_neighbor(r, c, d, n)
                if nxt is not None and nxt not in vis:
                    vis.add(nxt)
                    queue.append(nxt)
            if (vis & boundary) - {start}:
                raise ValueError(
                    f"Room {name!r} has active non-center boundary port {start}"
                )


def expand_once(rooms, n, prev_dists, target_rooms=None):
    """Lift 4-door shortest-path metrics across one recursive grid level."""
    mid = n // 2
    mid_ports = {
        "N": (0, mid, "N"),
        "S": (n - 1, mid, "S"),
        "W": (mid, 0, "W"),
        "E": (mid, n - 1, "E"),
    }
    names = target_rooms if target_rooms is not None else rooms.keys()
    new_dists = {}
    for name in names:
        rec, _ = rooms[name]
        dmap = {d: {} for d in DIRS}
        for d1 in DIRS:
            if target_rooms is not None and d1 != "W":
                continue
            start = mid_ports[d1]
            pq = [(0, start)]
            best = {start: 0}
            while pq:
                cost, (r, c, d) = heapq.heappop(pq)
                if cost > best[(r, c, d)]:
                    continue
                for d2, weight in prev_dists[rec[r][c]][d].items():
                    nxt = (r, c, d2)
                    ncost = cost + weight
                    if ncost < best.get(nxt, float("inf")):
                        best[nxt] = ncost
                        heapq.heappush(pq, (ncost, nxt))
                nxt = cross_neighbor(r, c, d, n)
                if nxt is not None:
                    ncost = cost + 1
                    if ncost < best.get(nxt, float("inf")):
                        best[nxt] = ncost
                        heapq.heappush(pq, (ncost, nxt))
            for d2, end in mid_ports.items():
                if d1 != d2 and end in best:
                    dmap[d1][d2] = best[end]
        new_dists[name] = dmap
    return new_dists


def connectivity_signature(dists):
    return {
        name: {d: frozenset(dmap[d].keys()) for d in DIRS}
        for name, dmap in dists.items()
    }


def solve(text, expansions=8, root="T"):
    """Find fewest steps from leftmost to rightmost column after `expansions` recursive expansions."""
    rooms, n = parse(text)
    dists = compute_mundane_dists(rooms, n)
    verified_sigs = set()

    # Start with one recursive deployment of `root`, then `expansions` further recursive expansions.
    total_levels = expansions + 1
    for level in range(total_levels):
        sig = connectivity_signature(dists)
        sig_key = tuple(
            (name, tuple((d, sig[name][d]) for d in DIRS))
            for name in sorted(sig)
        )
        if sig_key not in verified_sigs:
            verify_isolated_non_center_ports(rooms, n, sig)
            verified_sigs.add(sig_key)

        if level == total_levels - 1:
            dists = expand_once(rooms, n, dists, target_rooms=(root,))
        else:
            dists = expand_once(rooms, n, dists)

    return dists[root]["W"]["E"]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        print(solve(f.read()))


if __name__ == "__main__":
    assert solve(EXAMPLE, expansions=0) == 40
    assert solve(EXAMPLE, expansions=1) == 222
    assert solve(EXAMPLE, expansions=8) == 19472200
    main()

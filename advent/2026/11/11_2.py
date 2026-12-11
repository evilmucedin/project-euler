#!/usr/bin/env python3
"""Advent of Code 2026, Day 11, Part 2: Sprawling Warehouse.

Work backwards from the target output `{2026}`, maintaining the exact preimage
as a sorted list of disjoint, non-adjacent closed integer intervals `[l, r]`.

For each instruction executed in reverse:
- Unconditional `acc = acc + X` shifts every interval by `-X`.
- Unconditional `acc = X - acc` reflects every interval to `[X - r, X - l]`
  and reverses the list order.
- Conditional `... if acc < Y` splits the preimage into the taken branch
  (transformed preimage intersected with `(-inf, Y - 1]`) and the untaken
  branch (current preimage intersected with `[Y, +inf)`). Since all taken
  intervals lie strictly below all untaken intervals, concatenating them
  preserves sorted order and requires at most one seam merge at `(Y - 1, Y)`.
- Conditional `... if acc > Y` is symmetric: untaken (`<= Y`) followed by
  taken (`>= Y + 1`), with at most one seam merge at `(Y, Y + 1)`.
"""

import re
import sys

ADD_RE = re.compile(
    r"^acc\s*=\s*acc\s*\+\s*([+-]?\d+)(?:\s+if\s+acc\s*([<>])\s*([+-]?\d+))?$"
)
SUB_RE = re.compile(
    r"^acc\s*=\s*([+-]?\d+)\s*-\s*acc(?:\s+if\s+acc\s*([<>])\s*([+-]?\d+))?$"
)

EXAMPLE = """\
acc = acc + 48 if acc < 460
acc = 1538 - acc
acc = 2109 - acc if acc > 1055
acc = acc + 513
acc = acc + -8 if acc > 1554
acc = 3937 - acc
acc = 4773 - acc if acc > 2385
acc = acc + 1 if acc > 2380
acc = 4765 - acc if acc < 2382
acc = acc + -1 if acc < 2384
acc = 4769 - acc if acc < 2385
acc = acc + -359
"""

EXAMPLE_LOCATIONS = [
    412, 415, 416, 421, 422, 423, 424, 429, 430, 433, 438, 441, 442, 447,
    448, 449, 450, 455, 456, 459, 460, 463, 464, 469, 470, 471, 472, 477,
    478, 481, 486, 489, 490, 495, 496, 497, 498, 503, 504, 507,
]


def parse(text):
    program = []
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line:
            continue
        m = ADD_RE.match(line)
        if m:
            cmp_op = m.group(2)
            program.append(("+", int(m.group(1)), cmp_op, int(m.group(3)) if cmp_op else None))
            continue
        m = SUB_RE.match(line)
        if m:
            cmp_op = m.group(2)
            program.append(("-", int(m.group(1)), cmp_op, int(m.group(3)) if cmp_op else None))
            continue
        raise ValueError(f"Unrecognized instruction: {line!r}")
    return program


def concat_merge(left, right):
    if left and right and left[-1][1] + 1 == right[0][0]:
        left[-1] = (left[-1][0], right[0][1])
        left.extend(right[1:])
        return left
    left.extend(right)
    return left


def inv_step(intervals, instr):
    op, x, cmp_op, y = instr
    if cmp_op is None:
        if op == "+":
            return [(l - x, r - x) for l, r in intervals]
        return [(x - r, x - l) for l, r in reversed(intervals)]

    if cmp_op == "<":
        limit = y - 1
        if op == "+":
            taken = [
                (l - x, r - x if r - x < limit else limit)
                for l, r in intervals
                if l - x <= limit
            ]
        else:
            taken = [
                (x - r, x - l if x - l < limit else limit)
                for l, r in reversed(intervals)
                if x - r <= limit
            ]
        not_taken = [(l if l > y else y, r) for l, r in intervals if r >= y]
        return concat_merge(taken, not_taken)

    limit = y + 1
    not_taken = [(l, r if r < y else y) for l, r in intervals if l <= y]
    if op == "+":
        taken = [
            (l - x if l - x > limit else limit, r - x)
            for l, r in intervals
            if r - x >= limit
        ]
    else:
        taken = [
            (x - r if x - r > limit else limit, x - l)
            for l, r in reversed(intervals)
            if x - l >= limit
        ]
    return concat_merge(not_taken, taken)


def preimage_intervals(text, target=2026):
    intervals = [(target, target)]
    for instr in reversed(parse(text)):
        intervals = inv_step(intervals, instr)
    return intervals


def solve(text, target=2026):
    return sum(r - l + 1 for l, r in preimage_intervals(text, target))


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        print(solve(f.read()))


if __name__ == "__main__":
    example_ivs = preimage_intervals(EXAMPLE, 2026)
    example_vals = [v for l, r in example_ivs for v in range(l, r + 1)]
    assert example_vals == EXAMPLE_LOCATIONS, example_vals
    assert solve(EXAMPLE) == 40
    main()

#!/usr/bin/env python3
"""Advent of Code 2026, Day 11, Part 1: Sprawling Warehouse."""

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


def run(program, acc=2026):
    for op, x, cmp_op, y in program:
        if cmp_op == "<" and not (acc < y):
            continue
        if cmp_op == ">" and not (acc > y):
            continue
        if op == "+":
            acc = acc + x
        else:
            acc = x - acc
    return acc


def solve(text, initial=2026):
    return run(parse(text), initial)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        print(solve(f.read()))


if __name__ == "__main__":
    assert solve("acc = acc + -3\n", initial=11) == 8
    assert solve("acc = acc + -3\nacc = 93 - acc\n", initial=11) == 85
    assert solve("acc = acc + 10 if acc < 100\n", initial=90) == 100
    assert solve("acc = acc + 10 if acc < 100\nacc = acc + 10 if acc < 100\n", initial=90) == 100
    assert solve(EXAMPLE) == 3545
    main()

#!/usr/bin/env python3
"""Advent of Code 2026, Day 7, Part 1: find the coordinates of SHOVEL."""

import re
import sys
from fractions import Fraction

ABS_RE = re.compile(r"^([A-Z]+) is at (-?\d+),(-?\d+)$")
REL_RE = re.compile(r"^([A-Z]+) is ([+-]?\d+),([+-]?\d+) from ([A-Z]+)$")
MID_RE = re.compile(r"^([A-Z]+) is between ([A-Z]+) and ([A-Z]+)$")


def parse(lines):
    rules = {}
    for line in lines:
        line = line.strip()
        if not line:
            continue
        if m := ABS_RE.match(line):
            rules[m[1]] = ("at", int(m[2]), int(m[3]))
        elif m := REL_RE.match(line):
            rules[m[1]] = ("rel", int(m[2]), int(m[3]), m[4])
        elif m := MID_RE.match(line):
            rules[m[1]] = ("mid", m[2], m[3])
        else:
            raise ValueError(f"Unrecognized line: {line!r}")
    return rules


def deps(rule):
    if rule[0] == "rel":
        return [rule[3]]
    if rule[0] == "mid":
        return [rule[1], rule[2]]
    return []


def resolve(rules, target):
    """Resolve only what `target` needs, iteratively (no recursion limit)."""
    pos = {}
    visiting = set()
    stack = [target]
    while stack:
        name = stack[-1]
        if name in pos:
            stack.pop()
            continue
        rule = rules[name]
        missing = [d for d in deps(rule) if d not in pos]
        if missing:
            if name in visiting:
                raise ValueError(f"Cycle detected at {name}")
            visiting.add(name)
            stack.extend(missing)
            continue
        if rule[0] == "at":
            pos[name] = (Fraction(rule[1]), Fraction(rule[2]))
        elif rule[0] == "rel":
            bx, by = pos[rule[3]]
            pos[name] = (bx + rule[1], by + rule[2])
        else:
            (ax, ay), (bx, by) = pos[rule[1]], pos[rule[2]]
            pos[name] = ((ax + bx) / 2, (ay + by) / 2)
        visiting.discard(name)
        stack.pop()
    return pos[target]


def fmt(v):
    return str(v.numerator) if v.denominator == 1 else str(float(v))


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        rules = parse(f)
    x, y = resolve(rules, "SHOVEL")
    print(f"{fmt(x)},{fmt(y)}")


if __name__ == "__main__":
    main()

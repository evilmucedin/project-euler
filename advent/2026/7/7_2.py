#!/usr/bin/env python
"""Advent of Code 2026, Day 7, Part 2: find the coordinates of X.

Many locations are never placed directly, and many have several
instructions. So every line is a linear equation, solved separately for
each axis with exact sparse Gauss-Jordan elimination:
    N is at a,b          ->  N = a
    N is +d,+e from M    ->  N - M = d
    N is between A and B ->  2N - A - B = 0
"""

import re
import sys
from fractions import Fraction

ABS_RE = re.compile(r"^([A-Z]+) is at ([+-]?\d+),([+-]?\d+)$")
REL_RE = re.compile(r"^([A-Z]+) is ([+-]?\d+),([+-]?\d+) from ([A-Z]+)$")
MID_RE = re.compile(r"^([A-Z]+) is between ([A-Z]+) and ([A-Z]+)$")

TARGET = "X"


def add(row, var, coef):
    value = row.get(var, Fraction(0)) + coef
    if value:
        row[var] = value
    else:
        row.pop(var, None)


def parse(lines):
    """Return per-axis lists of equations (coefficients dict, constant)."""
    eqs = ([], [])
    for line in lines:
        line = line.strip()
        if not line:
            continue
        for axis in (0, 1):
            row = {}
            if m := ABS_RE.match(line):
                add(row, m[1], Fraction(1))
                const = Fraction(int(m[2 + axis]))
            elif m := REL_RE.match(line):
                add(row, m[1], Fraction(1))
                add(row, m[4], Fraction(-1))
                const = Fraction(int(m[2 + axis]))
            elif m := MID_RE.match(line):
                add(row, m[1], Fraction(2))
                add(row, m[2], Fraction(-1))
                add(row, m[3], Fraction(-1))
                const = Fraction(0)
            else:
                raise ValueError(f"Unrecognized line: {line!r}")
            eqs[axis].append((row, const))
    return eqs


def solve(eqs, target):
    """Sparse Gauss-Jordan elimination; returns the value of `target`."""
    pivots = {}  # pivot var -> (row with row[var] == 1, const)
    for row, const in eqs:
        row = dict(row)
        # Reduce the new equation by the existing pivots.
        for var in [v for v in row if v in pivots]:
            k = row.get(var)
            if not k:
                continue
            prow, pconst = pivots[var]
            for u, cu in prow.items():
                add(row, u, -k * cu)
            const -= k * pconst
        if not row:
            if const:
                raise ValueError("Inconsistent instructions")
            continue
        var = next(iter(row))
        k = row[var]
        row = {u: cu / k for u, cu in row.items()}
        const /= k
        # Eliminate the new pivot from every other pivot row.
        for pvar, (prow, pconst) in pivots.items():
            kk = prow.get(var)
            if kk:
                for u, cu in row.items():
                    add(prow, u, -kk * cu)
                pivots[pvar] = (prow, pconst - kk * const)
        pivots[var] = (row, const)

    if target not in pivots or len(pivots[target][0]) != 1:
        raise ValueError(f"{target} is not uniquely determined")
    return pivots[target][1]


def fmt(v):
    return str(v.numerator) if v.denominator == 1 else str(float(v))


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        eqs = parse(f)
    x, y = (solve(eqs[axis], TARGET) for axis in (0, 1))
    print(f"{fmt(x)},{fmt(y)}")


if __name__ == "__main__":
    main()

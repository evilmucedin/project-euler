#!/usr/bin/env python3
"""Advent of Code 2026, Day 7, Part 2: find the coordinates of X.

Independent cross-check of 7_2.py (exact sparse Gauss-Jordan) using NumPy.
Simple constraint propagation is not enough on the real input, so every
instruction (including repeated ones for the same name) is a linear equation:
    N is at a,b          ->  N = (a,b)
    N is +d,+e from M    ->  N - M = (d,e)
    N is between A and B ->  2N - A - B = 0
The system is underdetermined overall, so we solve it by least squares and
check that X is uniquely determined: e_X must lie in the row space of A.
"""

import re
import sys

import numpy as np

ABS_RE = re.compile(r"^([A-Z]+) is at ([+-]?\d+),([+-]?\d+)$")
REL_RE = re.compile(r"^([A-Z]+) is ([+-]?\d+),([+-]?\d+) from ([A-Z]+)$")
MID_RE = re.compile(r"^([A-Z]+) is between ([A-Z]+) and ([A-Z]+)$")

TARGET = "X"


def build(lines):
    index = {}
    rows, rhs = [], []

    def var(name):
        return index.setdefault(name, len(index))

    for line in lines:
        line = line.strip()
        if not line:
            continue
        if m := ABS_RE.match(line):
            rows.append({var(m[1]): 1})
            rhs.append((int(m[2]), int(m[3])))
        elif m := REL_RE.match(line):
            rows.append({var(m[1]): 1, var(m[4]): -1})
            rhs.append((int(m[2]), int(m[3])))
        elif m := MID_RE.match(line):
            row = {var(m[1]): 2}
            for name in (m[2], m[3]):
                row[var(name)] = row.get(var(name), 0) - 1
            rows.append(row)
            rhs.append((0, 0))
        else:
            raise ValueError(f"Unrecognized line: {line!r}")

    a = np.zeros((len(rows), len(index)))
    for i, row in enumerate(rows):
        for j, coef in row.items():
            a[i, j] = coef
    return a, np.array(rhs, dtype=float), index


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        a, b, index = build(f)
    t = index[TARGET]

    # X is determined iff e_X = A^T w for some w.
    e = np.zeros(a.shape[1])
    e[t] = 1
    w = np.linalg.lstsq(a.T, e, rcond=None)[0]
    if np.abs(a.T @ w - e).max() > 1e-6:
        raise ValueError(f"{TARGET} is not uniquely determined")

    sol = np.linalg.lstsq(a, b, rcond=None)[0]
    if np.abs(a @ sol - b).max() > 1e-6:
        raise ValueError("Inconsistent instructions")

    x, y = sol[t]
    rx, ry = round(x), round(y)
    if abs(x - rx) > 1e-6 or abs(y - ry) > 1e-6:
        print(f"{x},{y}")
    else:
        print(f"{rx},{ry}")


if __name__ == "__main__":
    main()

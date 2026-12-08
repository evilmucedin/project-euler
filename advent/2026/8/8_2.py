#!/usr/bin/env python3
"""Advent of Code 2026, Day 8, Part 2: Word Pass.

The string after step n has length L(n) = m + n(n+1)/2 (m = len(seed)).
Step n appends s[n-1 .. 2n-2] reversed, i.e. the k-th appended letter
(0-indexed) is s[2n-2-k]. So any position can be mapped back to an earlier
one until it lands inside the seed - no need to build the huge string.
"""

import sys
from math import isqrt

OFFSET = 100000000000000


def parse(text):
    params = {}
    for line in text.splitlines():
        if ":" in line:
            key, value = line.split(":", 1)
            params[key.strip().lower()] = value.strip()
    return params["seed"], int(params["password start"]), int(params["password length"])


def char_at(seed, p):
    """Letter at 0-indexed position p of the infinitely extended string."""
    m = len(seed)
    while p >= m:
        # smallest n with L(n) = m + n(n+1)/2 > p
        t = p - m
        n = (isqrt(8 * t + 1) - 1) // 2
        while n * (n + 1) // 2 <= t:
            n += 1
        while n > 1 and (n - 1) * n // 2 > t:
            n -= 1
        k = p - (m + (n - 1) * n // 2)
        p = 2 * n - 2 - k
    return seed[p]


def password(seed, start, length):
    return "".join(char_at(seed, start - 1 + i) for i in range(length))


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        seed, start, length = parse(f.read())
    print(password(seed, start + OFFSET, length))


if __name__ == "__main__":
    assert password("abcde", 60, 8) == "dceacbed"
    assert password("abcde", 60 + OFFSET, 8) == "edebcaac"
    main()

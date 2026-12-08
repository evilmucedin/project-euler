#!/usr/bin/env python3
"""Advent of Code 2026, Day 8, Part 1: Word Pass."""

import sys


def parse(text):
    params = {}
    for line in text.splitlines():
        if ":" in line:
            key, value = line.split(":", 1)
            params[key.strip().lower()] = value.strip()
    return params["seed"], int(params["password start"]), int(params["password length"])


def password(seed, start, length):
    s = list(seed)
    need = start + length - 1  # 1-indexed end position
    n = 0
    while len(s) < need:
        n += 1
        s.extend(reversed(s[n - 1:2 * n - 1]))
    return "".join(s[start - 1:start - 1 + length])


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(path) as f:
        seed, start, length = parse(f.read())
    print(password(seed, start, length))


if __name__ == "__main__":
    assert password("abcde", 60, 8) == "dceacbed"
    main()

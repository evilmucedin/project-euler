#!/usr/bin/env python

from collections import Counter
import heapq
import math
import sys

def solve(input_text: str):
    # Parse all integer container IDs from the input
    ids = [int(x) for x in input_text.split()]
    counts = Counter(ids)

    # Part 1: Product of the 3 most common IDs
    top_3 = heapq.nlargest(3, counts.keys(), key=counts.get)
    part_1 = math.prod(top_3)

    # Part 2: Product of the 3 least common IDs
    bottom_3 = heapq.nsmallest(3, counts.keys(), key=counts.get)
    part_2 = math.prod(bottom_3)

    return part_1, part_2

if __name__ == "__main__":
    # Reads from 'input.txt' or standard input
    filename = sys.argv[1] if len(sys.argv) > 1 else "input.txt"
    with open(filename, "r", encoding="utf-8") as f:
        p1, p2 = solve(f.read())
        print(f"Part 1: {p1}")
        print(f"Part 2: {p2}")


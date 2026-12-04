#!/usr/bin/env python

from collections import defaultdict
import sys

def read_input(filename='input.txt'):
    with open(filename, 'r') as f:
        lines = [line.strip() for line in f if line.strip()]

    trees = set()
    for y, line in enumerate(lines):
        for x, char in enumerate(line):
            if char == '#':
                trees.add((x, y))

    width = max(len(line) for line in lines) if lines else 0
    height = len(lines)

    return trees, width, height

def find_squares(trees):
    squares = set()
    tree_list = list(trees)

    for i in range(len(tree_list)):
        x1, y1 = tree_list[i]
        for j in range(i + 1, len(tree_list)):
            x2, y2 = tree_list[j]

            dx = x2 - x1
            dy = y2 - y1

            # Case 1: p1-p2 as a side
            # Two orientations (clockwise and counter-clockwise)
            for rot in [(dy, -dx), (-dy, dx)]:
                rx, ry = rot
                x3 = x2 + rx
                y3 = y2 + ry
                x4 = x1 + rx
                y4 = y1 + ry

                if (x3, y3) in trees and (x4, y4) in trees:
                    square = tuple(sorted([(x1, y1), (x2, y2), (x3, y3), (x4, y4)]))
                    squares.add(square)

    return len(squares)


def main():
    # if 'input.txt' not in __import__('os').path.exists('input.txt'):
    #    print("Please ensure input.txt is present.")
    #    sys.exit(1)
    
    trees, width, height = read_input()
    count = find_squares(trees)
    print(f"Number of squares (including rotated): {count}")

if __name__ == "__main__":
    main()


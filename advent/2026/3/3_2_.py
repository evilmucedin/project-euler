#!/usr/bin/env python

import sys
from collections import defaultdict

def read_input(filename):
    with open(filename, 'r') as f:
        return [line.rstrip('\n') for line in f]

def find_tree_positions(grid):
    trees = set()
    for y, row in enumerate(grid):
        for x, char in enumerate(row):
            if char == '#':
                trees.add((x, y))
    return trees

def count_squares(trees):
    tree_set = set(trees)
    squares_found = []
    
    # For each pair of trees as potential side of square
    for i, (x1, y1) in enumerate(trees):
        for j in range(i + 1, len(trees)):
            x2, y2 = trees[j]
            
            dx = x2 - x1
            dy = y2 - y1
            
            # This is one side of a square
            # Two possible squares can be formed (on either side)
            
            # Perpendicular vector: (-dy, dx) or (dy, -dx)
            for perp in [(-dy, dx), (dy, -dx)]:
                # Other two corners
                x3, y3 = x2 + perp[0], y2 + perp[1]
                x4, y4 = x1 + perp[0], y1 + perp[1]
                
                # Check if these positions have trees
                if (x3, y3) in tree_set and (x4, y4) in tree_set:
                    # Found a square! Store sorted tuple to avoid duplicates
                    corners = tuple(sorted([(x1, y1), (x2, y2), (x3, y3), (x4, y4)]))
                    squares_found.append(corners)
    
    return len(set(squares_found))

def main():
    grid = read_input('input.txt')
    trees = find_tree_positions(grid)
    result = count_squares(trees)
    print(result)


if __name__ == "__main__":
    main()


#!/usr/bin/env python

import math

def count_squares(grid):
    rows = len(grid)
    cols = len(grid[0])
    total_squares = 0

    # Function to check if a point is within the grid and contains a tree
    def is_tree(x, y):
        return 0 <= x < rows and 0 <= y < cols and grid[x][y] == '#'

    # Count grid-aligned squares
    for top in range(rows):
        for left in range(cols):
            for size in range(1, min(rows - top, cols - left)):
                bottom = top + size
                right = left + size

                if (is_tree(top, left) and
                    is_tree(top, right) and
                    is_tree(bottom, left) and
                    is_tree(bottom, right)):
                    total_squares += 1

    # Count rotated squares
    for center_x in range(rows):
        for center_y in range(cols):
            for d in range(1, min(center_x, center_y, rows - center_x - 1, cols - center_y - 1) + 1):
                if (is_tree(center_x - d, center_y - d) and
                    is_tree(center_x + d, center_y - d) and
                    is_tree(center_x - d, center_y + d) and
                    is_tree(center_x + d, center_y + d)):
                    total_squares += 1

    return total_squares

def main():
    # Read the input from input.txt
    with open('input0.txt', 'r') as file:
        grid = [line.strip() for line in file.readlines()]

    # Count the number of squares
    result = count_squares(grid)

    # Print the result
    print(result)

if __name__ == "__main__":
    main()


#!/usr/bin/env python

def read_map(filename):
    with open(filename, 'r') as file:
        return [list(line.strip()) for line in file]

def is_square(grid, x, y, size):
    # Check if a square of given size with top-left corner (x, y) exists
    for i in range(size):
        for j in range(size):
            if grid[x + i][y + j] != '#':
                return False
    return True

def is_rotated_square(grid, x, y, size):
    # Check if a rotated square of given size with top-left corner (x, y) exists
    # The rotated square can be checked by its diagonals and sides
    for i in range(size):
        if x + size >= len(grid):
            continue
        if y + size >= len(grid[x + size]):
            continue
        if grid[x + i][y] != '#' or grid[x][y + i] != '#' or grid[x + size][y + i] != '#' or grid[x + i][y + size] != '#':
            return False
        for j in range(i + 1, size):
            if grid[x + i][y + j] != '#' or grid[x + j][y + i] != '#' or grid[x + size - i][y + size - j] != '#' or grid[x + size - j][y + size - i] != '#':
                return False
    return True

def count_squares(grid):
    rows = len(grid)
    print(rows)
    cols = len(grid[0])
    print(cols)
    total_squares = 0

    # Check for all possible sizes of squares
    for size in range(2, min(rows, cols) + 1):
        for x in range(rows - size + 1):
            for y in range(cols - size + 1):
                if is_square(grid, x, y, size):
                    total_squares += 1
                if is_rotated_square(grid, x, y, size):
                    total_squares += 1

    return total_squares

def main():
    grid = read_map('input.txt')
    result = count_squares(grid)
    print(result)

if __name__ == "__main__":
    main()


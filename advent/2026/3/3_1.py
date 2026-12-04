#!/usr/bin/env python

def count_squares(grid):
    rows = len(grid)
    cols = len(grid[0])
    total_squares = 0

    # Iterate over all possible top-left corners of squares
    for top in range(rows):
        for left in range(cols):
            # Check all possible sizes of squares with this top-left corner
            for size in range(1, min(rows - top, cols - left)):
                bottom = top + size
                right = left + size

                # Check if the corners of the square are trees
                if (grid[top][left] == '#' and
                    grid[top][right] == '#' and
                    grid[bottom][left] == '#' and
                    grid[bottom][right] == '#'):
                    total_squares += 1

    return total_squares

def main():
    # Read the input from input.txt
    with open('input.txt', 'r') as file:
        grid = [line.strip() for line in file.readlines()]

    # Count the number of squares
    result = count_squares(grid)

    # Print the result
    print(result)

if __name__ == "__main__":
    main()

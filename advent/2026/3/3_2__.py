#!/usr/bin/env python

import fileinput, operator
g = { ( x, y )
      for y, r in enumerate( fileinput.input() )
      for x, c in enumerate( r.strip( '\n' ) )
      if c == '#' }
for c in ( operator.eq, operator.ge ):
    print( sum( ( ( dx := x2 - x1 ) > 0 and
                  c( dy := y2 - y1, 0 ) and
                  ( x1 - dy, y1 + dx ) in g and
                  ( x2 - dy, y2 + dx ) in g )
                for x1, y1 in g
                for x2, y2 in g ) )


from operator import mul

import re

regex_mul = re.compile(r"mul\(\d{1,3},\d{1,3}\)")

regex_dontdo = re.compile(r"don't\(\).+?do\(\)") # match on don't() ... do() sections. Using .+? means it gets the smallest section, not first to last

data = open("input.txt").read()

accumulator = 0

split_list = re.split(regex_dontdo, data) # take out every occurrence of don't() ... do(), leaving a list of "good" strings to process

# same processes as part 1, which I got the correct result for

for item in split_list:
    mulmatch = re.findall(regex_mul, item) # get all examples of mul(12,34)

for match in mulmatch:
    accumulator += eval(match) # because mul(x,y) is a python operator we can evaluate it directly

print(accumulator)

import sys

def solve_part1(grid: list[str]) -> int:
    rows = len(grid)
    cols = len(grid[0]) if rows > 0 else 0
    count = 0

    for r in range(rows):
        for c in range(cols):
            if grid[r][c] != '#':
                continue
            # Check all possible side lengths k >= 1 starting at top-left (r, c)
            max_k = min(rows - 1 - r, cols - 1 - c)
            for k in range(1, max_k + 1):
                if (
                    grid[r][c + k] == '#'
                    and grid[r + k][c] == '#'
                    and grid[r + k][c + k] == '#'
                ):
                    count += 1
    return count

if __name__ == "__main__":
    # Reads puzzle input from standard input or 'input.txt'
    with open("input.txt") as f:
        lines = [line.strip() for line in f if line.strip()]

    print("Part 1:", solve_part1(lines))


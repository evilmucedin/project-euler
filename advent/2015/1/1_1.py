#!/usr/bin/env python

def find_final_floor(instructions):
    floor = 0
    for char in instructions:
        if char == '(':
            floor += 1
        elif char == ')':
            floor -= 1
    return floor

def main():
    # Read input from input.txt
    with open('input.txt', 'r') as file:
        instructions = file.read().strip()

    # Find the final floor
    final_floor = find_final_floor(instructions)

    # Print the result
    print(f"The instructions take Santa to floor {final_floor}.")

if __name__ == "__main__":
    main()


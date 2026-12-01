#!/usr/bin/env python

def find_basement_position(instructions):
    floor = 0
    for index, char in enumerate(instructions):
        if char == '(':
            floor += 1
        elif char == ')':
            floor -= 1

        # Check if Santa has entered the basement
        if floor == -1:
            return index + 1  # Return 1-based position

    return None  # In case Santa never enters the basement

def main():
    # Read input from input.txt
    with open('input.txt', 'r') as file:
        instructions = file.read().strip()

    # Find the position of the first character that causes Santa to enter the basement
    basement_position = find_basement_position(instructions)

    # Print the result
    if basement_position is not None:
        print(f"The first character that causes Santa to enter the basement is at position {basement_position}.")
    else:
        print("Santa never enters the basement.")

if __name__ == "__main__":
    main()


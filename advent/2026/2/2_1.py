#!/usr/bin/env python


# Advent of Code Day 2: Fulminating Farmland

def solve():
    # Map each color to its position in the 6-color cycle: roygbv
    color_to_index = {
        'r': 0,
        'o': 1,
        'y': 2,
        'g': 3,
        'b': 4,
        'v': 5
    }

    # Read input from file
    with open('input.txt', 'r') as f:
        program = f.read().strip()

    current_pos = 0
    total_distance = 0

    for instruction in program:
        target_index = color_to_index[instruction]
        current_cycle = current_pos % 6
        
        # Calculate distance to next waypoint of this color
        diff = target_index - current_cycle
        if diff <= 0:
            diff += 6  # Wrap around to next cycle
        
        total_distance += diff
        current_pos += diff

    print(total_distance)

if __name__ == "__main__":
    solve()


def calculate_distance(instructions):
    # Define the order of waypoints
    waypoints = ['r', 'o', 'y', 'g', 'b', 'v']
    # waypoints = ['r', 'o', 'b', 'b', 'v', 'b']
    
    # Initialize the starting position and total distance
    current_position = 0  # Starting at the first waypoint 'r'
    total_distance = 0
    
    # Iterate through each instruction
    for instruction in instructions:
        # Find the position of the next waypoint of the given color
        target_position = waypoints.index(instruction)
        
        # Calculate the distance to the next waypoint of the given color
        # The robot will travel to the next occurrence of the target color
        if target_position >= current_position:
            distance = target_position - current_position
        else:
            distance = (len(waypoints) - current_position) + target_position
        
        # Update the total distance
        total_distance += distance
        
        # Update the current position to the target position
        current_position = target_position
    
    return total_distance

def main():
    # Read the instructions from input.txt
    with open('input.txt', 'r') as file:
        instructions = file.read().strip()
    
    # Calculate the total distance traveled
    total_distance = calculate_distance(instructions)
    
    # Print the result
    print(f"The robot travels a total distance of {total_distance}.")

if __name__ == "__main__":
    main()


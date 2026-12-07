#!/usr/bin/env python

def parse_coordinate(coordinate_str):
    """Parses a coordinate string like '123,456' or '+123,-456'."""
    x, y = coordinate_str.split(',')
    return int(x), int(y)

def calculate_midpoint(coord1, coord2):
    """Calculates the midpoint between two coordinates."""
    x1, y1 = coord1
    x2, y2 = coord2
    return (x1 + x2) // 2, (y1 + y2) // 2

def process_instructions(input_file):
    """Processes the instructions to find the coordinates of the SHOVEL."""
    locations = {}
    pending_instructions = []

    with open(input_file, 'r') as file:
        for line in file:
            line = line.strip()
            if not line:
                continue

            if ' is at ' in line:
                parts = line.split(' is at ')
                location_name = parts[0]
                coordinates = parse_coordinate(parts[1])
                locations[location_name] = coordinates
            elif ' is ' in line and ' from ' in line:
                parts = line.split(' is ')
                location_name = parts[0]
                details = parts[1].split(' from ')
                offset = parse_coordinate(details[0])
                base_location = details[1]
                if base_location in locations:
                    base_coords = locations[base_location]
                    new_coords = (base_coords[0] + offset[0], base_coords[1] + offset[1])
                    locations[location_name] = new_coords
                else:
                    pending_instructions.append(line)
            elif ' is between ' in line:
                parts = line.split(' is between ')
                location_name = parts[0]
                bases = parts[1].split(' and ')
                if bases[0] in locations and bases[1] in locations:
                    coord1 = locations[bases[0]]
                    coord2 = locations[bases[1]]
                    midpoint = calculate_midpoint(coord1, coord2)
                    locations[location_name] = midpoint
                else:
                    pending_instructions.append(line)


    # Process pending instructions until no more can be resolved
    while pending_instructions:
        new_pending = []
        for line in pending_instructions:
            if ' is ' in line and ' from ' in line:
                parts = line.split(' is ')
                location_name = parts[0]
                details = parts[1].split(' from ')
                offset = parse_coordinate(details[0])
                base_location = details[1]
                if base_location in locations:
                    base_coords = locations[base_location]
                    new_coords = (base_coords[0] + offset[0], base_coords[1] + offset[1])
                    locations[location_name] = new_coords
                else:
                    new_pending.append(line)
            elif ' is between ' in line:
                parts = line.split(' is between ')
                location_name = parts[0]
                bases = parts[1].split(' and ')
                if bases[0] in locations and bases[1] in locations:
                    coord1 = locations[bases[0]]
                    coord2 = locations[bases[1]]
                    midpoint = calculate_midpoint(coord1, coord2)
                    locations[location_name] = midpoint
                else:
                    new_pending.append(line)
        if len(new_pending) == len(pending_instructions):
            break
        pending_instructions = new_pending

    return locations.get('SHOVEL', None)

if __name__ == "__main__":
    shovel_coords = process_instructions('input.txt')
    if shovel_coords:
        print(f"The coordinates of the SHOVEL are: {shovel_coords}")
    else:
        print("Could not determine the coordinates of the SHOVEL.")


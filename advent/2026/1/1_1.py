#!/usr/bin/env python

from collections import Counter

# Read input from input.txt
with open('input.txt', 'r') as file:
    lines = file.readlines()

# Convert the list of strings to a list of integers
ids = [int(line.strip()) for line in lines]

# Count the frequency of each ID using Counter
id_counts = Counter(ids)

# Get the three most common IDs
most_common_ids = id_counts.most_common(3)

# Extract the IDs from the most common tuples
most_common_ids = [id_ for id_, count in most_common_ids]

# Calculate the product of the three most common IDs
result = most_common_ids[0] * most_common_ids[1] * most_common_ids[2]

# Print the result
print(result)


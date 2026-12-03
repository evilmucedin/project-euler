#!/usr/bin/env python

def solve():
    # Color mapping
    colors = ['r', 'o', 'y', 'g', 'b', 'v']
    color_map = {c: i for i, c in enumerate(colors)}
    
    with open('input.txt') as f:
        program = f.read().strip()
        
    counts = {}
    for c in program:
        counts[c] = counts.get(c, 0) + 1
        
    current_pos = 0
    total_dist = 0
    length = len(program)
    
    for _ in range(length):
        best_color = None
        max_dist = -1
        
        # Current phase determines the relative distances
        curr_phase = current_pos % 6
        
        for c in colors:
            if counts.get(c, 0) > 0:
                target_idx = color_map[c]
                dist = (target_idx - curr_phase + 6) % 6
                if dist == 0:
                    dist = 6
                
                # Greedy: pick max distance. 
                # Since distances are unique per phase, strict max is fine.
                if dist > max_dist:
                    max_dist = dist
                    best_color = c
        
        # Apply move
        total_dist += max_dist
        current_pos += max_dist
        counts[best_color] -= 1
        
    print(total_dist)

if __name__ == '__main__':
    solve()

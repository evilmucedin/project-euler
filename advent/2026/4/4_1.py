#!/usr/bin/env python

def solve():
    with open('input.txt', 'r') as f:
        lines = f.read().splitlines()
    
    total_instructions = 0
    
    for line in lines:
        if not line: continue # Handle potential empty lines
        target_len = len(line)
        
        # Optimization: 
        # We need to find smallest k in [1, target_len]
        # such that for all i, j where (i % k == j % k), 
        # line[i] is compatible with line[j].
        
        found_k = -1
        for k in range(1, target_len + 1):
            valid = True
            constraints = [None] * k
            
            # Check consistency
            # We can iterate i from 0 to target_len - 1
            # But we only care about conflicts.
            # A conflict happens if S[i] != '?' and S[j] != '?' and i%k == j%k and S[i] != S[j].
            
            for i in range(target_len):
                c = line[i]
                if c == '?': continue
                
                rem = i % k
                prev_c = constraints[rem]
                if prev_c is None:
                    constraints[rem] = c
                elif prev_c != c:
                    valid = False
                    break
            
            if valid:
                found_k = k
                break
        
        total_instructions += found_k
        
    print(total_instructions)

solve()

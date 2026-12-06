#!/usr/bin/env python

def min_instructions(barcode):
    n = len(barcode)
    dp = [float('inf')] * (n + 1)
    dp[0] = 0

    for i in range(1, n + 1):
        print(i)
        for j in range(1, i + 1):
            if dp[i - j] == float('inf'):
                continue
            # Check if the substring barcode[i-j:i] can be repeated to form the prefix
            repeat_length = 1
            while j * repeat_length <= i and barcode[i - j * repeat_length:i - (j * repeat_length - j)] == barcode[i - j:i]:
                repeat_length += 1
            dp[i] = min(dp[i], dp[i - j] + 1)

    return dp[n]

def main():
    with open('input.txt', 'r') as file:
        lines = file.readlines()

    # Remove newlines and concatenate all lines into a single barcode string
    barcode = ''.join(line.strip() for line in lines)

    result = min_instructions(barcode)
    print(result)

if __name__ == "__main__":
    main()


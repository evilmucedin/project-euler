#!/usr/bin/env python3
"""Find a car with unknown integer start (x, y) and unknown integer speed (a, b).

At each positive integer time t one point may be checked. The search lists every
(x, y, a, b) in order of growing |x| + |y| + |a| + |b| and, at time t, checks where
the t-th tuple would put the car. The true tuple has a finite index, so the car is
found in finite time.
"""

from itertools import count, product


def hypotheses():
    for n in count(0):
        for h in product(range(-n, n + 1), repeat=4):
            if sum(map(abs, h)) == n:
                yield h


def find_car(is_car_at):
    """is_car_at(t, point) is the one check allowed at time t."""
    for t, (x, y, a, b) in enumerate(hypotheses(), start=1):
        point = (x + a * t, y + b * t)
        if is_car_at(t, point):
            return t, point, (x, y, a, b)


def make_car(x, y, a, b):
    return lambda t, point: point == (x + a * t, y + b * t)


if __name__ == "__main__":
    for secret in [(0, 0, 0, 0), (3, -2, 1, 4), (-7, 5, -3, 2), (10, 10, -10, 10)]:
        t, point, guess = find_car(make_car(*secret))
        print(f"car {secret}: found at t={t}, position {point}, hypothesis {guess}")

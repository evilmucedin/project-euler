#!/usr/bin/env python3
import unittest
from itertools import islice, product

from carSearch import find_car, hypotheses, make_car


def position(car, t):
    x, y, a, b = car
    return (x + a * t, y + b * t)


def shell_size(n):
    """Number of integer 4-tuples with |x| + |y| + |a| + |b| == n."""
    return 1 if n == 0 else 8 * n * (n * n + 2) // 3


class HypothesesTest(unittest.TestCase):
    def test_starts_with_the_origin_then_the_eight_unit_tuples(self):
        first = list(islice(hypotheses(), 9))
        self.assertEqual(first[0], (0, 0, 0, 0))
        self.assertEqual(
            sorted(first[1:]),
            sorted(
                tuple(sign if i == axis else 0 for i in range(4))
                for axis in range(4)
                for sign in (-1, 1)
            ),
        )

    def test_lists_tuples_in_order_of_growing_sum_of_absolute_values(self):
        total = sum(shell_size(n) for n in range(5))
        sums = [sum(map(abs, h)) for h in islice(hypotheses(), total)]
        expected = [n for n in range(5) for _ in range(shell_size(n))]
        self.assertEqual(sums, expected)

    def test_lists_no_tuple_twice(self):
        total = sum(shell_size(n) for n in range(6))
        listed = list(islice(hypotheses(), total))
        self.assertEqual(len(set(listed)), total)

    def test_lists_every_tuple_of_a_small_box(self):
        # A tuple with entries in [-2, 2] has a sum of absolute values of at most 8.
        total = sum(shell_size(n) for n in range(9))
        listed = set(islice(hypotheses(), total))
        box = set(product(range(-2, 3), repeat=4))
        self.assertEqual(box - listed, set())


class FindCarTest(unittest.TestCase):
    CARS = [
        (0, 0, 0, 0),
        (1, 0, 0, 0),
        (0, 0, 0, -1),
        (2, -1, 1, 1),
        (3, -2, 1, 4),
        (-4, 4, -3, 0),
        (-7, 5, -3, 2),
    ]

    def test_reports_the_position_of_the_car_at_the_time_it_reports(self):
        for car in self.CARS:
            with self.subTest(car=car):
                t, point, _ = find_car(make_car(*car))
                self.assertEqual(point, position(car, t))

    def test_reported_hypothesis_gives_the_reported_point(self):
        for car in self.CARS:
            with self.subTest(car=car):
                t, point, hypothesis = find_car(make_car(*car))
                self.assertEqual(position(hypothesis, t), point)

    def test_finds_the_car_no_later_than_the_index_of_its_true_tuple(self):
        for car in self.CARS:
            with self.subTest(car=car):
                index = next(i for i, h in enumerate(hypotheses(), start=1) if h == car)
                t, _, _ = find_car(make_car(*car))
                self.assertLessEqual(t, index)

    def test_known_search_times(self):
        self.assertEqual(find_car(make_car(0, 0, 0, 0))[0], 1)
        self.assertEqual(find_car(make_car(3, -2, 1, 4))[0], 7840)
        self.assertEqual(find_car(make_car(-7, 5, -3, 2))[0], 51554)

    def test_makes_exactly_one_check_at_each_time_from_one(self):
        car = (2, -1, 1, 1)
        times = []

        def is_car_at(t, point):
            times.append(t)
            return point == position(car, t)

        found_at, _, _ = find_car(is_car_at)
        self.assertEqual(times, list(range(1, found_at + 1)))

    def test_stops_at_the_first_hit_even_when_the_hypothesis_is_wrong(self):
        # Every check at time 3 hits, whatever the point: the search must stop there.
        t, point, hypothesis = find_car(lambda t, point: t == 3)
        self.assertEqual(t, 3)
        self.assertEqual(hypothesis, next(islice(hypotheses(), 2, None)))
        self.assertEqual(point, position(hypothesis, 3))


class MakeCarTest(unittest.TestCase):
    def test_answers_yes_only_at_the_position_of_the_car(self):
        car = make_car(3, -2, 1, 4)
        self.assertTrue(car(0, (3, -2)))
        self.assertTrue(car(5, (8, 18)))
        self.assertFalse(car(5, (8, 17)))
        self.assertFalse(car(4, (8, 18)))


if __name__ == "__main__":
    unittest.main()

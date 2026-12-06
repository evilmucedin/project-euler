#!/usr/bin/env python3
# 2026 Day 5: Rhythmic Factory

from collections import namedtuple
from itertools import product

Button = namedtuple('Button', ['op', 'value'])

def process_input(filename):
    """Acquire input data"""
    with open(filename) as file:
        input = file.read().splitlines()

    buttons = []

    button_list = input[0].split()
    for btn in button_list:
        btn = btn[1:-1]
        ch1 = btn[0]
        if len(btn) == 1:
            button = Button(op='append', value=int(btn))
        elif ch1 == '*':
            button = Button(op='*', value=int(btn[1:]))
        elif ch1 == '/':
            button = Button(op='/', value=int(btn[1:]))
        elif btn == 'oct':# octal
            button = Button(op='oct', value=None)
        elif btn == 'bksp': # decimal
            button = Button(op='bksp', value=None)
        else:
            button = Button(op='->', value=(ch1, btn[3:]))

        buttons.append(button)

    return buttons

def press_combinations():
    numbers = set()
    for length in range(1, 3+1):
        for button_sequence in product(buttons, repeat=length):
            number = press_buttons(button_sequence)
            numbers.add(number)
    number_sum = sum(numbers)
    return number_sum

def press_buttons(button_sequence):
    number = 0
    for button in button_sequence:
        match button.op:
            case 'append':
                number = number * 10 + button.value
            case '*':
                number *= button.value
            case '/':
                number //= button.value
            case 'oct':
                number = int(f'{number:o}')
            case '->':
                number = int(str(number).replace(button.value[0], button.value[1]))
            case 'bksp':
                number //= 10
    return number


#-----------------------------------------------------------------------------------------

filename = 'input.txt'
#filename = 'sample.txt'

buttons = process_input(filename)

numbers = press_combinations()

print()
print('Sum of numbers', numbers)

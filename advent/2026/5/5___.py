#!/usr/bin/env python3
# 2026 Day 5: Rhythmic Factory

from collections import namedtuple
import sys

sys.setrecursionlimit(4000)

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


def press_a_button(number):
    if number in numbers:
        return  # already reached this number
    numbers.add(number)

    for button in buttons:
        match button.op:
            case 'append':
                new_number = number * 10 + button.value
            case '*':
                new_number = number * button.value
            case '/':
                new_number = number // button.value
            case 'oct':
                new_number = int(f'{number:o}')
            case '->':
                new_number = int(str(number).replace(button.value[0], button.value[1]))
            case 'bksp':
                new_number = number // 10
        if len(str(new_number)) > 4:
            continue
        if new_number in numbers:
            continue
        press_a_button(new_number)
    return number


#-----------------------------------------------------------------------------------------

filename = 'input.txt'
#filename = 'sample.txt'

buttons = process_input(filename)

numbers = set()
press_a_button(0)
print(len(numbers))

print()
print('Sum of numbers', sum(numbers))

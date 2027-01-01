#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
"""Sets two pictures saved by tests/rendertest beside each other, with where
they differ: compare-render.py reference.raw other.raw [out.png]. Needs Pillow."""
import sys
from PIL import Image, ImageChops

SIZE = (640, 360)
a, b = (Image.frombytes('RGB', SIZE, open(p, 'rb').read()) for p in sys.argv[1:3])
difference = ImageChops.difference(a, b).convert('L')
values = difference.histogram()
total = SIZE[0] * SIZE[1]
for limit in (2, 16, 64):
    count = sum(values[limit + 1:])
    print(f'{count} pixels ({100 * count / total:.2f}%) differ by more than {limit}')
if len(sys.argv) > 3:
    out = Image.new('RGB', (SIZE[0], SIZE[1] * 3))
    for i, picture in enumerate((a, b, difference.point(lambda v: min(255, v * 4)).convert('RGB'))):
        out.paste(picture, (0, SIZE[1] * i))
    out.save(sys.argv[3])

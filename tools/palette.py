#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# copyright-holders: Wilbert Pol, Stefan Jokisch, Parrot Cart contributors
#
# tools/palette.py > src/a26pal.inc -- the 2600's 128 colours, NTSC then
# PAL, from the hues' angles on a TV, as MAME's tia.cpp makes them.
NTSC = [(0, 0), (.192, -.127), (.241, -.048), (.240, .040), (.191, .121), (.103, .175), (-.008, .196), (-.116, .174),
        (-.199, .118), (-.243, .037), (-.237, -.052), (-.180, -.129), (-.087, -.181), (.021, -.196), (.130, -.169), (.210, -.107)]
PAL = [(0, 0), (0, 0), (-.222, .032), (-.199, -.027), (-.173, .117), (-.156, -.197), (-.094, .200), (-.071, -.229),
       (.070, .222), (.069, -.204), (.177, .134), (.163, -.130), (.219, .053), (.259, -.042), (0, 0), (0, 0)]

def rgb(c, pal):
    y, (a, b) = (c & 7) / 7, (PAL if pal else NTSC)[c >> 3]
    if pal:
        v = (y + 1.403 * b, y - .344 * a - .714 * b, y + 1.770 * a)
    else:
        v = (y + .956 * a + .621 * b, y - .272 * a - .647 * b, y - 1.106 * a + 1.703 * b)
    out = 0
    for x in v:
        out = out << 8 | int(255 * min(1, max(0, x) ** (1.2 if pal else .9)) + .5)
    return out

print("""// The 2600's colours as red, green, blue, NTSC then PAL, a hue (8 brightnesses) a line,
// made by the formula in MAME's tia.cpp (MAME, BSD-3-Clause, Wilbert Pol and
// Stefan Jokisch: LICENSE-MAME). tools/palette.py makes this file.""")
for p in (0, 1):
    for c in range(0, 128, 8):
        print(" ".join("{0x%02x, 0x%02x, 0x%02x}," % tuple(rgb(c + k, p).to_bytes(3, "big")) for k in range(8)))

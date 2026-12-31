#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Parrot Cart contributors
"""seen.py RUN_DIR CHECK... -- what a run (test/host) showed and played:

    NAME=TEXT       the bottom line of the picture NAME.png says TEXT
    NAME=           it has no message
    tone:MS-MS      the plugin played a tone all that time
    quiet:MS-MS     it played none
    NAME:X:A-B      the colour at X down the picture NAME.png changes A to B rows from row 8
"""
import os
import re
import sys

kit = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, kit + "/tools")
import png256  # noqa: E402

font = {}
with open(kit + "/sdk/firmware/revc/midihello/font8.h") as f:
    for n, row in enumerate(re.findall(r"^    \{(0x.*?)\}", f.read(), re.M)):
        font.setdefault(tuple(int(v, 16) for v in row.split(",")), chr(32 + n))


def line(path):
    """the bottom line's text ('?' for what isn't a letter), '' when it's no message"""
    rows = png256.read(path)[2][184:192]
    white = max(sum(p) for row in rows for p in row)
    out = ""
    for x in range(0, 256, 8):
        out += font.get(tuple(sum(0x80 >> i for i in range(8) if sum(row[x + i]) == white and white > 600) for row in rows), "?")
    return "" if "?" in out else out.strip()


out, bad = sys.argv[1], 0
psg = []                                        # (ms, a tone is on)
with open(out + "/log.txt") as f:
    for s in f:
        m = re.match(r" *(\d+) psg (.*)", s)
        if m:
            psg.append((int(m[1]), any(int(v, 16) & 0x90 == 0x90 and int(v, 16) < 0xE0 and int(v, 16) & 15 < 15 for v in m[2].split())))
for check in sys.argv[2:]:
    m = re.fullmatch(r"(tone|quiet):(\d+)-(\d+)", check)
    if m:
        seen = [on for ms, on in psg if int(m[2]) <= ms <= int(m[3])]
        ok, got = seen and all(on == (m[1] == "tone") for on in seen), f"{sum(seen)} of {len(seen)} frames with a tone"
    elif re.fullmatch(r"\w+:\d+:\d+-\d+", check):
        name, x, span = check.split(":")
        col = [row[int(x)] for row in png256.read(f"{out}/{name}.png")[2][8:]]
        got = next((n for n, c in enumerate(col) if c != col[0]), len(col))
        ok = int(span.split("-")[0]) <= got <= int(span.split("-")[1])
    else:
        name, want = check.split("=", 1)
        got = line(f"{out}/{name}.png")
        ok = got == want.replace("O", "0")      # (the font's O is its 0)
    if not ok:
        bad = 1
        print(f"  FAIL: {check}: {got}")
if not bad:
    print(f"  {len(sys.argv) - 2} messages and sounds as they should be")
sys.exit(bad)

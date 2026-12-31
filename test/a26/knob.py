#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Parrot Cart contributors
"""knob.py [joy|joy2] MS STEPS EACH [bounce] [from=N] -- PC_SCRIPT's words (test/host)
for an Atari driving controller whose knob starts to turn at MS: STEPS of
them, right positive, one every EACH milliseconds. It starts with both
switches open, or from=N: N steps on from there, where the last run left it. bounce: every contact
opens again 20 ms after it moves, for 20 ms."""
import sys

args = sys.argv[1:]
joy = args.pop(0) if args[0].startswith("joy") else "joy"
at, steps, each = int(args[0]), int(args[1]), float(args[2])
knob = ["", "down", "up+down", "up"]
words, n = [], next((int(a[5:]) for a in args if a.startswith("from=")), 0)
for k in range(abs(steps)):
    was, n = n, n + (1 if steps > 0 else -1)
    t = at + round(k * each)
    words.append(f"{t}:{joy}={knob[n % 4]}")
    if "bounce" in args:
        words += [f"{t + 20}:{joy}={knob[was % 4]}", f"{t + 40}:{joy}={knob[n % 4]}"]
print(" ".join(words))

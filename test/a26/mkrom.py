#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Parrot Cart contributors
"""mkrom.py OUT.a26 [pal|keys|paddles] -- a small 2600 program of our own, 4 KB, for the
tests: a playfield frame, a sprite the stick moves, a second sprite drawn
in turns with it every other frame (so it flickers), a tone while fire is
held, and 262 lines a frame (312 with pal). With keys it reads the left
keypad controller instead: the tone is for its key 7.
With paddles it asks for the left two on every line: the background's colour
changes where the first one's answer does, the playfield's where the second's does."""
import sys

code, labels, fixes = bytearray(), {}, []


def b(*v): code.extend(v)
def label(n): labels[n] = 0xF000 + len(code)
def branch(op, n): fixes.append((len(code) + 1, n, True)); b(op, 0)
def absolute(op, n): fixes.append((len(code) + 1, n, False)); b(op, 0, 0)


pal = len(sys.argv) > 2 and sys.argv[2] == "pal"
keys = len(sys.argv) > 2 and sys.argv[2] == "keys"
VSYNC, VBLANK, WSYNC, COLUP0, COLUP1, COLUPF, COLUBK, CTRLPF = 0, 1, 2, 6, 7, 8, 9, 10
PF0, PF1, PF2, RESP0, RESP1, AUDC0, AUDF0, AUDV0, GRP0, GRP1, HMP0, HMOVE = 13, 14, 15, 16, 17, 0x15, 0x17, 0x19, 0x1B, 0x1C, 0x20, 0x2A
X, FRAME, LINE = 0x80, 0x81, 0x82
b(0x78, 0xD8, 0xA2, 0xFF, 0x9A, 0xA9, 0)            # SEI CLD LDX #$FF TXS LDA #0
paddles = len(sys.argv) > 2 and sys.argv[2] == "paddles"
label("clear")
b(0x95, 0, 0xCA); branch(0xD0, "clear")             # STA 0,X DEX BNE
b(0xA9, 60, 0x85, X)
b(0xA9, 0x1E, 0x85, COLUP0, 0xA9, 0x44, 0x85, COLUP1, 0xA9, 0x0E, 0x85, COLUPF, 0xA9, 1, 0x85, CTRLPF)
if keys: b(0xA9, 0xF0, 0x8D, 0x81, 2, 0xA9, 0xB0, 0x8D, 0x80, 2)   # SWACNT: outputs, SWCHA: the row of 7, 8 and 9
label("frame")
b(0xA9, 0x82 if paddles else 2, 0x85, VBLANK, 0x85, WSYNC, 0x85, VSYNC, 0x85, WSYNC, 0x85, WSYNC, 0x85, WSYNC, 0xA9, 0, 0x85, VSYNC)
b(0xA9, 43, 0x8D, 0x96, 2)                          # TIM64T: the blank's 37 lines
b(0xE6, FRAME)
if not keys:
    b(0x2C, 0x80, 2)                                # BIT SWCHA: N right, V left
    branch(0x30, "notright"); b(0xE6, X); label("notright")
    branch(0x70, "notleft"); b(0xC6, X); label("notleft")
b(0xA9, 0, 0x24, 8 if keys else 0x0C); branch(0x30, "quiet"); b(0xA9, 8); label("quiet")
b(0x85, AUDV0, 0xA9, 4, 0x85, AUDC0, 0xA9, 17, 0x85, AUDF0)
b(0xA5, X, 0x38, 0x85, WSYNC); label("div"); b(0xE9, 15); branch(0xB0, "div")
b(0x49, 7, 0x0A, 0x0A, 0x0A, 0x0A, 0x85, HMP0, 0x85, RESP0)
b(0x85, WSYNC, 0x85, HMOVE)
b(0x85, WSYNC); b(*([0xEA] * 22)); b(0x85, RESP1)
label("wait"); b(0xAD, 0x84, 2); branch(0xD0, "wait")
b(0x85, WSYNC, 0x85, VBLANK, 0xA0, 0)               # A is 0
if paddles: b(0xA9, 0xFF, 0x85, PF1)
label("line")
b(0x85, WSYNC)
if paddles:
    b(0xA5, 9, 0x29, 0x80, 0x4A, 0x09, 0x06, 0x85, COLUPF)      # INPT1: LDA AND LSR ORA STA
    b(0xA5, 8, 0x29, 0x80, 0x09, 0x04, 0x85, COLUBK)            # INPT0
    absolute(0x4C, "next")
b(0x98, 0x4A, 0x4A, 0x4A, 0x09, 0x80, 0x85, COLUBK)  # TYA LSR LSR LSR ORA #$80 STA COLUBK
b(0xA2, 0xFF, 0xC0, 8); branch(0x90, "pf"); b(0xC0, 184); branch(0xB0, "pf"); b(0xA2, 0); label("pf")
b(0x86, PF1, 0x86, PF2, 0xA9, 0x30, 0x85, PF0)
b(0xA2, 0, 0x98, 0x29, 0xF0, 0xC9, 0x60); branch(0xD0, "none"); b(0xA2, 0x7E); label("none")
b(0xA5, FRAME, 0x4A); branch(0xB0, "odd")
b(0x86, GRP0, 0xA9, 0, 0x85, GRP1); absolute(0x4C, "next")
label("odd")
b(0x86, GRP1, 0xA9, 0, 0x85, GRP0)
label("next")
b(0xC8, 0xC0, 192); branch(0xD0, "line")
b(0xA9, 2, 0x85, WSYNC, 0x85, VBLANK)
b(0xA2, 79 if pal else 29); label("over"); b(0x85, WSYNC, 0xCA); branch(0xD0, "over")
absolute(0x4C, "frame")
for at, n, rel in fixes:
    if rel:
        d = labels[n] - (0xF000 + at + 1)
        assert -128 <= d < 128, n
        code[at] = d & 255
    else:
        code[at], code[at + 1] = labels[n] & 255, labels[n] >> 8
rom = bytes(code) + bytes(4096 - 6 - len(code)) + bytes([0, 0xF0] * 3)
open(sys.argv[1], "wb").write(rom)

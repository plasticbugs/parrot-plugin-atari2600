#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Parrot Cart contributors
"""mkzip.py GAME.a26 DIR -- zips for zip.c, with a small game of our own in them"""
import io, os, random, sys, zipfile, zlib

game = open(sys.argv[1], "rb").read()
os.makedirs(sys.argv[2], exist_ok=True)
random.seed(4)
big = bytes(random.choice(b"parrot cart") if i % 3 else random.randrange(256) for i in range(65536))
text = b"A game of our own.\r\n" * 90


def put(name, files, want, comment=b"", how=zipfile.ZIP_DEFLATED):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", how) as z:
        z.comment = comment
        for n, d in files:
            z.writestr(zipfile.ZipInfo(n, (2026, 12, 26, 0, 0, 0)), d, how)
    b = bytearray(b.getvalue())
    if name == "locked":                    # the flag for a password, in both places
        b[6] |= 1
        b[b.rindex(b"PK\1\2") + 8] |= 1
    open(f"{sys.argv[2]}/{name}.zip", "wb").write(b)
    if want:
        open(f"{sys.argv[2]}/{name}.want", "wb").write(want)


put("plain", [("Test (NTSC).a26", game)], game)
put("stored", [("test.bin", game)], game, how=zipfile.ZIP_STORED)
put("second", [("readme.txt", text), ("test.bin", game), ("other.bin", big)], game)
put("comment", [("test.a26", game)], game, comment=b"PK\5\6? No, a comment. " * 60)
put("folder", [("games/", b""), ("games/test.bin", big)], big)
put("upper", [("TEST.BIN", game)], game)
put("big", [("big.a26", big)], big)
put("none", [("readme.txt", text), ("test.nes", game)], None)
put("locked", [("test.a26", game)], None)
open(f"{sys.argv[2]}/notzip.zip", "wb").write(text)
# (zipfile never makes deflate's fixed codes: zlib does, asked to)
c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_FIXED)
fixed, plain = c.compress(game) + c.flush(), open(f"{sys.argv[2]}/plain.zip", "rb").read()
at, end = plain.index(b"PK\3\4") + 30 + len("Test (NTSC).a26"), plain.index(b"PK\1\2")
out = bytearray(plain[:at] + fixed + plain[end:])
for q in (18, len(out) - len(plain) + end + 20):
    out[q:q + 4] = len(fixed).to_bytes(4, "little")
q = out.rindex(b"PK\5\6") + 16
out[q:q + 4] = (at + len(fixed)).to_bytes(4, "little")
open(f"{sys.argv[2]}/fixed.zip", "wb").write(out)
open(f"{sys.argv[2]}/fixed.want", "wb").write(game)

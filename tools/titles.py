#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Parrot Cart contributors
#
# tools/titles.py a2600.xml TITLES.DAT -- the game browser's titles, years
# and makers, by the games' CRC-32s, from MAME's software list for the 2600
# (hash/a2600.xml in MAME, public domain: CC0-1.0). TITLES.DAT goes in the
# card's /Atari 2600 folder. Without it the browser shows the files' names.
#
# The file, little-endian: "A26TITL1", u32 records, u32 bytes in all; a record
# for each CRC in rising order, u32 CRC and u32 where its text is; the texts:
# title, tag ("PAL", "older"), maker and year, each ended by a 0.
import re
import struct
import sys
import xml.etree.ElementTree as ET


def crc_twice(crc, size):
    """the CRC-32 of the data twice over, from its own"""
    # zeros after the first copy, by the CRC's own steps, then the second one's CRC
    c = crc
    for _ in range(size * 8):
        c = c >> 1 ^ (0xEDB88320 if c & 1 else 0)
    return c ^ crc


def plain(s):
    s = s.replace("\u2019", "'").replace("\u00e9", "e").replace("\u00ec", "i")
    return re.sub(r"\s+", " ", s.encode("ascii", "replace").decode()).strip()


def main():
    if len(sys.argv) != 3:
        sys.exit("tools/titles.py a2600.xml TITLES.DAT")
    names = {}
    for s in ET.parse(sys.argv[1]).getroot().iter("software"):
        full, year, maker = (plain(s.findtext(k) or "") for k in ("description", "year", "publisher"))
        title = re.sub(r"\s*[(\[].*?[)\]]", "", full).strip() or full
        tag = ", ".join(re.findall(r"[(\[](.*?)[)\]]", full))
        entry = (title[:79], tag[:31], re.sub(r"\s*\(.*?\)", "", maker.replace("<unknown>", ""))[:31], year[:4] if year[:4].isdigit() else "")
        for r in s.iter("rom"):
            if not r.get("crc") or not r.get("size"):
                continue
            crc, size = int(r.get("crc"), 16), int(r.get("size"), 0)
            names.setdefault(crc, entry)
            while size in (2048, 4096):         # a small game is often kept twice over, or four times
                crc, size = crc_twice(crc, size), size * 2
                names.setdefault(crc, entry)
    text, at, where = bytearray(), 16 + 8 * len(names), {}
    recs = bytearray()
    for crc in sorted(names):
        e = names[crc]
        if e not in where:
            where[e] = at + len(text)
            text += b"".join(x.encode() + b"\0" for x in e)
        recs += struct.pack("<II", crc, where[e])
    with open(sys.argv[2], "wb") as f:
        f.write(b"A26TITL1" + struct.pack("<II", len(names), at + len(text)) + recs + text)
    print(len(names), "games,", at + len(text), "bytes")


main()

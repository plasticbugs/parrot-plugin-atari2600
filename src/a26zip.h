// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26zip.h -- a game in a .zip: the first .a26 or .bin in it. The zip's
// directory, at its end, has the game's size and CRC-32, so the list only
// reads that. (The SDK's swzip.c wants the whole zip in memory, and 1.5 KB
// of its own that this plugin hasn't got.)
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "a26store.h"

typedef struct {
    uint32_t at, packed, size, crc;     // where its bytes are in the zip, how many, and unpacked
    bool deflated;
} zip_t;
// The open file's game: 1, 0 there's none in it (or it isn't a zip), -1 the card didn't read
int zip_find(fs_t *fs, uint8_t *sector, uint32_t size, zip_t *z);
// Its bytes, from, unpacked to `to`: false if they don't come to z->size
// bytes. room: ZIP_ROOM bytes for the while, 2-byte aligned
#define ZIP_ROOM 1536
bool zip_unpack(const zip_t *z, const uint8_t *from, uint8_t *to, void *room);

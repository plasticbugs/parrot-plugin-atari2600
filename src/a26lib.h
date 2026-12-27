// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26lib.h -- the games on the card: every .a26, .bin and .zip in /Atari 2600 and
// its folders, by title. A game is its CRC-32: the second copy of the same
// bytes isn't listed. It all lives in the PSRAM.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "a26store.h"

#define LIB_MAX  (ST_GAMES - 32)        // games
#define ZIP_MAX  0x100000               // a .zip's size
#define LIB_ROOM 0x90000                // bytes of PSRAM

typedef struct {
    char file[FS_NAME];                 // its name without the folder (cut to 63)
    uint32_t clus, size, crc;
    uint32_t text;                      // its entry in TITLES.DAT, 0 none
    uint8_t zip;                        // it's in a .zip: size is the zip's
    uint8_t contig, tagged, stem;       // tagged: another game has this title too, stem: the name's length without .bin
} lib_game_t;

// Reads the folders, and the files that GAMES.DAT doesn't know yet. sector:
// 512 bytes. tell(done, all) is called as it goes. How many games there are.
int lib_load(fs_t *fs, uint8_t *room, uint8_t *sector, void (*tell)(int done, int all));
extern int lib_n;
extern bool lib_more;                   // there were more than LIB_MAX
lib_game_t *lib_game(int k);            // the k-th by title
void lib_title(const lib_game_t *g, char *to, int max);     // with its tag, or the file's name, if another has the same
const char *lib_maker(const lib_game_t *g);
const char *lib_year(const lib_game_t *g);
int lib_letter(int k);                  // 0 for a number or a sign, 1-26 A-Z
void lib_file(const lib_game_t *g, fs_file_t *f);           // for fs_open()

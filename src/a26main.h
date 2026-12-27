// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26main.h -- what main.c, the browser (a26brow.c) and the picture writer
// (a26shot.c) share.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "a26keys.h"
#include "a26lib.h"

// the PSRAM: a big game's ROM, what the card holds, the games, a frame, the browser's screen
#define BIG_ROM    0x000000
#define BIG_STORE  0x080000
#define BIG_LIB    0x110000
#define BIG_FRAME  0x1a0000
#define BIG_CANVAS 0x1b0000
#define BIG_ZIP    0x200000                 // a .zip's game, packed
extern uint8_t *big;                        // NULL: no PSRAM, so no browser

// main.c
void feed(void);                            // every pass of every loop
extern fs_t fs;
extern uint8_t sector[512];
extern cvin_t in;
extern a26keys_t kb;
void read_controls(void);                   // once a TV frame: in, kb
const char *rom_open(const fs_file_t *f);   // NULL, or why not
int rom_more(int sectors);                  // reads that much: 1 there's more, 0 that's all, -1 it didn't read
const char *rom_start(uint32_t *crc);       // the 2600 switched on with it: NULL, or why not
void store_open(void);                      // the browser's files (once)

// a26brow.c: the game the player picks (its ROM isn't loaded). start: the CRC to begin at, 0 the last one
lib_game_t *browser(uint32_t start);

// a26shot.c: a kept frame into the three sizes and onto the card, a little at a time
pic_frame_t *shot_room(void);               // where to keep the frame, NULL while the last one is still being written
void shot_begin(uint32_t crc, bool yours);
bool shot_busy(void);
bool shot_step(void);                       // false: nothing to do

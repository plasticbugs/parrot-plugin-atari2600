// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26store.h -- what the game browser keeps on the card, in
// /Atari 2600/.browser (the menu leaves out names that start with a dot):
//
//   PICS00.DAT ...  the pictures, 32 to a file of 377,344 bytes, made as
//                   they fill. Each picture has its game's CRC-32, so it
//                   goes with the game whatever the file is called
//   STATE.DAT       favorites, the games played and the ones that make no
//                   picture, the view, the filter and the last game
//   GAMES.DAT       the games' CRC-32s, so that only new files are read
//   TITLES.DAT      (not written) the games' names, years and makers
//
// The power can go at any write. Every write goes to sectors that nothing
// needs yet, and the last one, with a checksum of the rest, is what counts:
// a picture's data goes in a free place and its header after it, and the
// state has two copies written in turn. A file is made once, whole, and
// never grows. (GAMES.DAT is only a shortcut: spoiled, it's made again.)
//
// Plain C: the Mac tests cut the power at every write (test/a26/store.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "a26pic.h"
#include "cvsd.h"

#define ST_HOME     "/Atari 2600"
#define ST_DIR      ST_HOME "/.browser"
#define ST_ROOM     0x90000             // bytes of PSRAM it needs
#define ST_CHUNKS   64                  // picture files at most: 2048 pictures
#define ST_PER      32
#define ST_SECTORS  23                  // a picture: its header and its data
#define ST_FILE     ((1 + ST_PER * ST_SECTORS) * 512)       // 737 sectors: opens however scattered it is
#define ST_GAMES    2048                // GAMES.DAT's room
#define ST_RECS     1024                // STATE.DAT's

enum { ST_FAV = 1, ST_NOPIC = 2, ST_PLAYED = 4, ST_TINT1 = 8, ST_TINT2 = 16, ST_CANT = 32 };
// (a game's flags. TINT: its colour set, CANT: a cart this can't run)
enum { ST_OK, ST_READONLY, ST_FULL };                   // why nothing (more) is kept

typedef struct { uint32_t clus, size, name, crc; } st_game_t;       // GAMES.DAT's record
typedef struct { uint8_t view, filter, mouse, roller, drive; uint32_t last; } st_set_t;

// fs: mounted, with a writer or without. room: ST_ROOM bytes. salt: any number
// that differs from run to run. It makes nothing. (Every sector goes through
// fs->read and fs->write: the plugin's keep the console going.)
void st_open(fs_t *fs, uint8_t *room, uint32_t salt);
extern int st_why;                      // ST_*
extern bool st_full;                    // no room for more pictures

// ---- pictures
int st_find(uint32_t crc);              // the game's picture, or -1
bool st_yours(int pic);                 // chosen by the player
int st_count(void);
bool st_read(int pic, int size, uint8_t *to);   // one size (a26pic.h), checked; false: gone, and st_find won't find it again
const uint8_t *st_place(int pic);       // its PIC_PLACE bytes (until the next call here), NULL: they didn't read
uint8_t *st_put_room(void);             // PIC_BYTES to make the next picture in, NULL while one is being written
void st_put(uint32_t crc, bool yours);  // write what's there: st_step() does it

// ---- the state
unsigned st_flags(uint32_t crc);
void st_set_flags(uint32_t crc, unsigned set, unsigned clear);
extern st_set_t st_set;                 // change it and call st_changed()
void st_changed(void);
// the game about to run for its picture (0: none). A game found here at the
// next start was running when the power went. After the third time in a row
// it gets no picture (ST_NOPIC).
void st_trying(uint32_t crc);

// ---- the writes: each call is one sector at most (now and then a new file).
// false: nothing left to do. now: also what could wait a little (the state).
bool st_step(bool now);
bool st_busy(void);             // st_step(false) has something to do
void st_finish(void);                   // all of it (on the way back to the menu)

// ---- GAMES.DAT: *n records in the room it returns; and written back
st_game_t *st_games(uint32_t *n);
void st_games_write(uint32_t n);

// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26pic.h -- the game browser's pictures, made from the 2600's frames in
// the three sizes the browser shows. And the player for its moving preview:
// it watches the game for a few seconds, then presses Reset and moves
// about. While it does it can choose the frame with the most to see. When
// nothing happens any more (the game is over) it presses Reset again and
// moves another way.
//
//   picm_start(&m, frame, again);           // after a26_load, a26cv_start
//   while (picm_step(&m) && m.choosing) {}  // one of the 2600's frames each
//   if (m.best > 0) for (k = 0; k < PIC_STRIPS; k++) pic_encode(frame, k, out);
//   while (picm_step(&m)) { ... }           // and it plays on
//
// A picture is PIC_BYTES: each size starts a sector of its own. A size is its
// rows of 8x8 cells, 8 bytes of pattern and 8 of colour for each cell.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "a26cv.h"

enum { PIC_LIST, PIC_BIG, PIC_CELL, PIC_SIZES };
typedef struct { uint8_t w, h; uint16_t at; } pic_size_t;
extern const pic_size_t pic_sizes[PIC_SIZES];
#define PIC_BYTES  11264        // 22 sectors: 128x96 at 0, 192x144 at 3072, 72x56 at 10240
#define PIC_PLACE  9984         // and 8 bytes: which of the TV's lines it shows, so the moving preview starts there too
#define PIC_STRIPS (12 + 18 + 7)

#define PIC_LINES 256
#define PIC_FRONT 0x10          // a pixel that isn't the background's colour
typedef struct {
    uint8_t px[PIC_LINES][A26_W];           // TMS9918 colours, PIC_FRONT set in front of the background
    uint32_t n;                             // lines
    int32_t first, all;                     // where they were on the TV (all: with those past PIC_LINES)
    bool pal;
} pic_frame_t;

bool pic_any(void);                         // there is something to see in the frame on now (quick)
int pic_score(void);                        // how much there is to see in the frame on now: 0 is nothing
void pic_take(pic_frame_t *f);              // keep it
// a row of cells of a size (w / 8 * 16 bytes): of frame f, or with NULL of the frame on now
void pic_strip(const pic_frame_t *f, int size, int row, uint8_t *out);
void pic_encode(const pic_frame_t *f, int strip, uint8_t *pic);         // strip 0 to PIC_STRIPS - 1 of all three sizes
bool pic_place(const uint8_t *p);           // the 8 bytes: a26cv_place() with them. false: they aren't there (an older picture)

#define PIC_GOOD 2600           // a score worth keeping if the player moves on
typedef struct {
    pic_frame_t *keep;
    bool choosing;
    int frame, best, last_better;           // (frame: since the game was switched on, or from its last Reset)
    int again;
    int same, dull;                         // frames without a change, and Resets that didn't help
    uint16_t bands[PIC_LINES / 8];          // what it looked like a moment ago
} picm_t;
// keep: where the best frame goes, NULL when none is wanted. again: 0, or how
// many times this game's picture was made anew (it looks at other moments then)
void picm_start(picm_t *m, pic_frame_t *keep, int again);
void picm_skip(picm_t *m);                  // after picm_start: past the title, straight to Reset
bool picm_step(picm_t *m);                  // runs a frame; false when the game has stopped (it jams)

// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26paddle.h -- a 2600 paddle turned by a stick, a USB pad's stick, a
// mouse or the Super Action Controller's roller, whichever moved last, with no jump from one to the next.
//
// The 2600 times how long the paddle takes to fill a capacitor, and most
// games stop asking well before the paddle's end. Past the last place a
// game asks about the paddle would turn with nothing moving on the screen,
// so it stops there, and turns back at once. Where that is comes from the
// game's own reads (a26_pot in a26.h).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PADDLE_ONE 65536                // a step of the 2600's 256
typedef struct {
    int32_t at;                         // 0 (fully right) to 255 * PADDLE_ONE (fully left)
    int32_t lo, hi;                     // what the game can tell apart
    int32_t owed;                       // of the roller's turn, still to come
    int32_t speed;                      // the stick's, faster the longer it's held
    int32_t aim, aim_was;               // the pad's stick, -2048 to 2047, and where it was when something else moved
    bool aiming, gliding;               // the pad's stick has it, and is on its way to where it points
    int32_t first[2], last[2];          // the reads of the last 64 to 128 frames
    uint8_t frames;
    bool reads[2], whole[2];
} paddle_t;

// a game starts
void paddle_start(paddle_t *p);
// what the game asked in its last frame: a26_pot[n]'s
void paddle_reads(paddle_t *p, uint32_t first, uint32_t last, unsigned empty, unsigned full);
// the roller's steps since the last frame, right positive, each of them
// `each` of the paddle's 256, spread over the next few frames
void paddle_roller(paddle_t *p, int steps, int each);
// a frame: dir 1 left, -1 right, 0 (a stick); lx a pad's stick (0: none or at
// rest); dx the mouse's counts, right positive, `counts` of them for the whole
// turn. Returns the paddle in 1/256ths of a step.
uint16_t paddle_frame(paddle_t *p, int dir, int lx, int32_t dx, int32_t counts);

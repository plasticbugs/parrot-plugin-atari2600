// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26rate.h -- a picture every frame, if there's time for it, or every 2nd.
// The time spent waiting is added up for 32 TV frames, and then: with a
// picture every frame, would a tenth of the time be left? A game that falls
// behind goes back at once, and each time it does it waits longer before it
// tries again. (test/a26/rate.c)
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define RATE_FRAMES 32
typedef struct {
    uint32_t tv, t;                     // when these 32 frames began: cvf_frames(), and in us
    uint32_t idle, pic, pics;           // us waited, us in pictures, and the pictures
    uint32_t wait, hold;                // 32 frames each: before it tries again, and the next time
    uint8_t behind;                     // how often it was behind
    uint8_t every;                      // 1 or 2
} a26_rate_t;

static inline void a26_rate_window(a26_rate_t *r, uint32_t tv, uint32_t us) {
    r->tv = tv, r->t = us;
    r->idle = r->pic = r->pics = r->behind = 0;
}
static inline void a26_rate_start(a26_rate_t *r, uint32_t tv, uint32_t us) {
    r->every = 2, r->wait = 0, r->hold = 4;
    a26_rate_window(r, tv, us);
}
// before each of the game's frames
static inline void a26_rate_step(a26_rate_t *r, uint32_t tv, uint32_t us) {
    const uint32_t frames = tv - r->tv, all = us - r->t;
    if (r->every == 1 && r->behind > 1) {
        r->every = 2;
        r->wait = r->hold;
        if (r->hold < 64) r->hold *= 2;
        a26_rate_window(r, tv, us);
        return;
    }
    if (frames < RATE_FRAMES) return;
    if (r->wait) {
        r->wait--;
    } else if (r->every == 2 && r->pics && !r->behind) {
        const uint32_t busy = all - (r->idle < all ? r->idle : all);
        const uint32_t more = frames > r->pics ? r->pic / r->pics * (frames - r->pics) : 0;
        if (busy + more < all / 10 * 9) r->every = 1;
    }
    a26_rate_window(r, tv, us);
}

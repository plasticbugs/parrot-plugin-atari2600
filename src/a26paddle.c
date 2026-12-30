// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26paddle.c -- see a26paddle.h.
#include "a26paddle.h"

#include <string.h>

#define END  (255 * PADDLE_ONE)
#define REST 300                        // a pad's stick this near the middle is at rest

void paddle_start(paddle_t *p) {
    memset(p, 0, sizeof *p);
    p->at = END / 2;
    p->hi = END;
}

// (a step of the paddle is 340 of the 2600's colour clocks: a26tia.c)
static int32_t of_clocks(uint32_t t) { return t > 86700 ? END : (int32_t)(t * 771 / 4); }

void paddle_reads(paddle_t *p, uint32_t first, uint32_t last, unsigned empty, unsigned full) {
    if (empty + full) {
        const int32_t a = of_clocks(first), b = of_clocks(last);
        if (!p->reads[0] || a < p->first[0]) p->first[0] = a;
        if (!p->reads[0] || b > p->last[0]) p->last[0] = b;
        p->reads[0] = true;
        // (a game that stops asking once it knows says nothing about how far it would go)
        if (full == 1) p->whole[0] = true;
    }
    if (++p->frames < 64) return;
    p->frames = 0;
    p->lo = 0;
    p->hi = END;
    if (p->reads[0] || p->reads[1]) {
        const int k = p->reads[0] ? 0 : 1, j = p->reads[1] ? 1 : 0;
        const int32_t a = p->first[k] < p->first[j] ? p->first[k] : p->first[j], b = p->last[k] > p->last[j] ? p->last[k] : p->last[j];
        if (b - a >= 16 * PADDLE_ONE) {
            p->lo = a < PADDLE_ONE ? 0 : a - PADDLE_ONE;
            if (!p->whole[0] && !p->whole[1] && b < END - PADDLE_ONE) p->hi = b + PADDLE_ONE;
        }
    }
    p->first[1] = p->first[0], p->last[1] = p->last[0], p->reads[1] = p->reads[0], p->whole[1] = p->whole[0];
    p->reads[0] = p->whole[0] = false;
}

void paddle_roller(paddle_t *p, int steps) {
    const int n = steps < 0 ? -steps : steps;
    // (slowly 3 of the paddle's 256 a step, and up to 7: across the screen in half a turn of the thumb)
    p->owed -= steps * (2 + (n < 5 ? n : 5)) * PADDLE_ONE;
}

uint16_t paddle_frame(paddle_t *p, int dir, int lx, int32_t dx, int32_t counts) {
    const int32_t was = p->at;
    int32_t at = was;
    if (lx > -REST && lx < REST) lx = 0;
    if (dx) {
        dx = dx > counts ? counts : dx < -counts ? -counts : dx;
        at -= dx * (END / counts);
        at = at < 0 ? 0 : at > END ? END : at;
    }
    if (p->owed) {
        const int32_t left = p->owed < 0 ? -p->owed : p->owed, one = left <= PADDLE_ONE ? left : left / 3 < PADDLE_ONE ? PADDLE_ONE : left / 3;
        const int32_t by = p->owed < 0 ? -one : one;
        p->owed -= by;
        at += by;
        dx = 1;                             // (it moved: the pad's stick lets go)
    }
    if (dir) {
        p->speed = p->speed < 1490 ? p->speed + 90 : p->speed;
        at += dir * (200 + p->speed) * (PADDLE_ONE / 256);
    } else {
        p->speed = 0;
    }
    if (dx || dir) {
        p->aiming = false;
        p->aim_was = lx;
    } else if (lx) {
        const int d = lx - p->aim_was;
        if (!p->aiming && (d > 100 || d < -100)) p->aiming = p->gliding = true;
        if (p->aiming) {
            // to where the stick points, its whole way being what the game can
            // tell apart. From somewhere else: in a few frames, not in one
            const int32_t to = p->lo + (p->hi - p->lo) / 4096 * (2048 - lx), far = to - at, most = (p->hi - p->lo) / 12;
            if (!p->gliding || (far <= most && far >= -most)) p->gliding = false, at = to;
            else at += far > 0 ? most : -most;
        }
    } else {
        p->aiming = false;
        p->aim_was = 0;
    }
    if (at != was) {
        const int32_t in = at < p->lo ? p->lo : at > p->hi ? p->hi : at;
        if (in != at) p->owed = 0;          // (at an end: it turns back at once)
        at = in;
    }
    p->at = at;
    return (uint16_t)(at / 256);
}

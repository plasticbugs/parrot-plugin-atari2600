// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// test/a26/paddle.c -- the paddle (src/a26paddle.c): a mouse, a stick and a
// pad's stick, one after the other
#include <stdio.h>
#include <stdlib.h>

#include "a26paddle.h"

static int bad;
#define CHECK(x) do { if (!(x)) { printf("paddle.c:%d: %s\n", __LINE__, #x); bad++; } } while (0)

// a game that asks at every line from line 30 to 200, whatever the answer
static uint16_t frame(paddle_t *p, int dir, int lx, int dx) {
    const uint32_t full = (uint32_t)(p->at / 256) * 340u >> 8, first = 30 * 228, last = 200 * 228;
    unsigned n = 0, all = 171;
    for (uint32_t t = first; t <= last; t += 228) n += t >= full;
    paddle_reads(p, first, last, all - n, n);
    return paddle_frame(p, dir, lx, dx, 2000);
}

int main(void) {
    paddle_t p;
    paddle_start(&p);
    uint16_t at = 0, was;
    for (int k = 0; k < 200; k++) at = frame(&p, 0, 0, 0);
    CHECK(at == 255 * 128);                                 // still: it doesn't move
    CHECK(p.lo > 10 * PADDLE_ONE && p.lo < 21 * PADDLE_ONE && p.hi > 133 * PADDLE_ONE && p.hi < 137 * PADDLE_ONE);
    // one count at a time is as far as all at once
    was = at;
    for (int k = 0; k < 100; k++) at = frame(&p, 0, 0, 1);
    const int one = was - at;
    CHECK(one > 0);
    for (int k = 0; k < 100; k++) at = frame(&p, 0, 0, -1);
    CHECK(abs(at - was) <= 1);
    at = frame(&p, 0, 0, 100);
    CHECK(abs((was - at) - one) <= 1);
    // far past an end, and back: it turns at once
    for (int k = 0; k < 50; k++) at = frame(&p, 0, 0, 500);
    CHECK(at == p.lo / 256);
    was = at;
    at = frame(&p, 0, 0, -3);
    CHECK(at > was + 60);
    for (int k = 0; k < 50; k++) at = frame(&p, 0, 0, -500);
    CHECK(at == p.hi / 256);
    was = at;
    at = frame(&p, 0, 0, 3);
    CHECK(at < was - 60);
    // a pad's stick takes over with no jump, then is where it points
    const int whole = (p.hi - p.lo) / 256;
    int most = 0;
    for (int k = 0; k < 40; k++) {
        was = at;
        at = frame(&p, 0, 1500, 0);
        if (abs(at - was) > most) most = abs(at - was);
    }
    CHECK(most <= whole / 12 + 1);
    CHECK(abs(at - (p.lo / 256 + whole * 548 / 4096)) < 40);
    was = at;
    at = frame(&p, 0, 900, 0);
    CHECK(at - was > whole / 8);                            // (no glide now)
    // held still as the mouse moves: the mouse has it
    at = frame(&p, 0, 900, -200);
    was = at;
    for (int k = 0; k < 10; k++) at = frame(&p, 0, 920, 0);
    CHECK(at == was);
    // let go of: it stays
    at = frame(&p, 0, 0, 0);
    CHECK(at == was);
    // the console's stick: faster the longer, and it stops at once
    const int a = at;
    at = frame(&p, -1, 0, 0);
    const int first = a - at;
    for (int k = 0; k < 10; k++) was = at, at = frame(&p, -1, 0, 0);
    CHECK(first > 0 && was - at > first);
    was = at;
    at = frame(&p, 0, 0, 0);
    CHECK(at == was);
    // a game that stops asking once it knows: the whole turn is there
    paddle_start(&p);
    for (int k = 0; k < 200; k++) {
        const uint32_t full = (uint32_t)(p.at / 256) * 340u >> 8;
        paddle_reads(&p, 0, full, 20, 1);
        paddle_frame(&p, 0, 0, -20, 2000);
    }
    CHECK(p.at == 255 * PADDLE_ONE);
    // the roller: a step goes as far as it's told, all of it comes within a
    // few frames and none of them jumps, and back is as far as there
    paddle_start(&p);
    for (int k = 0; k < 200; k++) at = frame(&p, 0, 0, 0);
    static const int each[] = {12, 24, 48};
    for (int j = 0; j < 3; j++) {
        was = at;
        paddle_roller(&p, 1, each[j]);
        int moves = 0;
        for (int k = 0; k < 16; k++) {
            const uint16_t b = at;
            at = frame(&p, 0, 0, 0);
            CHECK(at <= b && b - at <= each[j] * 256 / 3 + 1);
            moves += at != b;
        }
        CHECK(was - at == each[j] * 256 && moves >= 4 && moves <= 12);
        paddle_roller(&p, -1, each[j]);
        for (int k = 0; k < 16; k++) at = frame(&p, 0, 0, 0);
        CHECK(at == was);
    }
    for (int k = 0; k < 40; k++) paddle_roller(&p, 7, 48), at = frame(&p, 0, 0, 0);
    CHECK(at == p.lo / 256 && p.owed == 0);
    paddle_roller(&p, -2, 24);
    was = at;
    at = frame(&p, 0, 0, 0);
    CHECK(at > was);                                        // it turns back at once
    printf(bad ? "paddle: %d wrong\n" : "paddle: all right\n", bad);
    return bad != 0;
}

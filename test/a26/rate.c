// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// test/a26/rate.c -- src/a26rate.h in a loop like main.c's, with made-up
// times: a light game gets a picture every frame, a heavy one every 2nd,
// and one that turns heavy goes back without going to and fro.
#include <stdio.h>
#include "a26rate.h"
#define TV_US 16770u
static int bad;
// frame and picture times in us (heavier from frame `turn` to `end`); the pictures a frame, over the last half
static double play(const char *what, uint32_t frame, uint32_t pic, uint32_t heavy, uint32_t turn, uint32_t end, int *changes, uint32_t *slowest) {
    a26_rate_t r;
    uint64_t now = 0;
    uint32_t tv = 0, pics = 0, seen = 0, since = 0;
    int32_t credit = 0;
    int was = 2;
    *changes = 0, *slowest = 0;
    a26_rate_start(&r, 0, 0);
    for (uint32_t n = 0; n < 7200;) {
        const uint32_t t = (uint32_t)(now / TV_US);
        credit += (int32_t)(t - tv);
        tv = t;
        if (credit <= 0) {
            const uint32_t w = (uint32_t)((uint64_t)(t + 1) * TV_US - now);
            r.idle += w, now += w;
            continue;
        }
        if (credit > 2) { if (r.behind < 255) r.behind++; if ((uint32_t)credit > *slowest) *slowest = (uint32_t)credit; }
        a26_rate_step(&r, tv, (uint32_t)now);
        if (r.every != was) ++*changes, was = r.every;
        if (credit > 4) credit = 1;
        credit--;
        n++, since++;
        now += n >= turn && n < end ? heavy : frame;
        if (credit <= 1 && since >= r.every) since = 0, now += pic, r.pic += pic, r.pics++, pics += n > 3600;
        seen += n > 3600;
    }
    printf("%s: %.2f pictures a frame at the end, %d changes\n", what, (double)pics / seen, *changes);
    return (double)pics / seen;
}
#define CHECK(ok) do { if (!(ok)) { bad++; printf("FAIL line %d\n", __LINE__); } } while (0)
int main(void) {
    int c;
    uint32_t s;
    CHECK(play("light", 9000, 1500, 0, 9999, 0, &c, &s) > 0.99 && c == 1 && !s);
    CHECK(play("nearly full", 14300, 1500, 0, 9999, 0, &c, &s) < 0.51 && c == 0);
    CHECK(play("too heavy for every frame", 15300, 1700, 0, 9999, 0, &c, &s) < 0.51 && c == 0);
    CHECK(play("light, then heavy", 9000, 1500, 15800, 1800, 9999, &c, &s) < 0.55 && c == 2);
    CHECK(play("heavy for a while", 9000, 1500, 15800, 1800, 2400, &c, &s) > 0.99 && c == 3);
    puts(bad ? "FAIL" : "the picture rate: all ok");
    return bad != 0;
}

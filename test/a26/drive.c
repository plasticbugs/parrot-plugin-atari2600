// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// test/a26/drive.c -- Atari's driving controller (src/a26drive.c): slow, fast
// and too fast, bouncing contacts, and everything it must not be taken for
#include <stdio.h>
#include <stdlib.h>

#include "a26drive.h"

static int bad;
#define CHECK(x) do { if (!(x)) { printf("drive.c:%d: %s\n", __LINE__, #x); bad++; } } while (0)
enum { UP = 1, RIGHT = 2, DOWN = 4, LEFT = 8 };
static const uint8_t knob[4] = {0, DOWN, UP | DOWN, UP};     // to the right

// (its own, so that every system has the same numbers)
static uint32_t seed = 2654435761u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed >> 4; }

static int look(drive_t *d, uint8_t held) { drive_see(d, (uint8_t)~held & 15); return drive_steps(d); }
static uint8_t at(double turned) { return knob[(int)(turned + 4000) & 3]; }

// a knob that turns `by` steps in `frames` frames, from *turned
static int spin(drive_t *d, double *turned, double by, int frames, int bounce, int *wrong) {
    const double from = *turned;
    int all = 0;
    for (int k = 1; k <= frames; k++) {
        *turned = from + by * k / frames;
        double t = *turned;
        // (a contact that bounces, just after a step: this look finds it open again)
        if (bounce && (int)(t + 4000) != (int)(from + by * (k - 1) / frames + 4000) && rnd() % 3 == 0) t = from + by * (k - 1) / frames;
        const int s = look(d, at(t));
        if (s * by < 0) *wrong += abs(s);
        all += s;
    }
    return all;
}

// ... and stops
static int turn(drive_t *d, double *turned, double by, int frames, int bounce, int *wrong) {
    int all = spin(d, turned, by, frames, bounce, wrong);
    for (int k = 0; k < 3; k++) all += look(d, at(*turned));
    return all;
}

int main(void) {
    drive_t d = {0};
    double t = 0.5;
    int wrong = 0;
    // it's known after 14 steps, and nothing moves before that
    turn(&d, &t, 40, 400, 0, &wrong);
    CHECK(!d.known);                                        // (slower than that isn't enough)
    CHECK(turn(&d, &t, 13, 58, 0, &wrong) == 0 && !d.known);
    CHECK(turn(&d, &t, 14, 58, 0, &wrong) == 0 && d.known);
    // each step counts, both ways, from very slow to one a frame, bounces or not
    for (int frames = 32; frames <= 16 * 60; frames *= 2)
        for (int b = 0; b < 2; b++) {
            CHECK(turn(&d, &t, 32, frames, b && frames > 64, &wrong) == 32);
            CHECK(turn(&d, &t, -32, frames, b && frames > 64, &wrong) == -32);
        }
    CHECK(!wrong);
    // more than a step a frame, up to three: never the wrong way (it speeds up on its way there, as a hand does)
    for (double fast = 1.1; fast <= 3; fast += 0.1)
        for (int way = -1; way <= 1; way += 2) {
            for (int k = 0; k < 40; k++) look(&d, at(t));
            int all = spin(&d, &t, way * 8, 12, 0, &wrong);
            all += spin(&d, &t, way * 12, 8, 0, &wrong);
            all += turn(&d, &t, way * (int)(fast * 60), 60, 0, &wrong);
            if (wrong || all * way <= 0) printf("%.1f steps a frame: %d, %d the wrong way\n", fast, all * way, wrong), wrong = 0;
            CHECK(all * way > 0 && (fast > 1.9 || abs(all) >= (int)(fast * 60)));
        }
    CHECK(!wrong);
    // two steps at once from standing still: no way to tell, so it stays where it is
    for (int k = 0; k < 40; k++) look(&d, at(t));
    t += 2;
    CHECK(look(&d, at(t)) == 0 && look(&d, at(t)) == 0);
    // left or right: it's a joystick
    look(&d, LEFT);
    CHECK(!d.known && look(&d, UP) == 0 && look(&d, 0) == 0);

    // not one of these is a driving controller. A joystick: any of its nine places, for any time
    d = (drive_t){0};
    static const uint8_t stick[9] = {0, UP, DOWN, LEFT, RIGHT, UP | LEFT, UP | RIGHT, DOWN | LEFT, DOWN | RIGHT};
    int found = 0;
    for (int k = 0; k < 4000000; k++) {
        const uint8_t s = stick[rnd() % 9];
        for (int n = rnd() % 4; n >= 0; n--) found += look(&d, s) != 0 || d.known;
    }
    CHECK(!found);
    // only up and down, as fast as it goes
    d = (drive_t){0};
    for (int k = 0; k < 4000000; k++) found += look(&d, stick[rnd() % 3]) != 0 || d.known;
    CHECK(!found);
    // two sticks on a Y adapter, both busy: up and down come together
    d = (drive_t){0};
    long both = 0;
    uint8_t a = 0, b = 0;
    int an = 0, bn = 0, games = 0;
    for (long k = 0; k < 60L * 3600 * 100; k++) {           // 100 hours of it
        if (--an < 0) a = stick[rnd() % 9], an = 4 + rnd() % 20;
        if (--bn < 0) b = stick[rnd() % 9], bn = 4 + rnd() % 20;
        const bool was = d.known;
        look(&d, a | b);
        both += ((a | b) & 5) == 5;
        games += d.known && !was;
    }
    printf("two sticks on one port, up and down together in %ld frames of 100 hours: taken for a knob %d times\n", both, games);
    CHECK(games == 0);
    // the worst there is: one player goes up again and again, the other down, never left or right, each in a time of their own
    long tries = 0;
    int taken = 0;
    for (int n = 0; n < 200000; n++, tries++) {
        d = (drive_t){0};
        int ta = rnd() % 30, tb = rnd() % 30, k = 0;
        bool ua = false, ub = false;
        for (; k < 600 && !d.known; k++) {                  // 10 seconds
            if (--ta < 0) ua = !ua, ta = 5 + rnd() % 20;
            if (--tb < 0) ub = !ub, tb = 5 + rnd() % 20;
            look(&d, (uint8_t)((ua ? UP : 0) | (ub ? DOWN : 0)));
        }
        taken += d.known;
    }
    printf("one only up and one only down, over and over: taken for a knob in %d of %ld ten seconds\n", taken, tries);
    CHECK(taken <= 2);                                      // (about 1 in 800,000. Then a message comes up, and left or right ends it)
    printf(bad ? "drive: %d wrong\n" : "drive: all right\n", bad);
    return bad != 0;
}

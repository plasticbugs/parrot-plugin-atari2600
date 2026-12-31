// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26drive.c -- see a26drive.h.
#include "a26drive.h"

void drive_see(drive_t *d, uint8_t joy) {
    const bool up = !(joy & 1), down = !(joy & 4);
    const uint8_t to = down ? up ? 2 : 1 : up ? 3 : 0;
    if ((joy & 10) != 10) {                                 // left or right: a joystick
        *d = (drive_t){.at = to};
        return;
    }
    if (d->since < 255) d->since++;
    if (d->since > DRIVE_FRESH) d->dir = 0;
    if (d->fast) d->fast--;
    const int by = (to - d->at) & 3, was = d->dir;
    int move;
    if (!by) {
        d->back = false;
        return;
    }
    if (by == 2) {                                          // one was missed: it goes on the way it was going
        move = d->back ? -2 * was : 2 * was;
        if (!d->back) d->fast = 4;
    } else {
        move = by == 1 ? 1 : -1;
        if (move == -was && d->fast) {
            move = 0;                                       // (too fast to tell, but nobody turns round that fast)
            d->fast = 4;
        } else if (move == -was && !d->back) {
            d->back = true;                                 // (if it's still there at the next look, it's true)
            return;
        }
    }
    if (d->since > DRIVE_QUICK) d->run = 0;
    d->run = move != 1 && move != -1 ? 0 : move == was ? (uint8_t)(d->run + (d->run < 255)) : 1;
    d->at = to;
    d->back = false;
    d->since = 0;
    if (move) d->dir = move > 0 ? 1 : -1;                   // (none: the way it was going)
    if (d->known) {
        const int all = d->steps + move;
        d->steps = (int8_t)(all > 100 ? 100 : all < -100 ? -100 : all);
    } else {
        d->known = d->run >= DRIVE_KNOWN;
    }
}

int drive_steps(drive_t *d) {
    const int n = d->steps;
    d->steps = 0;
    return n;
}

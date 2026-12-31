// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26drive.h -- Atari's own driving controller in a controller port. Its knob
// has two switches, on the lines of a joystick's up and down, and turning it
// goes through none, down, both and up (to the right; the other way round to
// the left), 16 steps a turn. It turns for ever.
//
// Nothing else says what it is, so it has to show it: 14 steps the same way,
// each within a tenth of a second of the last. A joystick can't have up and
// down both on. Two of them on a Y adapter can, but hardly ever in that order
// that many times running: about once in 800,000 tries of ten seconds each, with
// one going only up and the other only down (test/a26/drive.c). The left and
// right lines aren't wired in a driving controller, so either of them says
// it's something else.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DRIVE_KNOWN 14                  // steps the same way that show what it is
#define DRIVE_QUICK 6                   // and the TV frames each of them may take
#define DRIVE_FRESH 12                  // TV frames after a step that the turn is taken to go on
typedef struct {
    uint8_t at;                         // where in the four it is
    int8_t dir;                         // which way it's turning, 0 it isn't
    uint8_t run, since;                 // steps the same way, frames since the last
    bool known;                         // it's a driving controller
    bool back;                          // the last look had it a step back: a bounce, or it's turning round
    uint8_t fast;                       // it went more than a step a frame: this many more looks
    int8_t steps;
} drive_t;

// once a TV frame: a controller's joystick lines as cvf_input() has them (low is pressed)
void drive_see(drive_t *d, uint8_t joy);
// the steps since it was last asked, right positive (none before it's known)
int drive_steps(drive_t *d);

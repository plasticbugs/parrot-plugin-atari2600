// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26cv.h -- the 2600's picture and sound on the ColecoVision: its 160
// pixels as 240 (2 1 2 1, a TV's shape), its lines as 192, its colours as
// the TMS9918's, sprites that flicker held still, and the lists that send
// it all (lib/arcade's Graphics II screen).
//
//   a26cv_init();  a26cv_start();        // a game starts
//   a26_out = a26cv_px;
//   each of the 2600's frames:           a26_frame(); a26cv_frame();
//   when a26cv_want_picture():           a26cv_picture();
//   once a TV frame:                     n = a26cv_list(list);
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "a26.h"
#include "arcade/arcscreen.h"

#define A26CV_EVERY 2           // TV frames from one picture to the next, at least, in a game with no time for more
#define A26CV_SKIP  4           // and at most, while the console still waits for the last one's bytes

extern uint8_t a26cv_px[A26_W * A26_ROWS];
extern arc_screen_t a26cv_screen;
extern bool a26cv_pal;          // the game's picture is a PAL one (by its lines)
extern uint8_t a26cv_every;     // 1: a picture every frame, or A26CV_EVERY (at the start)
extern bool a26cv_steady;       // hold flickering sprites still (true at the start)
// 0: the game's own (at the start), 1 and 2: every hue one step on, or back,
// 3: PAL colours for a game with NTSC's lines, or the other way round
void a26cv_set_colours(int set);
int a26cv_colour_set(void);

void a26cv_init(void);
void a26cv_start(void);
void a26cv_frame(void);
bool a26cv_want_picture(void);
void a26cv_picture(void);
void a26cv_look(void);        // a26cv_picture()'s first part alone (which lines, NTSC or PAL), for a preview
size_t a26cv_list(uint8_t *out);
void a26cv_quiet(bool on);      // no sound (a message on the screen)

// text on the screen (rows 0-23, 32 columns, the menu's font), for messages
void a26cv_text(int row, uint8_t colour, const char *s);
void a26cv_clear(void);
void a26cv_banner(const char *s);    // on the bottom row over the game, for a second and a half

uint32_t a26cv_rgb(unsigned c, bool pal);           // a 2600 colour (0-127) as 0xRRGGBB
uint8_t a26cv_colour(unsigned c, unsigned bk);      // its TMS9918 colour on background bk
// the lines shown now: the first, and how many (192: one for one. More: some become one)
void a26cv_window(int *first, int *n);
// For a preview, after a26cv_start(): the place is found by frame `to` (112 in
// a game), from what's there after frame `from`. Or it's known, from before.
void a26cv_hurry(int from, int to);
void a26cv_place(int first, int n, bool pal);
bool a26cv_settled(void);       // the place and the standard are found (they hardly change after that)
// a line's 160 colours as they're shown, flicker held still (to: 160 bytes, 4-byte aligned)
void a26cv_line(int y, uint8_t *to);

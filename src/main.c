// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// Atari 2600: plays Atari 2600 games (.a26 and .bin files) on the ColecoVision.
//
// The cart has two cores. Core 1 is the cartridge: it answers the console's
// reads from the SDK's frame kernel, which runs one list of video and sound
// writes each TV frame and reads both controllers. Core 0 is this file: it
// loads the game the menu opened, runs the 2600 (a26cpu.c, a26tia.c,
// a26cart.c), and makes the lists (a26cv.c the picture, a26snd.c the sound).
//
// Controls: the stick, and either fire button. Keypad 1 or # is Reset, 2 or
// * is Select, 5 and 6 flip the left and right difficulty switches, 4 is
// colour or black and white, 7 is what's plugged in (it's worked out from
// what the game reads: AUTO), 8 is the power switch, and 9 holds sprites that
// flicker still, or doesn't. Paddles turn with the stick, a pad's left
// stick or a mouse. A game for the 2600's keypads gets the console's
// keypads, and then the fire buttons are Reset (left) and Select (right).
// Controller 2 and USB pad 2 are player 2. A pad's + is Reset, - is Select.
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "a26.h"
#include "a26cv.h"
#include "arcade/arcrun.h"
#include "cvdiag.h"
#include "cvframes.h"
#include "cvinput.h"
#include "cvpsram.h"
#include "cvsd.h"
#include "cvusb.h"
#include "gbkernel.h"
#include "handoff.h"

#define NAME "Atari 2600"
enum { C_LRED = 9, C_LYELLOW = 11, C_GRAY = 14, C_WHITE = 15 };

// ---- the lists --------------------------------------------------------------------------
static uint8_t list[CVF_LIST_MAX];
static size_t len;
static bool pending;            // a list made, not taken yet
static uint32_t list_seen;      // cvf_frames() when the last list was made
static arc_late_t late;

static void publish(void) {
    if (cvf_publish(list, len)) {
        pending = false;
        arc_late_published(&late);
    }
}

// Every pass of the loop, and a few times in each of the 2600's frames
// (a26_poll): a list for each TV frame, made as the frame starts.
static void feed(void) {
    cvf_task(time_us_32());     // RESET, the power, the menu's combo (it doesn't return then)
    cvusb_task();
    if (pending) publish();
    if (!pending && cvf_frames() != list_seen) {
        list_seen = cvf_frames();
        len = a26cv_list(list);
        pending = true;
        publish();
    }
}

// a message on the screen and on the menu's bottom line, then nothing more
static void __attribute__((noreturn)) stop(const char *what, const char *more, const char *note) {
    a26cv_quiet(true);
    a26cv_text(6, C_GRAY, "");
    a26cv_text(10, C_LRED, what);
    a26cv_text(12, C_WHITE, more);
    cvf_note(note);
    for (;;) feed();
}

// ---- the game's file --------------------------------------------------------------------
// Up to 16 KB in RAM (nearly every game). A bigger one goes in the PSRAM,
// which is slower to read, but its cache holds what a frame needs.
#define ROM_RAM 0x4200
static uint8_t __attribute__((aligned(4))) rom_ram[ROM_RAM];
static uint8_t *rom = rom_ram;
static uint8_t __attribute__((aligned(4))) work[A26_WORK];
static uint8_t sector[512];
static fs_t fs;
static fs_file_t file;

static bool read_rom(uint32_t n) {
    for (uint32_t k = 0; k * 512 < n; k++) {
        const uint32_t lba = fs_lba(&fs, k), m = n - k * 512 < 512 ? n - k * 512 : 512;
        if (!lba || !cvsd_read(lba, sector)) return false;
        memcpy(rom + 512 * k, sector, m);
        if ((k & 7) == 7) feed();
    }
    return true;
}

static void game_load(void) {
    const cvl_t *b = cvf_launch();
    if (!b || !b->path[0]) stop("  PICK A GAME IN THE MENU", "  ITS FILE IS A .A26 OR A .BIN", NAME ": pick a game");
    const char *slash = strrchr(b->path, '/');
    char name[33];
    snprintf(name, sizeof name, "  %.28s", slash ? slash + 1 : b->path);
    a26cv_text(4, C_WHITE, name);
    a26cv_text(6, C_GRAY, "  LOADING");
    if (cvsd_open_launched(&fs, b, false, &file) != FS_OK) stop("  THE FILE WON'T OPEN", "", NAME ": can't open it");
    if (file.size > A26_ROM_MAX) stop("  THE GAME IS TOO BIG", "  256 KB IS THE MOST", NAME ": the game is too big");
    if (file.size < 1024) stop("  THAT ISN'T A 2600 GAME", "", NAME ": not a 2600 game");
    if (file.size > ROM_RAM) {
        if (!cvpsram_init()) stop("  THE GAME IS TOO BIG", "  WITHOUT THE CART'S PSRAM", NAME ": no PSRAM for this game");
        rom = CVPSRAM_CACHED;
    }
    if (!read_rom((uint32_t)file.size)) stop("  THE CARD DIDN'T READ", "", NAME ": a read failed");
    const char *err = a26_load(rom, (uint32_t)file.size, work);
    if (err) {
        static char what[33], note[33];
        snprintf(what, sizeof what, "  %.30s", err);
        snprintf(note, sizeof note, "2600: %.26s", err);
        stop(what, "  THIS PLUGIN CAN'T RUN IT", note);
    }
}

// ---- the controls -----------------------------------------------------------------------
static cvin_t in;
static uint8_t switches = A26_COLOUR;       // both difficulties B, as most games' manuals start
static int plugged = -1;            // a26_ctl_t, or -1: what the game seems to read
static int32_t turn[2] = {128 << 8, 128 << 8};      // the paddles, 0-255 in 1/256ths
static int32_t speed[2];
static uint8_t wheel[2], wheel_wait[2];

static const char *const ctl_names[] = {"  JOYSTICKS", "  PADDLES", "  KEYPADS", "  DRIVING CONTROLLERS"};

static uint8_t dirs_of(uint32_t d) {
    return (uint8_t)((d & GP_UP ? A26_UP : 0) | (d & GP_DOWN ? A26_DOWN : 0) | (d & GP_LEFT ? A26_LEFT : 0) | (d & GP_RIGHT ? A26_RIGHT : 0));
}
static uint16_t key_bit(int key) {      // the 2600's keypad: 123 456 789 *0#
    return key < 0 ? 0 : key == CVIN_STAR ? 1u << 9 : key == CVIN_HASH ? 1u << 11 : key == 0 ? 1u << 10 : (uint16_t)(1u << (key - 1));
}

static void controls(void) {
    uint8_t joy, fire, lines;
    cvf_input(&joy, &fire, &lines);
    cvin_frame(&in, joy, fire, lines);
    cvin_update(&in);
    const a26_ctl_t ctl = plugged >= 0 ? (a26_ctl_t)plugged : a26_guess_ctl();
    const uint8_t h = in.held;
    uint8_t stick[2] = {(uint8_t)((h & CVIN_UP ? A26_UP : 0) | (h & CVIN_DOWN ? A26_DOWN : 0) | (h & CVIN_LEFT ? A26_LEFT : 0) |
                                  (h & CVIN_RIGHT ? A26_RIGHT : 0) | (h & (CVIN_FIRE_L | CVIN_FIRE_R) ? A26_FIRE : 0)), 0};
    uint8_t console = switches;
    const int pressed = cvin_key(&in);
    // player 2 (low is pressed: bits 0-3 up, right, down, left)
    cvf_input2(&joy, &fire, &lines);
    const uint8_t j2 = (uint8_t)~joy, f2 = (uint8_t)~fire;
    stick[1] = (uint8_t)((j2 & 1 ? A26_UP : 0) | (j2 & 4 ? A26_DOWN : 0) | (j2 & 8 ? A26_LEFT : 0) | (j2 & 2 ? A26_RIGHT : 0) | (f2 & 3 ? A26_FIRE : 0));
    if (ctl == A26_KEYPAD) {
        a26_in.keypad[0] = key_bit(in.key);
        a26_in.keypad[1] = key_bit(cvin_decode_key(lines));
        if (h & CVIN_FIRE_L) console |= A26_RESET;
        if (h & CVIN_FIRE_R) console |= A26_SELECT;
        if (cvin_pressed(&in) & CVIN_UP) plugged = A26_STICK, a26cv_banner(ctl_names[A26_STICK]);
    } else {
        if (in.key == 1 || in.key == CVIN_HASH) console |= A26_RESET;
        if (in.key == 2 || in.key == CVIN_STAR) console |= A26_SELECT;
        if (pressed == 3) {
            static const char *const names[] = {"  COLORS: AUTO", "  COLORS: SHIFTED ONE WAY", "  COLORS: SHIFTED THE OTHER WAY"};
            const int set = (a26cv_colour_set() + 1) % 3;
            a26cv_set_colours(set);
            a26cv_banner(names[set]);
        } else if (pressed == 4) {
            switches ^= A26_COLOUR;
            a26cv_banner(switches & A26_COLOUR ? "  COLOR" : "  BLACK AND WHITE");
        } else if (pressed == 5) {
            switches ^= A26_DIFF0_A;
            a26cv_banner(switches & A26_DIFF0_A ? "  LEFT DIFFICULTY A" : "  LEFT DIFFICULTY B");
        } else if (pressed == 6) {
            switches ^= A26_DIFF1_A;
            a26cv_banner(switches & A26_DIFF1_A ? "  RIGHT DIFFICULTY A" : "  RIGHT DIFFICULTY B");
        } else if (pressed == 7) {
            plugged = plugged == A26_DRIVING ? -1 : plugged + 1;
            a26cv_banner(plugged < 0 ? "  AUTO CONTROLS" : ctl_names[plugged]);
        } else if (pressed == 8) {
            a26_power();
            a26cv_start();
            a26cv_banner(a26_cart.type == A26_32IN1 ? "  THE CART'S NEXT GAME" : "  POWER OFF AND ON");
        } else if (pressed == 9) {
            a26cv_steady = !a26cv_steady;
            a26cv_banner(a26cv_steady ? "  FLICKER HELD STILL" : "  FLICKER AS IT IS");
        }
    }
    int32_t aim[2] = {-1, -1};                              // a pad's left stick: where the paddle is
    for (int n = 0; n < CVUSB_PAD_MAX; n++) {
        gamepad_t p;
        if (!cvusb_pad(n, &p)) continue;
        const int who = n;
        if (p.buttons & GP_PLUS) console |= A26_RESET;
        if (p.buttons & GP_MINUS) console |= A26_SELECT;
        stick[who] |= dirs_of(cvusb_pad_dirs(&p));
        if (p.buttons & (GP_SOUTH | GP_EAST | GP_WEST | GP_NORTH)) stick[who] |= A26_FIRE;
        if (ctl == A26_PADDLES && (p.lx > 300 || p.lx < -300)) aim[who] = (2048 - p.lx) * 16;
    }
    cvmouse_t m;
    if (cvusb_mouse(&m)) {
        turn[0] -= m.dx * 200;
        if (m.buttons) stick[0] |= A26_FIRE;
    }
    for (int k = 0; k < 2; k++) {
        // a paddle turns faster the longer the stick is held
        const int d = stick[k] & A26_LEFT ? 1 : stick[k] & A26_RIGHT ? -1 : 0;
        if (!d) speed[k] = 0;
        else if (speed[k] < 1400) speed[k] += 90;
        if (aim[k] >= 0) turn[k] = aim[k];
        else turn[k] += d * (200 + speed[k]);
        if (turn[k] < 0) turn[k] = 0;
        if (turn[k] > 0xffff) turn[k] = 0xffff;
        a26_in.paddle[k] = (uint8_t)(turn[k] >> 8);
        a26_in.paddle_fire[k] = stick[k] & A26_FIRE;
        // the driving controller: a step every 3 frames
        if (d && !wheel_wait[k]) {
            wheel[k] = (uint8_t)((wheel[k] - d) & 3);
            wheel_wait[k] = 3;
        } else if (wheel_wait[k]) {
            wheel_wait[k]--;
        }
        a26_in.wheel[k] = wheel[k];
        a26_in.joy[k] = stick[k];
        a26_in.ctl[k] = ctl;
    }
    a26_in.console = console;
}

// ---- the note: pictures a second, late lists, a frame's time, the speed -----------------
static void note_update(uint32_t pictures, uint32_t frames, uint32_t due, uint32_t us_sum) {
    static char note[80];
    const uint32_t us = frames ? us_sum / frames : 0;
    snprintf(note, sizeof note, "2600 %lu/s %luL %lu.%lums %lu%%", (unsigned long)pictures,
             (unsigned long)arc_late(&late, cvf_frames(), cvf_waiting()), (unsigned long)(us / 1000),
             (unsigned long)(us / 100 % 10), (unsigned long)due);
    note[32] = 0;
    cvf_note(note);
}

int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);
    cvd_start();
    cvf_note(NAME);
    cvin_init(&in);
    a26cv_init();
    a26cv_clear();
    a26cv_quiet(true);
    a26cv_text(2, C_LYELLOW, "  ATARI 2600");
    arc_late_start(&late, cvf_frames(), cvf_waiting());
    list_seen = cvf_frames() - 1;
    cvusb_start();
    feed();
    game_load();
    a26cv_start();
    a26_out = a26cv_px;
    a26_poll = feed;
    arc_late_start(&late, cvf_frames(), cvf_waiting());     // late lists from here: not the load's

    // Each TV frame is 262 lines' time, and a frame of the game takes what
    // it has: a PAL game's 312 lines come 50 times a second, as they should.
    int32_t credit = 0;
    uint32_t tv = cvf_frames();
    uint32_t sec_t = time_us_32(), sec_pictures = 0, sec_frames = 0, sec_lines = 0, sec_tv = tv, sec_us = 0;
    for (;;) {
        feed();
        const uint32_t now = cvf_frames();
        credit += (int32_t)(now - tv) * 262;
        tv = now;
        if (credit <= 0) continue;                          // ahead of the TV: wait for it
        if (credit > 262 * 4) credit = 262;                 // far behind: the game slows down instead
        controls();
        const uint32_t t0 = time_us_32();
        int lines = a26_frame();
        a26cv_frame();
        if (lines > 250 && lines < 275) lines = 262;        // (near enough: in step with the TV)
        if (lines < 100) lines = 100;
        credit -= lines;
        sec_lines += (uint32_t)lines;
        sec_us += time_us_32() - t0;
        sec_frames++;
        if (credit <= 262 && a26cv_want_picture()) {
            a26cv_picture();
            sec_pictures++;
        }
        if (time_us_32() - sec_t >= 1000000) {
            note_update(sec_pictures, sec_frames, sec_lines * 100 / ((cvf_frames() - sec_tv) * 262 + 1), sec_us);
            sec_t = time_us_32();
            sec_pictures = sec_frames = sec_lines = sec_us = 0;
            sec_tv = cvf_frames();
        }
    }
}

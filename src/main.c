// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// Atari 2600: plays Atari 2600 games (.a26 and .bin files) on the ColecoVision.
// Started with a game it plays it, and started by itself it shows its own
// browser of the games on the card (a26brow.c), with pictures it makes.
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
// Once 7 has been used, 7 held for a second goes on from the keypads too.
// Controller 2 and USB pad 2 are player 2. A pad's + is Reset, - is Select.
// 0 (a pad's Capture, or L and R together; P or F12) keeps the screen as the
// game's picture in the browser, and 3 held for a second (a pad's Home, or
// ZL and ZR held; Esc) goes there. In a keypad game, whose keys are all the
// game's, the stick does it: left for the picture, right held for the browser.
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "a26rate.h"
#include "a26.h"
#include "a26cv.h"
#include "a26drive.h"
#include "a26main.h"
#include "a26paddle.h"
#include "a26zip.h"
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
static bool worked;             // feed() made a list
static drive_t drive[2];        // Atari's driving controller, in either port

static void publish(void) {
    if (cvf_publish(list, len)) {
        pending = false;
        arc_late_published(&late);
    }
}

// Every pass of the loop, and a few times in each of the 2600's frames
// (a26_poll): a list for each TV frame, made as the frame starts.
void feed(void) {
    cvf_task(time_us_32());     // RESET, the power, the menu's combo (it doesn't return then)
    cvusb_task();
    if (pending) publish();
    if (!pending && cvf_frames() != list_seen) {
        list_seen = cvf_frames();
        worked = true;
        for (int k = 0; k < 2; k++) {       // (every TV frame, whatever the game takes)
            uint8_t joy, fire, key;
            (k ? cvf_input2 : cvf_input)(&joy, &fire, &key);
            drive_see(&drive[k], joy);
        }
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
uint8_t sector[512];
fs_t fs;
uint8_t *big;

static fs_file_t file;
static uint32_t rom_at;                     // the sector of the file that's next
static uint32_t rom_size, rom_end;          // the game's bytes, and where they end in the file
static uint8_t *to;
static bool zipped;                         // it's in a .zip, not unpacked yet
static zip_t zip;
static uint32_t playing;                    // the CRC of the game that's running

// the file system's sectors: the console gets its lists meanwhile
static bool card_read(uint32_t lba, uint8_t *to) {
    static uint8_t n;
    if ((++n & 3) == 0) feed();
    return cvsd_read(lba, to);
}
static bool card_write(uint32_t lba, const uint8_t *from) {
    feed();
    return cvsd_write(lba, from);
}

const char *rom_open(const fs_file_t *f) {
    file = *f;
    rom_at = 0;
    if (file.size < 98) return "THAT ISN'T A 2600 GAME";
    if (fs_open(&fs, &file) != FS_OK) return "THE FILE WON'T OPEN";
    rom_size = rom_end = (uint32_t)file.size;
    zipped = false;
    const uint32_t lba = fs_lba(&fs, 0);
    if (!lba || !card_read(lba, sector)) return "THE CARD DIDN'T READ";
    if (!memcmp(sector, "PK\3\4", 4)) {                     // a .zip, whatever its name
        if (!big) return "A ZIP NEEDS THE CART'S PSRAM";
        const int r = file.size > ZIP_MAX ? 0 : zip_find(&fs, sector, (uint32_t)file.size, &zip);
        if (r <= 0) return r ? "THE CARD DIDN'T READ" : "NO 2600 GAME IN THE ZIP";
        zipped = true;
        rom_size = zip.size;
        rom_at = zip.at / 512;
        rom_end = zip.at + zip.packed;
    }
    if (rom_size > A26_ROM_MAX) return "THE GAME IS TOO BIG";
    if (rom_size < 1024) return "THAT ISN'T A 2600 GAME";
    if (rom_size > ROM_RAM && !big) return "TOO BIG WITHOUT THE CART'S PSRAM";
    rom = rom_size > ROM_RAM ? big + BIG_ROM : rom_ram;
    to = zipped ? big + BIG_ZIP : rom;
    return NULL;
}
int rom_more(int sectors) {
    for (; sectors-- && rom_at * 512 < rom_end; rom_at++) {
        const uint32_t lba = fs_lba(&fs, rom_at), left = rom_end - rom_at * 512;
        if (!lba || !card_read(lba, sector)) return -1;
        memcpy(to + 512 * rom_at, sector, left < 512 ? left : 512);
    }
    if (rom_at * 512 < rom_end) return 1;
    if (zipped) {
        // (work: the cart's RAM, free till the game starts)
        if (!zip_unpack(&zip, to + zip.at, rom, work) || a26_crc32(rom, rom_size) != zip.crc) return -1;
        zipped = false;
    }
    return 0;
}
static bool store_is_open;
static bool pal60;                          // PAL colours at 60 Hz, by the file's name: it starts with set 3, and
                                            // what's kept in its flags is the set XOR 3 (0 is where a game starts)
const char *rom_start(uint32_t *crc) {
    *crc = a26_crc32(rom, rom_size);
    const char *const err = a26_load(rom, rom_size, work);
    if (!err) {
        const unsigned f = store_is_open ? st_flags(*crc) : 0;
        pal60 = false;
        for (const char *s = file.name; *s; s++) pal60 |= (s[0] & 0xdf) == 'P' && (s[1] & 0xdf) == 'A' && (s[2] & 0xdf) == 'L' && s[3] == '6' && s[4] == '0';
        a26cv_set_colours((int)(f / ST_TINT1 & 3) ^ (pal60 ? 3 : 0));
        a26cv_start();
        a26_out = a26cv_px;
    }
    return err;
}

static void on_exit_(void) { st_finish(); }
void store_open(void) {
    if (store_is_open || !big) return;
    store_is_open = true;
    st_open(&fs, big + BIG_STORE, time_us_32());
    cvf_on_exit(on_exit_);                  // (RESET as something is being written: it's finished first)
}
static bool mount(void) {
    if (!cvsd_card_in() || !(cvsd_resume() || cvsd_init()) || fs_mount(&fs, card_read) != FS_OK) return false;
    fs_set_writer(&fs, card_write);
    return true;
}

// reads the game and switches it on: false (and why, on the screen for a moment) if it can't run
static bool game_load(const fs_file_t *f) {
    char name[33];
    a26cv_quiet(true);
    a26cv_clear();
    a26cv_text(2, C_LYELLOW, "  ATARI 2600");
    snprintf(name, sizeof name, "  %.28s", f->name);
    a26cv_text(4, C_WHITE, name);
    a26cv_text(6, C_GRAY, "  LOADING");
    const char *err = rom_open(f);
    int r = 1;
    while (!err && (r = rom_more(8)) > 0) feed();
    if (!err && r < 0) err = "THE CARD DIDN'T READ";
    if (!err) err = rom_start(&playing);
    if (!err) return true;
    static char what[40], note[40];
    snprintf(what, sizeof what, "  %.30s", err);
    snprintf(note, sizeof note, "2600: %.26s", err);
    if (!big) stop(what, "", note);
    a26cv_text(6, C_GRAY, "");
    a26cv_text(10, C_LRED, what);
    cvf_note(note);
    for (const uint32_t t = cvf_frames(); cvf_frames() - t < 180;) feed();
    return false;
}

// ---- the controls -----------------------------------------------------------------------
cvin_t in;
a26keys_t kb = {.digit = -1};
static uint8_t switches = A26_COLOUR;       // both difficulties B, as most games' manuals start
static int plugged = -1;            // a26_ctl_t, or -1: what the game seems to read
static bool by_seven;               // 7 has changed it in this game: then 7 held a second goes on from the keypads too
#define SEVEN_CAME 255
static uint8_t seven;               // in a keypad game, frames 7 has been held. SEVEN_CAME: still down from the press that chose them
static paddle_t paddle[2];
static uint8_t mouse_mid;
// how far a mouse goes for a paddle's whole turn, in its counts (about 1000 to the inch, most of them)
static const struct { int32_t counts; const char *name; } mouse_speeds[] = {{2000, "  MOUSE: MEDIUM"}, {1000, "  MOUSE: FAST"}, {4000, "  MOUSE: SLOW"}};
// how far a step of the roller goes: of the paddle's 256, and in the driving
// controller's steps. A real Super Action Controller's makes very few of them
// (half a turn was about one)
static const struct { uint8_t paddle, wheel; const char *name; } roller_speeds[] = {{24, 2, "MEDIUM"}, {48, 4, "FAST"}, {12, 1, "SLOW"}};
static uint8_t roller_held;                 // frames one of its two other buttons has been held
static uint16_t rolled_to[2];               // the steps right and left, since the speed was last shown
// how far a step of Atari's driving controller goes, of the paddle's 256: it
// makes 16 a turn, so a turn is three quarters of the paddle's
static const uint8_t drive_speeds[] = {12, 24, 6};
static bool drive_told, stick_in;           // the message about it was shown. A pad's stick is pressed in
static uint8_t wheel[2], wheel_wait[2];
static int8_t wheel_owed[2];                // the roller's or the knob's steps the wheel hasn't made yet
static uint8_t rolled;                      // frames since a roller moved, back from 120

static const char *const ctl_names[] = {"  JOYSTICKS", "  PADDLES", "  KEYPADS", "  DRIVING CONTROLLERS"};

static uint8_t dirs_of(uint32_t d) {
    return (uint8_t)((d & GP_UP ? A26_UP : 0) | (d & GP_DOWN ? A26_DOWN : 0) | (d & GP_LEFT ? A26_LEFT : 0) | (d & GP_RIGHT ? A26_RIGHT : 0));
}
static uint16_t key_bit(int key) {      // the 2600's keypad: 123 456 789 *0#
    return key < 0 ? 0 : key == CVIN_STAR ? 1u << 9 : key == CVIN_HASH ? 1u << 11 : key == 0 ? 1u << 10 : (uint16_t)(1u << (key - 1));
}

// 7: the next of auto, joysticks, paddles, keypads and driving
static void next_plugged(void) {
    plugged = plugged == A26_DRIVING ? -1 : plugged + 1;
    by_seven = true;
    seven = SEVEN_CAME;                     // (this press isn't the game's)
    const bool keypad = (plugged >= 0 ? (a26_ctl_t)plugged : a26_guess_ctl()) == A26_KEYPAD;
    a26cv_banner(plugged < 0 ? keypad ? "  AUTO: HOLD 7 FOR NEXT" : "  AUTO CONTROLS" : keypad ? "  KEYPADS: HOLD 7 FOR NEXT" : ctl_names[plugged]);
}

void read_controls(void) {
    uint8_t joy, fire, lines;
    cvf_input(&joy, &fire, &lines);
    cvin_frame(&in, joy, fire, lines);
    a26keys_update(&kb);
    // (the keyboard's part goes in as the console's own controller's)
    in.console_held |= kb.held;
    if (in.console_key < 0) in.console_key = kb.digit;
    // (Atari's driving controller has no keypad: the one in port 2 does for it)
    if (in.console_key < 0 && drive[0].known && a26_in.ctl[0] != A26_KEYPAD) {
        cvf_input2(&joy, &fire, &lines);
        in.console_key = (int8_t)cvin_decode_key(lines);
    }
    cvin_update(&in);
}

// Keep this picture, and back to the browser: a press, and a key held for a second.
static bool photo_was;
// Flicker: as the game has it at 60 pictures a second. At 30 it would be
// slow, so it's held still there. Or keypad 9's choice, for every game.
static enum { FLICKER_AUTO, FLICKER_STILL, FLICKER_AS_IS } flicker;
static uint32_t back_since;
static bool back_on, back_told, shot_sent;
static void next_colours(void) {
    static const char *const names[] = {"  COLORS: AUTO", "  COLORS: SHIFTED ONE WAY", "  COLORS: SHIFTED THE OTHER WAY"};
    const int set = (a26cv_colour_set() + 1) & 3;
    const unsigned keep = (unsigned)(pal60 ? set ^ 3 : set) * ST_TINT1;
    a26cv_set_colours(set);
    a26cv_banner(set < 3 ? names[set] : a26cv_pal ? "  NTSC COLORS" : "  PAL COLORS");
    if (store_is_open) st_set_flags(playing, keep, (ST_TINT1 | ST_TINT2) & ~keep);
}
static bool leaving(bool photo, bool back) {
    if (photo && !photo_was) {
        store_open();
        pic_frame_t *const f = big ? shot_room() : NULL;
        if (!big || st_why || st_full) {
            a26cv_banner(st_full || st_why == ST_FULL ? "  NO ROOM ON THE CARD" : "  THE CARD CAN'T BE WRITTEN TO");
        } else if (f) {
            a26cv_steady = true;                            // (a still needs what's drawn in turns)
            pic_take(f);
            shot_begin(playing, true);
            shot_sent = true;
            a26cv_banner("  NEW PREVIEW PICTURE SET");
        }
    }
    photo_was = photo;
    if (shot_sent && !shot_busy()) {
        shot_sent = false;
        if (st_why || st_full) a26cv_banner("  THE PICTURE DIDN'T WRITE");
    }
    if (!back) {
        if (back_on && cvf_frames() - back_since < 30) next_colours();
        back_on = false;
        return false;
    }
    if (!back_on) {
        back_on = true;
        back_since = cvf_frames();
        back_told = false;
    }
    if (!back_told && cvf_frames() - back_since >= 30) {
        back_told = true;
        a26cv_banner(big ? "  HOLD IT FOR THE GAMES" : "  NO PSRAM, SO NO LIST OF GAMES");
    }
    return big && cvf_frames() - back_since >= 60;
}

// true: back to the browser
static bool controls(void) {
    uint8_t joy, fire, lines;
    read_controls();
    bool photo = kb.typed == 'p' || kb.typed == 'P' || kb.typed == KEY_F12, back = false;
    const a26_ctl_t ctl = plugged >= 0 ? (a26_ctl_t)plugged : a26_guess_ctl();
    const uint8_t h = in.held;
    uint8_t stick[2] = {(uint8_t)((h & CVIN_UP ? A26_UP : 0) | (h & CVIN_DOWN ? A26_DOWN : 0) | (h & CVIN_LEFT ? A26_LEFT : 0) |
                                  (h & CVIN_RIGHT ? A26_RIGHT : 0) | (h & (CVIN_FIRE_L | CVIN_FIRE_R) ? A26_FIRE : 0)), 0};
    uint8_t console = switches;
    const int pressed = cvin_key(&in);
    const uint8_t went_down = cvin_pressed(&in);            // (asked every frame, so none is left over for a later one)
    if (in.key != 7) seven = 0;
    // player 2 (low is pressed: bits 0-3 up, right, down, left)
    cvf_input2(&joy, &fire, &lines);
    const uint8_t j2 = (uint8_t)~joy, f2 = (uint8_t)~fire;
    stick[1] = (uint8_t)((j2 & 1 ? A26_UP : 0) | (j2 & 4 ? A26_DOWN : 0) | (j2 & 8 ? A26_LEFT : 0) | (j2 & 2 ? A26_RIGHT : 0) | (f2 & 3 ? A26_FIRE : 0));
    if (ctl == A26_KEYPAD) {
        a26_in.keypad[0] = seven == SEVEN_CAME ? 0 : key_bit(in.key);
        a26_in.keypad[1] = key_bit(cvin_decode_key(lines));
        if (h & CVIN_FIRE_L) console |= A26_RESET;
        if (h & CVIN_FIRE_R) console |= A26_SELECT;
        if (went_down & CVIN_UP) plugged = A26_STICK, a26cv_banner(ctl_names[A26_STICK]);
        photo |= h & CVIN_LEFT;
        back = h & CVIN_RIGHT;
        // 7 is the game's, unless it has been going through the types: then a second of it goes on
        if (in.key == 7 && by_seven && seven < 60 && ++seven == 60) next_plugged();
    } else {
        if (in.key == 1 || in.key == CVIN_HASH) console |= A26_RESET;
        if (in.key == 2 || in.key == CVIN_STAR) console |= A26_SELECT;
        photo |= in.key == 0;
        back = in.key == 3;
        if (pressed == 4) {
            switches ^= A26_COLOUR;
            a26cv_banner(switches & A26_COLOUR ? "  COLOR" : "  BLACK AND WHITE");
        } else if (pressed == 5) {
            switches ^= A26_DIFF0_A;
            a26cv_banner(switches & A26_DIFF0_A ? "  LEFT DIFFICULTY A" : "  LEFT DIFFICULTY B");
        } else if (pressed == 6) {
            switches ^= A26_DIFF1_A;
            a26cv_banner(switches & A26_DIFF1_A ? "  RIGHT DIFFICULTY A" : "  RIGHT DIFFICULTY B");
        } else if (pressed == 7) {
            next_plugged();
        } else if (pressed == 8) {
            a26_power();
            a26cv_start();
            a26cv_banner(a26_cart.type == A26_32IN1 ? "  THE CART'S NEXT GAME" : "  POWER OFF AND ON");
        } else if (pressed == 9) {
            flicker = a26cv_steady ? FLICKER_AS_IS : FLICKER_STILL;
            a26cv_steady = flicker == FLICKER_STILL;
            a26cv_banner(a26cv_steady ? "  FLICKER HELD STILL" : "  FLICKER AS IT IS");
        }
    }
    bool sticks_in = false;
    int lx[2] = {0, 0};                                     // a pad's left stick: where the paddle is
    int32_t dx = 0;                                         // the mouse, up to this very frame
    for (int n = 0; n < CVUSB_PAD_MAX; n++) {
        gamepad_t p;
        if (!cvusb_pad(n, &p)) continue;
        const int who = n;
        photo |= (p.buttons & GP_CAPTURE) || (p.buttons & (GP_L | GP_R)) == (GP_L | GP_R);
        back |= (p.buttons & GP_HOME) || (p.buttons & (GP_ZL | GP_ZR)) == (GP_ZL | GP_ZR);
        if (p.buttons & GP_PLUS) console |= A26_RESET;
        if (p.buttons & GP_MINUS) console |= A26_SELECT;
        stick[who] |= dirs_of(cvusb_pad_dirs(&p));
        if (p.buttons & (GP_SOUTH | GP_EAST | GP_WEST | GP_NORTH)) stick[who] |= A26_FIRE;
        lx[who] = p.lx;
        sticks_in |= p.buttons & (GP_LSTICK | GP_RSTICK);
    }
    // Atari's driving controller, in a game for paddles or for it: M and a pad's stick pressed in are its speed then
    const bool dials = ctl == A26_PADDLES || ctl == A26_DRIVING;
    const bool driven = dials && (drive[0].known || drive[1].known);
    const bool m_key = kb.typed == 'm' || kb.typed == 'M';
    bool drive_key = driven && (m_key || (sticks_in && !stick_in)), mouse_key = m_key && !driven;
    stick_in = sticks_in;
    cvmouse_t m;
    if (cvusb_mouse(&m)) {
        dx = m.dx;
        if (m.buttons & 3) stick[0] |= A26_FIRE;
        mouse_key |= m.buttons & ~mouse_mid & 4;
        mouse_mid = m.buttons;
    } else {
        mouse_mid = 0;
    }
    if (mouse_key) {
        st_set.mouse = (uint8_t)((st_set.mouse + 1) % 3);
        a26cv_banner(mouse_speeds[st_set.mouse].name);
        if (store_is_open) st_changed();
    }
    // a Super Action Controller's roller, or the steering wheel: counted only
    // for the games that have a use for it
    cvf_dials_on(dials);
    // its two other buttons (4 and 8 on the keypad's lines, which no key is), held half a second: the roller's speed
    uint8_t j1, f1, lines1;
    cvf_input(&j1, &f1, &lines1);
    const uint8_t l1 = lines1 & 15, l2 = lines & 15;
    if (!dials || (l1 != 4 && l1 != 8 && l2 != 4 && l2 != 8)) {
        roller_held = 0;
    } else if (roller_held < 30 && ++roller_held == 30 && driven) {
        drive_key = true;
    } else if (roller_held == 30 && !driven) {
        roller_held = 31;                                   // (once)
        static char str[40];
        st_set.roller = (uint8_t)((st_set.roller + 1) % 3);
        snprintf(str, sizeof str, "  ROLLER: %s  R%u L%u", roller_speeds[st_set.roller].name, rolled_to[0] % 1000u, rolled_to[1] % 1000u);
        rolled_to[0] = rolled_to[1] = 0;
        a26cv_banner(str);
        if (store_is_open) st_changed();
    }
    if (drive_key) {
        st_set.drive = (uint8_t)((st_set.drive + 1) % 3);
        if (store_is_open) st_changed();
    }
    if (drive_key || (driven && !drive_told)) {
        static char str[40];
        snprintf(str, sizeof str, "  DRIVING CONTROLLER: %s", ctl == A26_PADDLES ? roller_speeds[st_set.drive].name : "FOUND");
        a26cv_banner(str);
    }
    drive_told = driven;
    if (rolled) rolled--;
    for (int k = 0; k < 2; k++) {
        const int turn = cvf_dial(k);
        if (turn && dials) {
            rolled = 120;
            rolled_to[turn < 0] = (uint16_t)(rolled_to[turn < 0] + (turn < 0 ? -turn : turn));
            const int to = wheel_owed[k] + turn * roller_speeds[st_set.roller].wheel;
            if (ctl == A26_PADDLES) paddle_roller(&paddle[k], turn, roller_speeds[st_set.roller].paddle);
            else wheel_owed[k] = (int8_t)(to > 12 ? 12 : to < -12 ? -12 : to);
        }
        const int knob = drive_steps(&drive[k]);
        if (knob && ctl == A26_PADDLES) paddle_roller(&paddle[k], knob, drive_speeds[st_set.drive]);
        else if (knob && ctl == A26_DRIVING) wheel_owed[k] = (int8_t)(wheel_owed[k] + (wheel_owed[k] < 12 && wheel_owed[k] > -12 ? knob : 0));
    }
    arc_dials_t = rolled ? CVF_DIALS_T : 0;
    for (int k = 0; k < 2; k++) {
        const int d = stick[k] & A26_LEFT ? 1 : stick[k] & A26_RIGHT ? -1 : 0;
        if (ctl == A26_PADDLES) {
            const int n = a26_paddle_of(k);
            const a26_pot_t *const s = &a26_pot[n];
            paddle_reads(&paddle[k], s->first, s->last, s->empty, s->full);
            const uint16_t at = paddle_frame(&paddle[k], lx[k] > 300 || lx[k] < -300 ? 0 : d, lx[k], k ? 0 : dx, mouse_speeds[st_set.mouse].counts);
            a26_in.paddle[n] = (uint8_t)(at >> 8);
            a26_in.paddle_fine[n] = (uint8_t)at;
            a26_in.paddle_fire[n] = stick[k] & A26_FIRE;
        }
        // the driving controller: a step every 3 frames
        if (d && !wheel_wait[k]) {
            wheel[k] = (uint8_t)((wheel[k] - d) & 3);
            wheel_wait[k] = 3;
        } else if (wheel_wait[k]) {
            wheel_wait[k]--;
        }
        if (wheel_owed[k]) {                                // (a step a frame: the game sees each)
            const int one = wheel_owed[k] > 0 ? 1 : -1;
            wheel[k] = (uint8_t)((wheel[k] + one) & 3);
            wheel_owed[k] = (int8_t)(wheel_owed[k] - one);
        }
        a26_in.wheel[k] = wheel[k];
        a26_in.joy[k] = stick[k];
        a26_in.ctl[k] = ctl;
    }
    a26_in.console = console;
    if (!leaving(photo, back) && kb.typed != KEY_ESC) return false;
    cvf_dials_on(false);
    arc_dials_t = 0;
    return true;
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

static a26_rate_t rate;                 // 60 pictures a second, or 30 (a26rate.h)

// a TV frame's time in the 2600's lines
#define TV_LINES 262

// the game, until the player goes back to the browser
static void play(void) {
    switches = A26_COLOUR;
    plugged = -1;
    by_seven = drive_told = false;
    seven = 0;
    for (int k = 0; k < 2; k++) drive_steps(&drive[k]);     // (turned in the list of games: not this one's)
    cvin_pressed(&in);
    cvin_key(&in);
    memset(&a26_in, 0, sizeof a26_in);
    paddle_start(&paddle[0]);
    paddle_start(&paddle[1]);
    a26_in.paddle[2] = a26_in.paddle[3] = 128;              // (games for four: nobody turns these)
    back_on = false;
    arc_late_start(&late, cvf_frames(), cvf_waiting());     // late lists from here: not the load's

    // Each TV frame is 262 lines' time, and a frame of the game takes what
    // it has: a PAL game's 312 lines come 50 times a second, as they should.
    int32_t credit = 0;
    uint32_t tv = cvf_frames();
    a26_rate_start(&rate, cvf_frames(), time_us_32());
    uint32_t sec_t = time_us_32(), sec_pictures = 0, sec_frames = 0, sec_lines = 0, sec_tv = tv, sec_us = 0;
    for (;;) {
        const uint32_t w = time_us_32();
        worked = false;
        feed();
        const uint32_t now = cvf_frames();
        credit += (int32_t)(now - tv) * TV_LINES;
        tv = now;
        if (credit <= 0) {                                  // ahead of the TV: wait for it
            if (!worked) rate.idle += time_us_32() - w;
            continue;
        }
        if (credit > TV_LINES * 2 && rate.behind < 255) rate.behind++;
        a26_rate_step(&rate, cvf_frames(), time_us_32());
        if (credit > TV_LINES * 4) credit = TV_LINES;       // far behind: the game slows down instead
        const bool left = controls();
        // (always still in the browser)
        a26cv_steady = left || (flicker == FLICKER_AUTO ? rate.every != 1 : flicker == FLICKER_STILL);
        if (left) return;
        const uint32_t t0 = time_us_32();
        int lines = a26_frame();
        a26cv_frame();
        if (lines > 250 && lines < 275) lines = TV_LINES;   // (near enough: in step with the TV)
        if (lines < 100) lines = 100;
        credit -= lines;
        sec_lines += (uint32_t)lines;
        sec_us += time_us_32() - t0;
        sec_frames++;
        // (something on its way to the card: every 2nd frame is for that)
        a26cv_every = store_is_open && (shot_busy() || st_busy()) ? A26CV_EVERY : rate.every;
        if (credit <= TV_LINES && a26cv_want_picture()) {
            const uint32_t t1 = time_us_32();
            a26cv_picture();
            rate.pic += time_us_32() - t1;
            rate.pics++;
            sec_pictures++;
        } else if (store_is_open) {
            shot_step();                                    // (a picture on its way to the card)
        }
        if (time_us_32() - sec_t >= 1000000) {
            note_update(sec_pictures, sec_frames, sec_lines * 100 / ((cvf_frames() - sec_tv) * TV_LINES + 1), sec_us);
            sec_t = time_us_32();
            sec_pictures = sec_frames = sec_lines = sec_us = 0;
            sec_tv = cvf_frames();
        }
    }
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
    if (cvpsram_init()) big = CVPSRAM_CACHED;
    if (!mount()) stop("  THE CARD DOESN'T READ", "", NAME ": can't read the card");
    a26_poll = feed;

    const cvl_t *const b = cvf_launch();
    bool go = false;
    if (b && b->path[0]) {                                  // a game picked in the menu
        fs_file_t f;
        store_open();                                       // (its colors, and the mouse's speed)
        cvsd_launched_file(b, &f);
        go = game_load(&f);
    } else if (!big) {
        stop("  PICK A GAME IN THE MENU", "  (THE LIST NEEDS THE PSRAM)", NAME ": pick a game");
    }
    for (;;) {
        if (go) play();
        cvf_note(NAME);
        const lib_game_t *const g = browser(playing);
        if (!g) stop("  PUT YOUR GAMES ON THE CARD", "  IN THE FOLDER ATARI 2600", NAME ": no games in /Atari 2600");
        fs_file_t f;
        lib_file(g, &f);
        playing = g->crc;                                   // (the browser comes back to it whatever happens)
        go = game_load(&f);
    }
}

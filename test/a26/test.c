// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// test/a26/test.c -- the 2600 checked with no games: every official
// instruction's cycles, decimal sums, each kind of cart told apart and
// switched, and our own small program (mkrom.py) through the picture and
// the sound. test/a26/run.sh builds and runs it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a26cv.h"

static uint8_t rom[A26_ROM_MAX], work[A26_WORK];
static uint8_t __attribute__((aligned(4))) px[A26_W * A26_ROWS];
static int bad;
#define CHECK(ok, ...) do { if (!(ok)) { bad++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

// ---- the instructions -------------------------------------------------------------------
static uint32_t mark[4];
static uint8_t mark_v[4];
static int marks;
static void tap(unsigned r, unsigned v, uint32_t cyc) {
    if (r == 0x3f && marks < 4) mark[marks] = cyc, mark_v[marks++] = (uint8_t)v;
}
// the program at $F000 between two STA $3F: the cycles it took
static int cycles_of(const uint8_t *code, int n) {
    memset(rom, 0xea, 4096);
    uint8_t *p = rom;
    *p++ = 0x85, *p++ = 0x3f;
    memcpy(p, code, (size_t)n);
    p += n;
    *p++ = 0x85, *p++ = 0x3f;
    *p++ = 0x85, *p++ = 0x02;                               // the lines go by
    *p++ = 0x4c, *p = (uint8_t)(p - rom - 1), p++, *p++ = 0xf0;
    rom[0xffc] = 0, rom[0xffd] = 0xf0;
    marks = 0;
    a26_load(rom, 4096, work);
    a26_out = NULL;
    a26_frame();
    return marks < 2 ? -1 : (int)(mark[1] - mark[0]) - 3;
}

static void instructions(void) {
    // (0: not an official one, or one that goes elsewhere. A branch: with N, V and C clear and Z set)
    static const uint8_t t[256] = {
        0, 6, 0, 0, 0, 3, 5, 0, 3, 2, 2, 0, 0, 4, 6, 0,  3, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
        0, 6, 0, 0, 3, 3, 5, 0, 4, 2, 2, 0, 4, 4, 6, 0,  2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
        0, 6, 0, 0, 0, 3, 5, 0, 3, 2, 2, 0, 0, 4, 6, 0,  3, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
        0, 6, 0, 0, 0, 3, 5, 0, 4, 2, 2, 0, 0, 4, 6, 0,  2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
        0, 6, 0, 0, 3, 3, 3, 0, 2, 0, 2, 0, 4, 4, 4, 0,  3, 6, 0, 0, 4, 4, 4, 0, 2, 5, 0, 0, 0, 5, 0, 0,
        2, 6, 2, 0, 3, 3, 3, 0, 2, 2, 2, 0, 4, 4, 4, 0,  2, 5, 0, 0, 4, 4, 4, 0, 2, 4, 2, 0, 4, 4, 4, 0,
        2, 6, 0, 0, 3, 3, 5, 0, 2, 2, 2, 0, 4, 4, 6, 0,  2, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0,
        2, 6, 0, 0, 3, 3, 5, 0, 2, 2, 2, 0, 4, 4, 6, 0,  3, 5, 0, 0, 0, 4, 6, 0, 2, 4, 0, 0, 0, 4, 7, 0};
    int tried = 0;
    a26_tia_tap = tap;
    for (int op = 0; op < 256; op++) {
        if (!t[op] || op == 0x9a) continue;
        const bool abs3 = (op & 0x0c) == 0x0c || (op & 0x1f) == 0x19, one = (op & 0x0f) == 0x08 || (op & 0x0f) == 0x0a;
        // LDA #0 (Z set, N clear), then the instruction on $90, or $F190: no page crossed. Branches go to the next one
        uint8_t code[8] = {0xa9, 0, (uint8_t)op, 0x90, 0xf1};
        int n = one ? 3 : abs3 ? 5 : 4;
        if ((op & 0x1f) == 0x10) code[3] = 0;
        if (op == 0x20 || op == 0x4c || op == 0x6c) continue;
        const int got = cycles_of(code, n) - 2;
        CHECK(got == t[op], "$%02X took %d cycles, not %d", op, got, t[op]);
        tried++;
    }
    CHECK(tried > 140, "only %d instructions tried", tried);
    // a page crossed: a cycle more to read, none to write
    const uint8_t rd[] = {0xa2, 0xff, 0xbd, 0x90, 0xf1}, wr[] = {0xa2, 0xff, 0x9d, 0x90, 0xf1};
    CHECK(cycles_of(rd, 5) == 7, "LDA abs,X over a page");
    CHECK(cycles_of(wr, 5) == 7, "STA abs,X over a page");
    // decimal sums: every pair of two-digit numbers
    int wrong = 0;
    for (int a = 0; a < 100; a += 7)
        for (int b = 0; b < 100; b++)
            for (int sub = 0; sub < 2; sub++) {
                const uint8_t code[] = {0xf8, (uint8_t)(sub ? 0x38 : 0x18), 0xa9, (uint8_t)(a / 10 << 4 | a % 10), (uint8_t)(sub ? 0xe9 : 0x69),
                                        (uint8_t)(b / 10 << 4 | b % 10)};
                cycles_of(code, sizeof code);
                const int want = sub ? (a - b + 100) % 100 : (a + b) % 100;
                wrong += mark_v[1] != (want / 10 << 4 | want % 10);
            }
    CHECK(!wrong, "%d decimal sums wrong", wrong);
    a26_tia_tap = NULL;
}

// ---- the carts --------------------------------------------------------------------------
// each 1 KB of the ROM filled with its own number, but for the signature
static void blank_rom(uint32_t n, uint32_t piece) {
    for (uint32_t i = 0; i < n; i++) rom[i] = (uint8_t)(0x40 + i / piece);
    for (uint32_t i = 0x1000; i <= n; i += 0x1000) rom[i - 4] = 0, rom[i - 3] = 0xf0;
}
static uint8_t peek(uint16_t a) {                           // as the 6507 reads
    const uint8_t *const pg = a26_map[(a >> 7) & 63];
    const uint8_t v = pg ? pg[a & 127] : a & 0x1000 ? a26_cart_read(a & 0xfff) : a26_ram[a & 127];
    if (a26_snoop) a26_snoop(a, v);
    return v;
}
static void poke(uint16_t a, uint8_t v) {
    a26_bus = v;
    if (a & 0x1000) a26_cart_write(a & 0xfff, v);
    else if (a < 0x40 && a26_low_write) a26_low_write(a, v);
    if (a26_snoop) a26_snoop(a, v);
}
static void is(const char *what, uint32_t n, a26_type_t type, bool sc) {
    const char *const e = a26_load(rom, n, work);
    CHECK(!e, "%s: %s", what, e ? e : "");
    CHECK(a26_cart.type == type && a26_cart.sc == sc, "%s: told as %s%s", what, a26_type_names[a26_cart.type], a26_cart.sc ? "SC" : "");
}

static void carts(void) {
    blank_rom(0x2000, 0x1000);
    rom[0x10] = 1;                                          // (not the same 4 KB twice, no Superchip)
    is("F8", 0x2000, A26_F8, false);
    peek(0x1ff8); CHECK(peek(0x1200) == 0x40, "F8 bank 0");
    peek(0x1ff9); CHECK(peek(0x1200) == 0x41, "F8 bank 1");
    rom[0x10] = 0x40;
    is("F8SC", 0x2000, A26_F8, true);
    poke(0x1005, 0x5a); CHECK(peek(0x1085) == 0x5a, "the Superchip's RAM");
    blank_rom(0x4000, 0x1000);
    rom[0x10] = 1;
    is("F6", 0x4000, A26_F6, false);
    for (int k = 0; k < 4; k++) { poke((uint16_t)(0x1ff6 + k), 0); CHECK(peek(0x1200) == 0x40 + k, "F6 bank %d", k); }
    blank_rom(0x8000, 0x1000);
    rom[0x10] = 1;
    is("F4", 0x8000, A26_F4, false);
    for (int k = 0; k < 8; k++) { peek((uint16_t)(0x1ff4 + k)); CHECK(peek(0x1200) == 0x40 + k, "F4 bank %d", k); }
    blank_rom(0x3000, 0x1000);
    is("FA", 0x3000, A26_FA, false);
    peek(0x1ff9); CHECK(peek(0x1300) == 0x41, "FA bank 1");
    poke(0x1012, 0x77); CHECK(peek(0x1112) == 0x77, "the FA's RAM");
    blank_rom(0x2000, 0x400);
    memcpy(rom + 0x300, "\x8d\xe0\x1f", 3);
    rom[0x10] = 1;
    is("E0", 0x2000, A26_E0, false);
    peek(0x1fe3); peek(0x1fed); peek(0x1ff1);
    CHECK(peek(0x1200) == 0x43 && peek(0x1600) == 0x45 && peek(0x1a00) == 0x41 && peek(0x1d00) == 0x47, "E0's four pieces");
    blank_rom(0x4000, 0x800);
    memcpy(rom + 0x300, "\xad\xe5\xff", 3);
    rom[0x10] = 1;
    is("E7", 0x4000, A26_E7, false);
    peek(0x1fe5); CHECK(peek(0x1200) == 0x45 && peek(0x1b00) == 0x47, "E7 bank 5");
    peek(0x1fe7); poke(0x1022, 0x33); CHECK(peek(0x1422) == 0x33, "the E7's 1 KB");
    peek(0x1fea); poke(0x1804, 0x21); peek(0x1fe8); poke(0x1804, 0x22); peek(0x1fea); CHECK(peek(0x1904) == 0x21, "the E7's 256 bytes");
    blank_rom(0x2000, 0x800);
    memcpy(rom + 0x300, "\x85\x3f\xea\x85\x3f", 5);
    rom[0x10] = 1;
    is("3F", 0x2000, A26_3F, false);
    poke(0x3f, 2); CHECK(peek(0x1200) == 0x42 && peek(0x1a00) == 0x43, "3F bank 2");
    blank_rom(0x2000, 0x1000);
    memcpy(rom + 0x300, "\x20\x00\xd0\xc6\xc5", 5);
    rom[0x10] = 1;
    is("FE", 0x2000, A26_FE, false);
    // a program there: JSR $D100 with the stack at $FF, whose code says so and goes back
    memcpy(rom, "\xa2\xff\x9a\x20\x00\xd1\xa9\x11\x85\x91\x85\x02\x4c\x0a\xf0", 15);
    memcpy(rom + 0x1100, "\xa9\x22\x85\x90\x60", 5);
    memset(rom + 0x100, 0, 5);
    rom[0xffc] = 0, rom[0xffd] = 0xf0;
    is("FE", 0x2000, A26_FE, false);
    a26_frame();
    CHECK(a26_ram[0x10] == 0x22 && a26_ram[0x11] == 0x11, "FE's banks: %02X %02X", a26_ram[0x10], a26_ram[0x11]);
    blank_rom(0x2000, 0x1000);
    memcpy(rom + 0x300, "\x8d\x40\x02", 3);
    rom[0x10] = 1;
    is("UA", 0x2000, A26_UA, false);
    peek(0x240); CHECK(peek(0x1200) == 0x41, "UA bank 1");
    peek(0x220); CHECK(peek(0x1200) == 0x40, "UA bank 0");
    blank_rom(0x800, 0x400);
    memcpy(rom + 0x300, "\x9d\xff\xf3", 3);
    is("CV", 0x800, A26_CV, false);
    poke(0x1405, 0x99); CHECK(peek(0x1005) == 0x99, "the CV's RAM");
    blank_rom(0x10000, 0x1000);
    memcpy(rom + 0x300, "\xad\xf0\xff", 3);
    is("F0", 0x10000, A26_F0, false);
    const int b0 = peek(0x1200);
    peek(0x1ff0); CHECK(peek(0x1200) != b0, "F0's next bank");
    blank_rom(0x2900, 0x1000);
    is("DPC", 10495, A26_DPC, false);
    blank_rom(0x8000, 0x1000);
    memcpy(rom + 0x300, "DPC+DPC+", 8);
    CHECK(a26_load(rom, 0x8000, work) != NULL, "DPC+ isn't said to need its ARM");
    CHECK(a26_load(rom, 100000, work) != NULL, "an odd size runs");
    CHECK(a26_crc32((const uint8_t *)"123456789", 9) == 0xcbf43926u, "the CRC-32");

    // a Supercharger's tape: our boot puts it in RAM and starts it where its header says
    memset(rom, 0xea, 8448);
    const uint8_t prog[] = {0xa9, 0x5c, 0x85, 0x90, 0x85, 0x02, 0x4c, 0x04, 0xf0};      // LDA #$5C STA $90, then WSYNCs
    memcpy(rom, prog, sizeof prog);
    memset(rom + 0x2000, 0, 256);
    rom[0x2000] = 0x00; rom[0x2001] = 0xf0; rom[0x2002] = 0x0d; rom[0x2003] = 24;       // $F000, banks 0 and 2
    for (int k = 0; k < 24; k++) rom[0x2010 + k] = (uint8_t)(k % 8 << 2 | k / 8);
    is("Supercharger", 8448, A26_AR, false);
    for (int f = 0; f < 4; f++) a26_frame();
    CHECK(a26_ram[0x10] == 0x5c, "the tape's program didn't start ($90 is %02X)", a26_ram[0x10]);
}

// ---- our own program, through the picture and the sound -----------------------------------
static uint8_t shot[ARC_W * ARC_H], list[4096];

static void run(int n) {
    for (int k = 0; k < n; k++) {
        a26cv_list(list);
        a26_frame();
        a26cv_frame();
        if (a26cv_want_picture()) a26cv_picture();
    }
    for (int k = 0; k < 40; k++) a26cv_list(list);
    arc_screen_shown(&a26cv_screen, shot);
}
static int sprites(int *x) {                                // the runs of other colours on the sprites' row
    const uint8_t *const r = shot + 100 * ARC_W;
    int n = 0;
    for (int k = 40; k < 220; k++)
        if (r[k] != r[30] && r[k - 1] == r[30]) {
            if (!n++) *x = k;
        }
    return n;
}

static bool start(const char *path) {
    FILE *const f = fopen(path, "rb");
    if (!f || fread(rom, 1, 4096, f) != 4096) {
        CHECK(false, "%s", path);
        return false;
    }
    fclose(f);
    CHECK(!a26_load(rom, 4096, work), "it doesn't load");
    memset(&a26_in, 0, sizeof a26_in);
    a26_in.console = A26_COLOUR;
    a26cv_init();
    a26cv_start();
    a26_out = a26cv_px;
    return true;
}
// every colour on every background, as the console shows them
static uint32_t colour_map(void) {
    uint32_t h = 0;
    for (unsigned b = 0; b < 128; b++)
        for (unsigned c = 0; c < 128; c++) h = h * 31 + a26cv_colour(c, b);
    return h;
}
// the player picks the other standard's colours: they change, the speed doesn't
static void other_colours(const char *path, bool pal) {
    static uint32_t own[2], other[2];
    if (!start(path)) return;
    run(60);
    a26cv_set_colours(3);
    other[pal] = colour_map();
    run(30);
    CHECK(a26_lines == (pal ? 312 : 262) && a26cv_pal == pal, "the other colours changed the lines (%d)", a26_lines);
    a26cv_set_colours(0);
    own[pal] = colour_map();
    CHECK(own[pal] != other[pal], "NTSC and PAL colours are the same");
    if (pal) CHECK(own[0] == other[1] && own[1] == other[0], "a game's other colours aren't the other standard's");
}

static void program(const char *path, bool pal) {
    if (!start(path)) return;
    int x0 = 0, x1 = 0;
    run(60);
    CHECK(a26_lines == (pal ? 312 : 262), "%d lines", a26_lines);
    CHECK(a26cv_pal == pal, "PAL told wrong");
    CHECK(sprites(&x0) == 2, "%d sprites shown, not the 2 that take turns", sprites(&x0));
    run(3);                                                 // (an odd count: the other turn)
    CHECK(sprites(&x0) == 2, "%d sprites shown in the other turn", sprites(&x0));
    a26cv_steady = false;
    run(2);
    CHECK(sprites(&x1) == 1, "%d sprites with the flicker left as it is", sprites(&x1));
    a26cv_steady = true;
    a26_in.joy[0] = A26_LEFT;
    run(20);
    a26_in.joy[0] = 0;
    run(12);
    CHECK(sprites(&x1) == 2 && x1 < x0 - 20 && x1 > x0 - 48, "20 frames left: from %d to %d", x0, x1);
    CHECK(a26_guess_ctl() == A26_STICK, "its stick is told as something else");
    // fire: AUDC 4, AUDF 17: 31,399.5 / 2 / 18 = 872 Hz, N 128 on the first tone
    a26_in.joy[0] = A26_FIRE;
    run(2);
    const size_t n = a26cv_list(list);
    bool found = false;
    for (size_t k = 0; k + 3 < n && k < 40; k++) found |= list[k] == 0x80 && list[k + 1] == 0x08 && list[k + 2] != 0x9f;
    CHECK(found, "no 872 Hz tone");
}

// two greys side by side with no sprite between them, one colour on the console
// at first: they part after a second, once, and the other colour sets part them too
static void greys(void) {
    static const uint8_t code[] = {
        0x78, 0xd8, 0xa2, 0xff, 0x9a, 0x86, 0x0e, 0x86, 0x0f,                       // PF1, PF2 on
        0xa9, 0x02, 0x85, 0x00, 0x85, 0x02, 0x85, 0x02, 0x85, 0x02, 0xa9, 0x00, 0x85, 0x00,
        0xa9, 0x00, 0xa2, 39, 0x20, 0x40, 0xf0, 0xa9, 0x08, 0xa2, 120, 0x20, 0x40, 0xf0,   // a colour, and its lines
        0xa9, 0x0a, 0xa2, 60, 0x20, 0x40, 0xf0, 0xa9, 0x94, 0xa2, 40, 0x20, 0x40, 0xf0, 0x4c, 0x09, 0xf0};
    static const uint8_t lines[] = {0x85, 0x08, 0x85, 0x02, 0xca, 0xd0, 0xfb, 0x60};       // $F040
    for (int set = 0; set < 3; set++) {
        memset(rom, 0xea, 4096);
        memcpy(rom, code, sizeof code);
        memcpy(rom + 0x40, lines, sizeof lines);
        rom[0xffc] = 0, rom[0xffd] = 0xf0;
        a26_load(rom, 4096, work);
        a26cv_init();
        a26cv_start();
        a26_out = a26cv_px;
        a26cv_set_colours(set);
        run(40);
        CHECK(a26_lines == 262, "the greys' program has %d lines", a26_lines);
        const uint8_t dark = a26cv_colour(4, 0);
        if (!set) CHECK(a26cv_colour(5, 0) == dark, "the greys differ from the start");
        run(260);
        CHECK(a26cv_colour(5, 0) == 15 && a26cv_colour(4, 0) == (set == 2 ? 15 : dark), "set %d: greys %d %d", set, a26cv_colour(4, 0), a26cv_colour(5, 0));
        CHECK(set != 2 || a26cv_colour(3, 0) != 15, "set 2: $06 is white too");
        const uint32_t was = colour_map();
        run(1500);
        CHECK(colour_map() == was, "the colours went on changing");
    }
    a26cv_set_colours(0);
}

// HMOVE as the line ends (its write on cycle 73): the counts run in the next
// line's blank but the blank isn't longer, so 0 is 8 pixels to the left and
// no line gets the black at its left
static void late_hmove(void) {
    static uint8_t p[A26_W * A26_ROWS];
    for (int hm = 0; hm < 16; hm += 7) {
        const uint8_t a[] = {
            0x78, 0xd8, 0xa2, 0xff, 0x9a, 0xa9, 0x0e, 0x85, 0x06, 0xa9, 0x80, 0x85, 0x1b,
            0xa9, 2, 0x85, 0, 0x85, 2, 0x85, 2, 0x85, 2, 0xa9, 0, 0x85, 0, 0x85, 1, 0x85, 0x20, 0x85, 0x09, 0x85, 2};
        const uint8_t b[] = {0x85, 0x10, 0xa2, 60, 0x85, 2, 0xca, 0xd0, 0xfb, 0xa9, (uint8_t)(hm << 4), 0x85, 0x20, 0xa9, 0x44, 0x85, 0x09, 0xa2, 6};
        const uint8_t c[] = {0x85, 0x2a, 0xca, 0xf0, 3, 0x4c, 0, 0xf1, 0xa9, 0, 0x85, 0x20, 0xa2, 180, 0x85, 2, 0xca, 0xd0, 0xfb, 0x4c, 13, 0xf0};
        memset(rom, 0xea, 4096);
        memcpy(rom, a, sizeof a);
        memcpy(rom + sizeof a + 26, b, sizeof b);
        const int at = sizeof a + 26 + sizeof b;
        rom[at] = 0x4c, rom[at + 1] = 0, rom[at + 2] = 0xf1;
        rom[0x100] = 0x85, rom[0x101] = 2, rom[0x102] = 0x24, rom[0x103] = 0x80;       // WSYNC, 3 cycles, then NOPs to cycle 71
        memcpy(rom + 0x104 + 34, c, sizeof c);
        rom[0xffc] = 0, rom[0xffd] = 0xf0;
        a26_load(rom, 4096, work);
        a26_out = p;
        run(10);
        int moves = 0, was = -1;
        for (int y = 0; y < A26_ROWS; y++) {
            const uint8_t *const r = p + y * A26_W;
            if ((r[159] & 0x7f) != 0x44 >> 1 && (r[80] & 0x7f) != 0x44 >> 1) continue;
            int x = 0;
            while (x < 160 && (r[x] & 0x7f) != 0x0e >> 1) x++;
            CHECK((r[0] & 0x7f) == 0x44 >> 1 || !x, "HMOVE at the line's end: black at the left");
            moves += was >= 0 && x != was && (was - x + 160) % 160 == 8 + (hm < 8 ? hm : hm - 16);
            was = x;
        }
        CHECK(moves >= 4 && moves <= 6, "HMOVE at the line's end with %d: %d moves", hm, moves);
    }
}

int main(int argc, char **argv) {
    a26_out = px;
    instructions();
    carts();
    if (argc > 2) {
        program(argv[1], false);
        program(argv[2], true);
        other_colours(argv[1], false);
        other_colours(argv[2], true);
    }
    late_hmove();
    greys();
    printf(bad ? "%d FAILED\n" : "the 2600: all right\n", bad);
    return bad != 0;
}

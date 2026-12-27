// SPDX-License-Identifier: MIT AND BSD-3-Clause
// Copyright (c) 2014-2020 Christian Speckner and contributors (6502.ts)
// Copyright (c) 2026 Parrot Cart contributors
//
// a26tia.c -- the TIA. What each of its objects does on each colour clock
// (the counters, their decodes, the late NUSIZ and RESxx cases, HMOVE's
// clocks and the starfield) is 6502.ts's TIA core (MIT, LICENSE-6502TS).
// How it's run is new: an object catches up only when the game writes to
// it or reads a collision, a copy or a gap at a time instead of a clock at
// a time, into a line's 160 bits. A line's colours are made from those
// bits when the line is over, or a colour changes in the middle of it.
#include <string.h>

#include "a26.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define HOT __attribute__((section(".time_critical.a26tia")))
#else
#define HOT
#endif
#define UNLIKELY(x) __builtin_expect(!!(x), 0)

uint8_t *a26_out;
#ifdef A26_LIKE_MAME
#define NO_VSYNC (A26_LINES + 8)          // (so that the frames compared are the same ones)
#else
#define NO_VSYNC (A26_LINES + 80)         // some games draw 336 lines
#endif
uint8_t a26_line_bk[A26_LINES], a26_blank[A26_LINES], a26_line_obj[A26_LINES];
int a26_lines;
bool a26_frame_done;
void (*a26_poll)(void);
void (*a26_tia_tap)(unsigned reg, unsigned value, uint32_t cyc);
uint8_t a26_aud[6];
uint16_t a26_vol_writes[2];

enum { P0, P1, M0, M1, BL, OBJS };
#define PLAYER_START (-5)
#define OTHER_START (-4)

typedef struct {
    uint32_t bits[6];           // the line's 160 pixels, bit 0 the left one (a word spare)
    uint32_t t;                 // the colour clock it has got to
    int32_t counter;            // 0-159
    int32_t rc;                 // the render counter
    uint8_t sample;             // a player's next pixel, 0-7
    bool rendering, moving, on;
    uint8_t hm;                 // the motion clock that stops it, 0-15
    uint8_t mode;               // NUSIZ's low 3 bits
    // a player's
    uint8_t div, div_next;
    int8_t div_wait;            // clocks until div_next, -1 none
    uint8_t grp_new, grp_old, pattern;
    bool reflect, delay;
    // a missile's and the ball's
    uint8_t width, eff_width, move_tick;
    bool en_new, en_old, resmp;
} obj_t;

static obj_t o[OBJS];
static uint32_t line_t;         // the clock the line started at
static uint32_t vis_t;          // where its picture starts: 68 clocks in, or 76 after a HMOVE
static uint32_t move_t;         // HMOVE's first motion clock
static int line;                // since VSYNC
static bool vsync, vblank, line_blank, line_obj;
#define OBJ 0x80808080u                    // a player's, a missile's or the ball's pixels have A26_OBJ set
static uint8_t colup[2], colupf, colubk, ctrlpf;
static uint32_t pf;             // 20 bits, bit 0 the left one
static uint32_t pf_bits[6];
static bool pf_reflect, pf_on;
static int pf_x, done_x;        // the pixels the playfield, and the line's colours, have got to
static uint8_t pfr[3];
static uint32_t coll;           // 15 pairs
static uint32_t dump_t;         // when the paddles' capacitors were let go
static bool dumped, latched;
a26_pot_t a26_pot[4];
static a26_pot_t pot_now[4];
static uint8_t latch[2];

#define T_NOW (a26_cyc * 3)                 // a write lands at its cycle's end

// the decodes: the counts that start a copy
static const uint8_t decodes[8][3] = {{156, 156, 156}, {12, 156, 156}, {28, 156, 156}, {12, 28, 156},
                                      {60, 156, 156}, {156, 156, 156}, {28, 60, 156}, {156, 156, 156}};
static inline bool decode(unsigned mode, int c) { return c == decodes[mode][0] || c == decodes[mode][1] || c == 156; }
static uint8_t until[8][160];
static inline int to_decode(unsigned mode, int c) { return until[mode][c]; }     // clocks from count c to the next copy's

// a player's 8 pixels wider
static uint16_t wide2[256];
static uint32_t wide4[256];
static uint8_t flip[256];

static void tables(void) {
    if (flip[1]) return;
    for (int m = 0; m < 8; m++)
        for (int c = 0; c < 160; c++) {
            const uint8_t *d = decodes[m];
            until[m][c] = (uint8_t)(c <= d[0] ? d[0] - c : c <= d[1] ? d[1] - c : c <= 156 ? 156 - c : 160 - c + d[0]);
        }
    for (unsigned i = 0; i < 256; i++) {
        uint16_t w2 = 0;
        uint32_t w4 = 0;
        for (int b = 0; b < 8; b++)
            if (i >> b & 1) {
                flip[i] |= (uint8_t)(0x80 >> b);
                w2 |= (uint16_t)(3u << 2 * b);
                w4 |= 15u << 4 * b;
            }
        wide2[i] = w2;
        wide4[i] = w4;
    }
}

static inline void put(uint32_t *bits, int x, uint32_t v) {
    const int w = x >> 5, s = x & 31;
    bits[w] |= v << s;
    if (s) bits[w + 1] |= v >> (32 - s);
}

// ---- a player ---------------------------------------------------------------------------
static inline void set_div(obj_t *q, uint8_t d) { q->div = d; }

// one clock. x: its pixel, or -1 for a motion clock in the blank
static inline void player_tick(obj_t *q, int x) {
    if (q->rendering && q->rc >= (q->div == 1 ? 0 : 1) && (q->pattern >> q->sample & 1) && x >= 0) q->bits[x >> 5] |= 1u << (x & 31);
    if (decode(q->mode, q->counter)) {
        q->rendering = true;
        q->rc = PLAYER_START;
        q->sample = 0;
    } else if (q->rendering) {
        q->rc++;
        if (q->div == 1) {
            if (q->rc > 0) q->sample++;
            if (q->rc >= 0 && q->div_wait >= 0 && q->div_wait-- == 0) set_div(q, q->div_next);
        } else {
            if (q->rc > 1 && ((q->rc - 1) & (q->div - 1)) == 0) q->sample++;
            if (q->rc > 0 && q->div_wait >= 0 && q->div_wait-- == 0) set_div(q, q->div_next);
        }
        if (q->sample > 7) q->rendering = false;
    }
    if (++q->counter >= 160) q->counter = 0;
}

HOT static void player_run(obj_t *q, int x, int n) {
    while (n > 0) {
        if (!q->rendering) {
            const int d = to_decode(q->mode, q->counter);
            if (d >= n) {
                q->counter = (q->counter + n);
                if (q->counter >= 160) q->counter = (q->counter - 160);
                return;
            }
            q->counter = (q->counter + d + 1);     // the decode's own clock too
            if (q->counter >= 160) q->counter = (q->counter - 160);
            q->rendering = true;
            q->rc = PLAYER_START;
            q->sample = 0;
            x += d + 1;
            n -= d + 1;
            continue;
        }
        // a copy from its start to its end in one go
        const int len = q->div == 1 ? 13 : 6 + 8 * q->div;
        if (q->rc == PLAYER_START && n >= len && q->div_wait < 0) {
            if (q->pattern) put(q->bits, x + (q->div == 1 ? 5 : 6), q->div == 1 ? q->pattern : q->div == 2 ? wide2[q->pattern] : wide4[q->pattern]);
            q->rendering = false;
            q->sample = 8;
            q->rc = (PLAYER_START + len);
            q->counter = (q->counter + len);
            if (q->counter >= 160) q->counter = (q->counter - 160);
            x += len;
            n -= len;
            continue;
        }
        player_tick(q, x++);
        n--;
    }
}

// ---- a missile, the ball ----------------------------------------------------------------
static inline void small_tick(obj_t *q, bool ball, int x, bool starfield) {
    if (q->rendering && q->rc >= 0 && q->on && x >= 0) q->bits[x >> 5] |= 1u << (x & 31);
    if ((ball ? q->counter == 156 : decode(q->mode, q->counter)) && !q->resmp) {
        const int d = (q->counter - q->move_tick + 160) & 3;
        q->rendering = true;
        q->rc = OTHER_START;
        if (starfield && d == 3 && q->width < 4) q->rc++;
        q->eff_width = d == 3 ? (q->width == 1 ? 2 : q->width) : d == 2 ? 0 : q->width;
    } else if (q->rendering && ++q->rc >= (starfield ? q->eff_width : q->width)) {
        q->rendering = false;
    }
    if (++q->counter >= 160) q->counter = 0;
}

HOT static void small_run(obj_t *q, bool ball, int x, int n) {
    const unsigned mode = ball ? 0 : q->mode;
    while (n > 0) {
        if (!q->rendering) {
            const int d = q->resmp ? 1000 : to_decode(mode, q->counter);
            if (d >= n) {
                q->counter = (q->counter + n);
                if (q->counter >= 160) q->counter = (q->counter - 160);
                return;
            }
            q->counter = (q->counter + d);
            if (q->counter >= 160) q->counter = (q->counter - 160);
            x += d;
            n -= d;
            small_tick(q, ball, x++, false);
            n--;
            continue;
        }
        const int len = 4 + q->width;
        if (q->rc == OTHER_START && n >= len) {
            if (q->on) put(q->bits, x + 4, (1u << q->width) - 1);
            q->rendering = false;
            q->rc = q->width;
            q->counter = (q->counter + len);
            if (q->counter >= 160) q->counter = (q->counter - 160);
            x += len;
            n -= len;
            continue;
        }
        small_tick(q, ball, x++, false);
        n--;
    }
}

// ---- an object up to clock t (in this line) ---------------------------------------------
// HMOVE gives each object a clock every 4 until its own count is up, in the
// blank only. In the picture those clocks fall together with the object's
// own, except that a missile or the ball being moved gets thin or wide
// (Cosmic Ark's stars).
// the motion clocks in the blank, all together
HOT static void run_blank(obj_t *q, int k, uint32_t end) {
    uint32_t at = q->t + (-(q->t - line_t) & 3);            // the first of them
    if ((int32_t)(at - move_t) < 0) at = move_t;
    q->t = end;
    if ((int32_t)(end - at) <= 0) return;
    const uint32_t c = (at - move_t) >> 2, clocks = (end - at + 3) >> 2;
    uint32_t n;                                             // how many move it
    if (c <= q->hm) n = q->hm - c;                          // (its count comes up n clocks from now)
    else n = q->hm || c + clocks <= 16 ? clocks : c > 15 ? 0 : 16 - c;
    if (n < clocks) q->moving = false;
    else n = clocks;
    if (!n) {
        q->move_tick = (uint8_t)q->counter;
        return;
    }
    if (!q->rendering && to_decode(k == BL ? 0 : q->mode, q->counter) >= (int)n) {
        int x = q->counter + (int)n;
        q->counter = (x >= 160 ? x - 160 : x);
        x = q->counter - (q->moving ? 1 : 0);               // where the last clock found it
        q->move_tick = (uint8_t)(x < 0 ? 159 : x);
        return;
    }
    while (n--) {
        q->move_tick = (uint8_t)q->counter;
        if (k <= P1) player_tick(q, -1);
        else small_tick(q, k == BL, -1, false);
    }
    if (!q->moving) q->move_tick = (uint8_t)q->counter;
}

HOT static void run_moving(obj_t *q, int k, uint32_t t) {
    if (q->t < vis_t) run_blank(q, k, t < vis_t ? t : vis_t);
    while (q->t < t && q->moving) {
        const uint32_t h = q->t - line_t;
        if (!q->rendering) {                                // to the next copy, or to the clock that stops it
            uint32_t n = q->resmp && k > P1 ? 160 : (uint32_t)to_decode(k == BL ? 0 : q->mode, q->counter);
            if (n > t - q->t) n = t - q->t;
            const uint32_t stop = move_t + 4u * q->hm;
            if ((int32_t)(stop - q->t) >= 0 && n > stop - q->t) n = stop - q->t;
            else if (!q->hm) n = 0;
            if (n) {
                const uint32_t last = q->t + n - 1 - ((h + n - 1) & 3);     // the last motion clock on the way
                if ((int32_t)(last - q->t) >= 0 && (int32_t)(last - move_t) >= 0) q->move_tick = (uint8_t)((q->counter + (int)(last - q->t)) % 160);
                q->counter += (int)n;
                if (q->counter >= 160) q->counter -= 160;
                q->t += n;
                continue;
            }
        }
        if (!(h & 3) && (int32_t)(q->t - move_t) >= 0) {
            const uint32_t c = (q->t - move_t) >> 2;
            q->move_tick = (uint8_t)q->counter;
            if ((c > 15 ? 0 : c) == q->hm) q->moving = false;
        }
        const int x = (int)(h - 68);
        if (k <= P1) player_tick(q, x);
        else small_tick(q, k == BL, x, q->moving);
        q->t++;
    }
}

static inline void run(int k, uint32_t t) {
    obj_t *const q = &o[k];
    if ((int32_t)(t - q->t) <= 0) return;
    if (UNLIKELY(q->moving)) run_moving(q, k, t);
    if (q->t < vis_t) q->t = vis_t;                         // nothing moves it in the blank
    if ((int32_t)(t - q->t) <= 0) {
        q->t = t;
        return;
    }
    const int x = (int)(q->t - line_t) - 68, n = (int)(t - q->t);
    q->t = t;
    // nothing to draw all line: it ends as it began
    if (n == 160 && !q->rendering && !(k <= P1 ? q->pattern | (q->div_wait >= 0) : q->on)
        && (q->resmp || to_decode(k == BL ? 0 : q->mode, q->counter >= 40 ? q->counter - 40 : q->counter + 120) >= 40)) return;
    if (k <= P1) player_run(q, x, n);
    else small_run(q, k == BL, x, n);
}

// ---- the playfield ----------------------------------------------------------------------
HOT static void pf_run(int to) {
    int x = pf_x;
    if (to <= x) return;
    pf_x = to;
    while (x < to) {
        if (x == 0 || x == 80) pf_reflect = ctrlpf & 1;
        if (!(x & 3)) {
            // a whole half at once
            if ((x == 0 || x == 80) && to - x >= 80) {
                if (pf) {
                    uint32_t a = pf;
                    if (x && pf_reflect) {
                        uint32_t r = 0;
                        r = (uint32_t)flip[a & 255] << 12 | (uint32_t)flip[a >> 8 & 255] << 4 | flip[a >> 16 & 15] >> 4;
                        a = r;
                    }
                    put(pf_bits, x, wide4[a & 255]);
                    put(pf_bits, x + 32, wide4[a >> 8 & 255]);
                    put(pf_bits, x + 64, wide4[a >> 16]);
                    pf_on = x == 0 ? a >> 19 & 1 : a >> 19 & 1;
                } else {
                    pf_on = false;
                }
                x += 80;
                continue;
            }
            const int c = x >> 2;
            pf_on = pf >> (c < 20 ? c : pf_reflect ? 39 - c : c - 20) & 1;
        }
        int e = (x | 3) + 1;
        if (e > to) e = to;
        if (pf_on) put(pf_bits, x, (1u << (e - x)) - 1);
        x = e;
    }
}

// ---- the line's colours and collisions --------------------------------------------------
static inline uint32_t range(int w, int a, int b) {         // the bits of word w in pixels a to b - 1
    uint32_t m = 0xffffffffu;
    const int lo = w * 32;
    if (a > lo) m &= 0xffffffffu << (a - lo);
    if (b < lo + 32) m &= 0xffffffffu >> (lo + 32 - b);
    return m;
}

static const uint32_t nibble[16] = {0x00000000, 0x000000ff, 0x0000ff00, 0x0000ffff, 0x00ff0000, 0x00ff00ff, 0x00ffff00, 0x00ffffff,
                                    0xff000000, 0xff0000ff, 0xff00ff00, 0xff00ffff, 0xffff0000, 0xffff00ff, 0xffffff00, 0xffffffff};
static inline void fill(uint32_t *d, uint32_t m, uint32_t c) {     // (d: the word's 32 pixels, c: four times a colour)
    while (m) {
        const int i = __builtin_ctz(m) >> 2;
        const uint32_t k = nibble[m >> 4 * i & 15];
        d[i] = (d[i] & ~k) | (c & k);
        m &= ~(15u << 4 * i);
    }
}

HOT static void draw_to(int to) {
    const int x0 = done_x;
    if (to <= x0) return;
    done_x = to;
    uint8_t *const d = a26_out && (unsigned)(line - A26_TOP) < A26_ROWS ? a26_out + (line - A26_TOP) * A26_W : NULL;
    if (vblank) {
        if (d) memset(d + x0, 0, (size_t)(to - x0));
        return;
    }
    line_blank = false;
    if (d) memset(d + x0, colubk >> 1, (size_t)(to - x0));
    for (int w = x0 >> 5; w <= (to - 1) >> 5; w++) {
        const uint32_t m = range(w, x0, to);
        const uint32_t p0 = o[P0].bits[w] & m, p1 = o[P1].bits[w] & m, m0 = o[M0].bits[w] & m, m1 = o[M1].bits[w] & m;
        const uint32_t bl = o[BL].bits[w] & m, f = pf_bits[w] & m;
        const uint32_t s0 = p0 | m0, s1 = p1 | m1, sp = s0 | s1;
        if (!(sp | bl | f)) continue;
        if ((sp & (bl | f)) | (s0 & s1) | (p0 & m0) | (p1 & m1) | (bl & f)) {
            if (p0 & p1) coll |= 1;
            if (m0 & m1) coll |= 2;
            if (p0 & f) coll |= 4;
            if (p0 & bl) coll |= 8;
            if (p1 & f) coll |= 16;
            if (p1 & bl) coll |= 32;
            if (m0 & f) coll |= 64;
            if (m0 & bl) coll |= 128;
            if (m1 & f) coll |= 256;
            if (m1 & bl) coll |= 512;
            if (bl & f) coll |= 1024;
            if (m0 & p1) coll |= 2048;
            if (m0 & p0) coll |= 4096;
            if (m1 & p0) coll |= 8192;
            if (m1 & p1) coll |= 16384;
        }
        if (!d) continue;
        uint32_t *const q = (uint32_t *)(void *)(d + 32 * w);
        const uint32_t c0 = (colup[0] >> 1) * 0x01010101u | OBJ, c1 = (colup[1] >> 1) * 0x01010101u | OBJ, cf = (colupf >> 1) * 0x01010101u;
        if (sp | bl) line_obj = true;
        if (ctrlpf & 4) {                                   // the playfield and ball in front
            fill(q, s0 & ~(bl | f), c0);
            fill(q, s1 & ~(s0 | bl | f), c1);
            fill(q, f, cf);
            fill(q, bl & ~f, cf | OBJ);
        } else if (ctrlpf & 2) {                            // score: the players' colours on its halves
            const uint32_t left = w < 2 ? 0xffffffffu : w > 2 ? 0 : 0xffffu, g = f & ~s0;
            fill(q, s0, c0);
            fill(q, g & left, c0 & ~OBJ);
            fill(q, g & ~left & ~s1, c1 & ~OBJ);
            fill(q, s1 & ~s0 & ~(g & left), c1);
            fill(q, bl & ~(sp | f), cf | OBJ);
        } else {
            fill(q, s0, c0);
            fill(q, s1 & ~s0, c1);
            fill(q, f & ~sp, cf);
            fill(q, bl & ~(sp | f), cf | OBJ);
        }
    }
}

// A colour written in the middle of a line waits here until the line is
// drawn, so that the objects needn't catch up for it (some games change
// colours a dozen times a line).
#define LATER 24
static struct { uint8_t x, reg, value; } later[LATER];
static int laters;
static uint8_t written[4];                                  // the colours as the game wrote them last
static inline void colour_now(int reg, uint8_t v) {
    if (reg < 2) colup[reg] = v;
    else if (reg == 2) colupf = v;
    else colubk = v;
}
HOT static void colours_to(int to) {
    if (laters) {
        int k = 0;
        for (; k < laters && later[k].x <= to; k++) {
            draw_to(later[k].x);
            colour_now(later[k].reg, later[k].value);
        }
        laters -= k;
        for (int j = 0; j < laters; j++) later[j] = later[j + k];
    }
    draw_to(to);
}

// everything up to clock t: the objects, and the colours if they're about to change
HOT static void catch_up(uint32_t t) {
    for (int k = 0; k < OBJS; k++) run(k, t);
    const int x = (int)(t - line_t) - 68;
    if (x > 0) {
        pf_run(x);
        // the first 8 pixels after a HMOVE stay black
        if (done_x < 8 && vis_t - line_t == 76) {
            const int e = x < 8 ? x : 8;
            if (a26_out && (unsigned)(line - A26_TOP) < A26_ROWS) memset(a26_out + (line - A26_TOP) * A26_W + done_x, 0, (size_t)(e - done_x));
            done_x = e;
        }
        colours_to(x);
    }
}

HOT static void line_end(void) {
    catch_up(line_t + 228);
    if (line < A26_LINES) {
        a26_line_bk[line] = vblank ? 0 : colubk >> 1;
        a26_blank[line] = line_blank;
        a26_line_obj[line] = line_obj;
    }
    line++;
    line_t += 228;
    vis_t = line_t + 68;
    for (int k = 0; k < OBJS; k++) memset(o[k].bits, 0, sizeof o[k].bits);
    memset(pf_bits, 0, sizeof pf_bits);
    pf_x = done_x = 0;
    line_blank = true;
    line_obj = false;
    if (line >= NO_VSYNC) {                                 // no VSYNC: the TV starts a picture anyway
        a26_lines = line;
        a26_frame_done = true;
        a26_until = 0;
        line = 0;
    }
    if (a26_poll && (line & 63) == 32) a26_poll();
}

static inline void to_line_of(uint32_t t) {
    while (UNLIKELY(t - line_t >= 228 && (int32_t)(t - line_t) >= 0)) line_end();
}

void a26_tia_line(void) { to_line_of(T_NOW); }

void a26_tia_frame_start(void) {
    a26_frame_done = false;
}

// ---- the registers ----------------------------------------------------------------------
static void set_pattern(obj_t *q) {
    const uint8_t g = q->delay ? q->grp_old : q->grp_new;
    q->pattern = q->reflect ? g : flip[g];
}

static void player_nusiz(obj_t *q, uint8_t v, bool blank) {
    const uint8_t was = q->mode;
    q->mode = v & 7;
    q->div_next = q->mode == 5 ? 2 : q->mode == 7 ? 4 : 1;
    // (modes 0, 5 and 7 share their decodes)
    const bool same = was == q->mode || (((0xa1 >> was) & 1) && ((0xa1 >> q->mode) & 1));
    if (!same && q->rendering && q->rc - PLAYER_START < 2 && !decode(q->mode, (q->counter - q->rc + PLAYER_START + 159) % 160)) q->rendering = false;
    if (q->div_next == q->div) return;
    if (!q->rendering) {
        set_div(q, q->div_next);
        return;
    }
    const int d = q->rc - PLAYER_START;
    if (q->div == 1) {
        if (d < (blank ? 4 : 3)) set_div(q, q->div_next);
        else q->div_wait = blank ? (d < 5 ? 1 : 0) : 1;
    } else if (q->div_next == 1) {
        if (d < (blank ? 4 : 3)) {
            set_div(q, 1);
        } else if (d < (blank ? 6 : 5)) {
            set_div(q, 1);
            q->rc--;
        } else {
            q->div_wait = blank ? 0 : 1;
        }
    } else {
        if (q->rc < 1 || (blank && q->rc % q->div == 1)) set_div(q, q->div_next);
        else q->div_wait = (int8_t)(q->div - (q->rc - 1) % q->div);
    }
}

static void missile_reset(obj_t *q, int c, bool blank) {
    q->counter = c;
    if (!q->rendering) return;
    if (q->rc < 0) {
        q->rc = (OTHER_START + c - 157);
    } else if (q->width == 8) {
        q->rc = (c - 157 + (q->rc >= 4 ? 4 : 0));
    } else if (q->width == 4) {
        q->rc = (c - 157);
    } else if (q->width == 2) {
        if (blank) q->rendering = q->rc > 1;
        else if (q->rc == 0) q->rc++;
    } else if (blank) {
        q->rendering = q->rc > 0;
    }
}

// what RESxx sets a counter to: later in the blank it takes a clock longer
static inline int reset_count(uint32_t t) { return t >= vis_t ? 157 : t - line_t >= 73 ? 158 : 159; }

static void hmove(uint32_t t) {
    catch_up(t);
    const uint32_t h = t - line_t;
    move_t = t + ((4 - (h & 3)) & 3);
    if (h && h <= 67) vis_t = line_t + 76;                  // (just as the line starts is too soon for the longer blank)
    for (int k = 0; k < OBJS; k++) o[k].moving = true;
}

static void set_hm(int k, uint8_t v, uint32_t t) {
    const uint8_t hm = (uint8_t)((v >> 4) ^ 8);
    if (o[k].hm == hm) return;
    run(k, t);
    o[k].hm = hm;
}

static void set_pf(uint32_t t, int i, uint8_t v) {
    if (pfr[i] == v) return;
    pf_run((int)(t - line_t) - 68);
    pfr[i] = v;
    pf = (uint32_t)(pfr[0] >> 4) | (uint32_t)flip[pfr[1]] << 4 | (uint32_t)pfr[2] << 12;
}

static void set_colour(int reg, uint8_t v, uint32_t t) {
    if ((written[reg] ^ v) >> 1 == 0) return;
    written[reg] = v;
    if (t <= vis_t) {                                       // (before the picture, so nothing waits)
        colour_now(reg, v);
        return;
    }
    const int x = (int)(t - line_t) - 68;
    if (x <= done_x || vblank || laters == LATER) {
        catch_up(t);
        colour_now(reg, v);
        return;
    }
    later[laters].x = (uint8_t)x;
    later[laters].reg = (uint8_t)reg;
    later[laters++].value = v;
}

static void small_on(obj_t *q, int k, uint32_t t, bool on) {
    if (q->on == on) return;
    run(k, t);
    q->on = on;
}

static void vsync_write(uint8_t v) {
    const bool on = v & 2;
    if (on && !vsync && line > 5) {                         // (MAME's rule: a second one straight after isn't a frame)
        a26_lines = line;
        for (int i = line; i < A26_LINES; i++) {
            if (a26_out && i < a26_lines + 60 && (unsigned)(i - A26_TOP) < A26_ROWS) memset(a26_out + (i - A26_TOP) * A26_W, 0, A26_W);
            a26_blank[i] = 1;
            a26_line_obj[i] = 0;
            a26_line_bk[i] = 0;
        }
        line = 0;
        a26_frame_done = true;
        a26_until = 0;
    }
    vsync = on;
}

HOT void a26_tia_write(unsigned r, uint8_t v) {
    // the delays: how many clocks after the write each register changes
    static const uint8_t delay[64] = {
        [0x01] = 1, [0x0b] = 1, [0x0c] = 1, [0x0d] = 2, [0x0e] = 2, [0x0f] = 2, [0x1b] = 1, [0x1c] = 1, [0x1d] = 1,
        [0x1e] = 1, [0x1f] = 1, [0x20] = 2, [0x21] = 2, [0x22] = 2, [0x23] = 2, [0x24] = 2, [0x2a] = 6, [0x2b] = 2};
    const uint32_t t = T_NOW + delay[r];
    to_line_of(t);
    if (UNLIKELY(a26_tia_tap != NULL)) a26_tia_tap(r, v, a26_cyc - 1);
    const bool blank = t < vis_t;
    obj_t *q;
    switch (r) {
    case 0x00: vsync_write(v); break;
    case 0x01:
        if (v & 0x80) {
            for (int n = 0; n < 4 && !dumped; n++)
                if (pot_now[n].empty | pot_now[n].full) a26_pot[n] = pot_now[n];
            memset(pot_now, 0, sizeof pot_now);
            dumped = true;
        } else if (dumped) {
            dumped = false;
            dump_t = t;
        }
        latched = v & 0x40;
        if (!latched) latch[0] = latch[1] = 0x80;
        if (((v & 2) != 0) != vblank) {
            catch_up(t);
            vblank = v & 2;
        }
        break;
    case 0x02: {                                            // WSYNC: the 6507 waits for the line's end
        static uint32_t waited;                             // (only a read waits: INC WSYNC's second write doesn't)
        const uint32_t c = a26_cyc - line_t / 3;
        if (c == 0) break;
        if (c == 1 && waited == a26_cyc - 1) {
            a26_cyc--;
            break;
        }
        if (c < 76) a26_cyc += 76 - c;
        waited = a26_cyc;
        break;
    }
    case 0x03: break;                                       // RSYNC: for the chip's makers' tests
    case 0x04: case 0x05:
        q = &o[r - 4];
        run((int)r - 4, t);
        run((int)r - 2, t);
        player_nusiz(q, v, blank);
        q += 2;
        q->width = (uint8_t)(1 << (v >> 4 & 3));
        q->mode = v & 7;
        if (q->rendering && q->rc >= q->width) q->rendering = false;
        break;
    case 0x06: set_colour(0, v, t); break;
    case 0x07: set_colour(1, v, t); break;
    case 0x08: set_colour(2, v, t); break;
    case 0x09: set_colour(3, v, t); break;
    case 0x0a:
        if (v == ctrlpf) break;
        catch_up(t);
        ctrlpf = v;
        o[BL].width = (uint8_t)(1 << (v >> 4 & 3));
        break;
    case 0x0b: case 0x0c:
        q = &o[r - 0x0b];
        if (q->reflect != (bool)(v & 8)) {
            run((int)r - 0x0b, t);
            q->reflect = v & 8;
            set_pattern(q);
        }
        break;
    case 0x0d: set_pf(t, 0, v); break;
    case 0x0e: set_pf(t, 1, v); break;
    case 0x0f: set_pf(t, 2, v); break;
    case 0x10: case 0x11: {
        const int c = reset_count(t);
        q = &o[r - 0x10];
        run((int)r - 0x10, t);
        q->counter = c;
        if (q->rendering && q->rc - PLAYER_START < 4) q->rc = (PLAYER_START + c - 157);
        break;
    }
    case 0x12: case 0x13:
        run((int)r - 0x10, t);
        missile_reset(&o[r - 0x10], reset_count(t), blank);
        break;
    case 0x14:
        run(BL, t);
        o[BL].counter = reset_count(t);
        o[BL].rendering = true;
        o[BL].rc = (OTHER_START + o[BL].counter - 157);
        break;
    case 0x15: case 0x16: case 0x17: case 0x18: a26_aud[r - 0x15] = v; break;
    case 0x19: case 0x1a:
        a26_vol_writes[r - 0x19]++;
        a26_aud[r - 0x15] = v;
        break;
    case 0x1b:
        if (o[P0].grp_new != v) {
            if (!o[P0].delay) run(P0, t);
            o[P0].grp_new = v;
            if (!o[P0].delay) set_pattern(&o[P0]);
        }
        if (o[P1].grp_old != o[P1].grp_new) {
            if (o[P1].delay) run(P1, t);
            o[P1].grp_old = o[P1].grp_new;
            if (o[P1].delay) set_pattern(&o[P1]);
        }
        break;
    case 0x1c:
        if (o[P1].grp_new != v) {
            if (!o[P1].delay) run(P1, t);
            o[P1].grp_new = v;
            if (!o[P1].delay) set_pattern(&o[P1]);
        }
        if (o[P0].grp_old != o[P0].grp_new) {
            if (o[P0].delay) run(P0, t);
            o[P0].grp_old = o[P0].grp_new;
            if (o[P0].delay) set_pattern(&o[P0]);
        }
        if (o[BL].en_old != o[BL].en_new) {
            if (o[BL].delay) small_on(&o[BL], BL, t, o[BL].en_new);
            o[BL].en_old = o[BL].en_new;
        }
        break;
    case 0x1d: case 0x1e:
        q = &o[r - 0x1d + M0];
        q->en_new = v & 2;
        small_on(q, (int)r - 0x1d + M0, t, q->en_new && !q->resmp);
        break;
    case 0x1f:
        o[BL].en_new = v & 2;
        if (!o[BL].delay) small_on(&o[BL], BL, t, o[BL].en_new);
        break;
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: set_hm((int)r - 0x20, v, t); break;
    case 0x25: case 0x26:
        q = &o[r - 0x25];
        if (q->delay != (bool)(v & 1)) {
            run((int)r - 0x25, t);
            q->delay = v & 1;
            set_pattern(q);
        }
        break;
    case 0x27:
        o[BL].delay = v & 1;
        small_on(&o[BL], BL, t, o[BL].delay ? o[BL].en_old : o[BL].en_new);
        break;
    case 0x28: case 0x29:
        q = &o[r - 0x28 + M0];
        if (q->resmp == (bool)(v & 2)) break;
        run((int)r - 0x28 + M0, t);
        q->resmp = v & 2;
        q->on = q->en_new && !q->resmp;
        if (!q->resmp) {
            const obj_t *const pl = &o[r - 0x28];
            run((int)r - 0x28, t);
            q->counter = ((pl->counter - (pl->div == 1 ? 5 : pl->div == 2 ? 9 : 12) + 160) % 160);
        }
        break;
    case 0x2a: hmove(t); break;
    case 0x2b: for (int k = 0; k < OBJS; k++) set_hm(k, 0, t); break;
    case 0x2c:
        catch_up(t);
        coll = 0;
        break;
    default: break;
    }
}

bool a26_keypad_down(int port, int col);
void a26_count_pot(int n, bool charging);

static uint8_t pot(int n) {
    const int port = n >> 1;
    if (a26_in.ctl[port] == A26_KEYPAD) return a26_keypad_down(port, n & 1) ? 0 : 0x80;
    if (dumped || a26_in.ctl[port] != A26_PADDLES) return 0;
    // the pot fills its capacitor: about a line and a half for each of 255 steps
    const uint32_t t = T_NOW - dump_t;
    const bool full = t >= ((uint32_t)a26_in.paddle[n] << 8 | a26_in.paddle_fine[n]) * 340u >> 8;
    a26_pot_t *const s = &pot_now[n];
    if (!(s->empty | s->full)) s->first = t;
    s->last = t;
    if (full) s->full++;
    else s->empty++;
    return full ? 0x80 : 0;
}

HOT uint8_t a26_tia_read(unsigned r) {
    const uint32_t t = T_NOW;
    to_line_of(t);
    uint8_t v = 0;
    if (r < 8) {
        catch_up(t);
        static const uint16_t pairs[8][2] = {{2048, 4096}, {8192, 16384}, {4, 8}, {16, 32}, {64, 128}, {256, 512}, {1024, 0}, {1, 2}};
        v = (uint8_t)((coll & pairs[r][0] ? 0x80 : 0) | (coll & pairs[r][1] ? 0x40 : 0));
    } else if (r < 14) {
        if (r < 12) {
            a26_count_pot((int)r - 8, !dumped && dump_t && t - dump_t < 228u * 450);
            v = pot((int)r - 8);
        } else {
            const int p = (int)r - 12;
            const bool down = a26_in.ctl[p] == A26_KEYPAD ? a26_keypad_down(p, 2) : a26_in.ctl[p] != A26_PADDLES && (a26_in.joy[p] & A26_FIRE);
            v = down ? 0 : 0x80;
            if (latched) v = latch[p] &= v;
        }
        return (uint8_t)(v | (a26_bus & 0x7f));
    }
    return (uint8_t)(v | (a26_bus & (r < 8 ? 0x3f : 0xff)));
}

void a26_tia_reset(void) {
    tables();
    memset(o, 0, sizeof o);
    for (int k = 0; k < OBJS; k++) {
        o[k].hm = 8;
        o[k].div = o[k].div_next = o[k].width = 1;
        o[k].div_wait = -1;
        o[k].rc = k <= P1 ? PLAYER_START : OTHER_START;
    }
    line_t = 0;
    vis_t = 68;
    line = 0;
    vsync = vblank = false;
    line_blank = true;
    colup[0] = colup[1] = colupf = colubk = ctrlpf = 0;
    memset(written, 0, sizeof written);
    laters = 0;
    pf = 0;
    memset(pfr, 0, sizeof pfr);
    memset(pf_bits, 0, sizeof pf_bits);
    pf_reflect = pf_on = false;
    pf_x = done_x = 0;
    coll = 0;
    dumped = latched = false;
    memset(a26_pot, 0, sizeof a26_pot);
    memset(pot_now, 0, sizeof pot_now);
    dump_t = 0;
    latch[0] = latch[1] = 0x80;
    memset(a26_aud, 0, sizeof a26_aud);
    a26_frame_done = false;
}

void a26_cpu_run(void);
void a26_cpu_rebase(uint32_t k);
int a26_frame(void) {
    if (a26_cyc > 0x20000000u) {                            // the clocks start again, long before they wrap
        const uint32_t k = 0x1fffffe0u, k3 = k * 3;
        a26_cyc -= k;
        line_t -= k3;
        vis_t -= k3;
        move_t -= k3;
        dump_t -= k3;
        for (int i = 0; i < OBJS; i++) o[i].t -= k3;
        a26_cpu_rebase(k);
    }
    a26_tia_frame_start();
    a26_cpu_run();
    return a26_lines;
}

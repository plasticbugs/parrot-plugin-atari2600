// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26cv.c -- see a26cv.h.
#include "a26cv.h"

#include <string.h>

#include "a26snd.h"
#include "font8.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define HOT __attribute__((section(".time_critical.a26cv")))
#else
#define HOT
#endif

uint8_t __attribute__((aligned(4))) a26cv_px[A26_W * A26_ROWS];
arc_screen_t a26cv_screen;
bool a26cv_pal, a26cv_steady = true;
uint8_t a26cv_every = A26CV_EVERY;
static uint8_t since;                   // frames since the last picture
static uint8_t gone = A26CV_EVERY;      // and between it and the one before
static a26snd_t snd;
static arc_heal_t heal;
static bool quiet;
// (for what's done now and then: small)
#if defined(__GNUC__) && !defined(__clang__)
#define COLD __attribute__((noinline, optimize("Os")))
#else
#define COLD __attribute__((noinline))
#endif
static bool all_again;                  // the next picture is made whole

// ---- colours ----------------------------------------------------------------------------
uint32_t a26cv_rgb(unsigned c, bool pal) {
    static const uint8_t rgb[256][3] = {
#include "a26pal.inc"
    };
    const uint8_t *const p = rgb[(c & 127) | (pal ? 128 : 0)];
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

// Each colour goes to the nearest of the TMS9918's 15. But there are few of
// them: a sprite can come out in its background's colour, or a score that
// was clearly brighter than its background no brighter. So each background
// has a map of its own, in which a colour clearly unlike the background's
// is another one too, and one clearly brighter (or darker) stays so.
//
// Two more colours over that background can still come out the same, and a
// sprite is lost on the playfield. Which ones meet is only known once the
// game shows them, so the picture is watched (colours_watch), and when a
// sprite has been seen beside something it can't be told from, one of the two
// gets another colour. It keeps it: a colour changes once, not to and fro.
static uint8_t map[128][64];            // (two to a byte)
#define MAP(m, c) ((m)[(c) >> 1] >> (((c) & 1) << 2) & 15)
static void map_set(unsigned b, unsigned c, unsigned t) {
    uint8_t *const m = &map[b][c >> 1];
    *m = (uint8_t)(c & 1 ? (*m & 0x0f) | t << 4 : (*m & 0xf0) | t);
}

static int bright(uint32_t c) { return (int)((c >> 16) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8; }
static int far2(uint32_t a, uint32_t b) {
    const int r = (int)(a >> 16) - (int)(b >> 16), g = (int)(a >> 8 & 255) - (int)(b >> 8 & 255), l = (int)(a & 255) - (int)(b & 255);
    return 3 * r * r + 5 * g * g + 2 * l * l;
}
static int root(int n) {
    int r = 0;
    for (int b = 256; b; b >>= 1)
        if ((r + b) * (r + b) <= n) r += b;
    return r;
}
// How unlike rgb TMS9918 colour k looks. The hue counts more than how
// strong or how bright it is: a grey becomes a grey, and a dark green a green.
static COLD int unlike(uint32_t rgb, int k) {
    const uint32_t t = arc_tms_rgb[k];
    const int y = bright(rgb), ty = bright(t);
    const int u = 9 * ((int)(rgb & 255) - y) / 16, v = 23 * ((int)(rgb >> 16) - y) / 32;
    const int tu = 9 * ((int)(t & 255) - ty) / 16, tv = 23 * ((int)(t >> 16) - ty) / 32;
    const int m = root(u * u + v * v), tm = root(tu * tu + tv * tv);
    int h;
    if (m < 8) h = 8 * tm * tm;                             // a grey
    else if (tm < 8) h = 5 * m * m / 2;
    else h = (m * tm - (u * tu + v * tv)) * 128 / (m * tm) * (127 * (m < 25 ? m : 25) / 25) + (m - tm) * (m - tm) / 7;
    return (y - ty) * (y - ty) * 5 / 8 + h;
}
// the most alike (alike[]: unlike() for each) that is `by` brighter than
// TMS9918 colour ref, or darker, 0 if none
static COLD uint8_t other(const int alike[16], int ref, int by, bool up) {
    int best = 0, d = 0x7fffffff;
    for (int k = 1; k < 16; k++) {
        const int b = bright(arc_tms_rgb[k]) - bright(arc_tms_rgb[ref]);
        if (k == ref || (up ? b < by : -b < by)) continue;
        if (alike[k] < d) d = alike[k], best = k;
    }
    return (uint8_t)best;
}

// (set 0: the game's colours. 1 and 2: its hues one step round the TV's tint
// knob, one way and the other, for when two are still too alike. The greys
// have no hue: in 1 the lightest few are white, in 2 a step more of them)
static int set;
static uint32_t colour_of(unsigned c) {
    const int hue = (int)(c >> 3), step = a26cv_pal ? 2 : 1, first = a26cv_pal ? 2 : 1, n = a26cv_pal ? 12 : 15;
    if (set && set < 3 && hue >= first && hue < first + n) c = (unsigned)(first + (hue - first + (set == 1 ? step : n - step)) % n) << 3 | (c & 7);
    else if ((set == 1 && (c & 7) >= 5) || (set == 2 && (c & 7) >= 4)) c |= 7;
    return a26cv_rgb(c, a26cv_pal != (set == 3));
}

static struct { uint8_t bk, a, b, n; } meet[16];            // sprites that can't be told from what's beside them
static struct { uint8_t bk, c; } moved[128];                // colours that have their second one, or can't have any
static uint8_t moved_at;
static uint8_t watch_at;
static uint8_t px_of[128];                                  // how much each colour covers, in the last 8 looks (4 pixels each)
static uint8_t area_bk;                                     // the background of most lines
static int bk_votes;
static struct { uint8_t c, rest; } resting[8];              // changed lately: times 8 looks till they may again
static uint8_t resting_at;
static uint8_t area_a, area_b, area_n;                      // two of one hue that come out the same, and how long they have

static COLD void colours(void) {
    uint8_t near[128];
    memset(meet, 0, sizeof meet);
    memset(moved, 0, sizeof moved);
    memset(px_of, 0, sizeof px_of);
    memset(resting, 0, sizeof resting);
    watch_at = area_n = 0;
    bk_votes = 0;
    for (unsigned c = 0; c < 128; c++) near[c] = (c & 7) == 0 ? 1 : arc_nearest(colour_of(c), 0);
    for (unsigned c = 0; c < 128; c++) {
        const uint32_t cc = colour_of(c);
        int alike[16];
        for (int k = 1; k < 16; k++) alike[k] = unlike(cc, k);
        for (unsigned b = 0; b < 128; b++) {
            const uint32_t cb = colour_of(b);
            const uint8_t t = near[c];
            const int d = bright(cc) - bright(cb), e = bright(arc_tms_rgb[t]) - bright(arc_tms_rgb[near[b]]);
            const bool up = d > 0;
            uint8_t o = 0;
            if (d > 48 || d < -48) {
                if ((up ? e : -e) < 35) o = other(alike, near[b], 35, up);
            } else if (t == near[b] && far2(cb, cc) > 10 * 40 * 40) {
                o = other(alike, near[b], 1, up);
            }
            map_set(b, c, o ? o : t);
        }
    }
}
void a26cv_set_colours(int s) {
    set = s;
    colours();
    all_again = true;
}
int a26cv_colour_set(void) { return set; }
uint8_t a26cv_colour(unsigned c, unsigned bk) { return MAP(map[bk & 127], c & 127); }

static int apart(uint32_t p, uint32_t q) {
    int d = 0;
    for (int s = 0; s < 24; s += 8) {
        const int e = (int)(p >> s & 255) - (int)(q >> s & 255);
        d += e < 0 ? -e : e;
    }
    return d;
}
// to the eye, in the game (something on the background needs less than two
// things side by side)
static COLD bool differ(unsigned a, unsigned b, unsigned bk) {
    return apart(colour_of(a), colour_of(b)) >= (a == bk || b == bk ? 60 : 90);
}
static COLD bool has_moved(unsigned bk, unsigned c) {
    for (unsigned i = 0; i < 128; i++)
        if (moved[i].bk == (bk | 128) && moved[i].c == c) return true;
    return false;
}
static COLD void has_moved_now(unsigned bk, unsigned c) {
    moved[moved_at].bk = (uint8_t)(bk | 128);
    moved[moved_at].c = (uint8_t)c;
    moved_at = (moved_at + 1) & 127;
}
// ---- sprites that flicker ---------------------------------------------------------------
// The 2600 has two players, so games show more by drawing them in turns,
// every 2nd, 3rd or 4th frame, and the TV's glow and the eye join them up.
// The console gets a picture every 2nd frame or so, always in the same
// place of the turn: some of the sprites would never show at all. So for
// each pixel the last 8 frames are kept (a sprite there, or not), and the
// last sprite's colour. A pixel that comes back at a steady beat of 2, 3
// or 4 frames, with gaps between, is shown in the gaps too. A sprite that
// only moves on leaves no such beat, so it leaves no trail.
//
// That isn't enough for a small thing that moves fast and is drawn in turns,
// such as a shot in Asteroids: it's never in a place twice, and every frame
// it's drawn in can be one that no picture is made from. So a sprite's pixel
// of the frame just before is shown too, if there is nothing it could have
// moved to: no pixel near it, in this frame, of a sprite drawn every frame.
#define TOP  A26_TOP
#define KEPT A26_ROWS
static uint32_t hist[KEPT][A26_W / 4], last[KEPT][A26_W / 4];
static uint8_t hist_any[A26_LINES];
static uint8_t held[32];                // a bit for each history: shown though it's not there now

static void held_init(void) {
    memset(held, 0, sizeof held);
    for (unsigned h = 0; h < 256; h++) {
        if (h & 1) continue;
        for (int p = 2; p <= 4; p++)
            for (int k = 1; k < p; k++) {
                if (!(h >> k & 1) || !(h >> (k + p) & 1)) continue;     // here k frames ago, and p before that
                if (h & ((1u << k) - 1)) continue;
                bool gap = false;
                for (int j = k + 1; j < k + p; j++) gap |= !(h >> j & 1);
                if (gap) held[h >> 3] |= (uint8_t)(1u << (h & 7));
            }
    }
}

// Is a sprite that's drawn every frame near (a block of 8 x 8, and 8 pixels all
// round it)? Its pixels were there in the last frame too, or are in a new
// place. A sprite drawn in turns was there 2, 3 or 4 frames ago and not in
// the last one. Worked out when it's asked for, once for a block and a frame.
static uint32_t near_known[KEPT / 8], near_is[KEPT / 8];
static __attribute__((noinline)) HOT bool sprite_near(int y, int x) {
    const int by = y >> 3, bx = x >> 3;
    const uint32_t bit = 1u << bx;
    if (near_known[by] & bit) return near_is[by] & bit;
    near_known[by] |= bit;
    const int y0 = by ? by * 8 - 8 : 0, y1 = by * 8 + 16 < KEPT ? by * 8 + 16 : KEPT;
    const int i0 = bx ? bx * 2 - 2 : 0, i1 = bx * 2 + 4 < A26_W / 4 ? bx * 2 + 4 : A26_W / 4;
    for (int v = y0; v < y1; v++) {
        if (!hist_any[v + TOP]) continue;
        for (int i = i0; i < i1; i++) {
            const uint32_t h = hist[v][i];
            if (h & (h >> 1 | ~(h >> 2 | h >> 3 | h >> 4)) & 0x01010101u) {
                near_is[by] |= bit;
                return true;
            }
        }
    }
    near_is[by] &= ~bit;
    return false;
}

HOT void a26cv_frame(void) {
    memset(near_known, 0, sizeof near_known);
    const int n = a26_lines < TOP + KEPT ? a26_lines : TOP + KEPT;
    for (int y = TOP; y < n; y++) {
        if (!a26_line_obj[y] && !hist_any[y]) continue;
        const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (y - TOP) * A26_W);
        uint32_t *h = hist[y - TOP], *l = last[y - TOP], any = 0;
        for (int i = 0; i < A26_W / 4; i++) {
            const uint32_t w = p[i], o = w >> 7 & 0x01010101u, m = o * 255u;
            const uint32_t v = (h[i] << 1 & 0xfefefefeu) | o;
            h[i] = v;
            any |= v;
            l[i] = (l[i] & ~m) | (w & m);
        }
        hist_any[y] = any != 0;
    }
}

// line y as it's shown: 160 colours, A26_OBJ set in the sprites'
HOT static const uint8_t *line_of(int y, uint8_t *to) {
    const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (y - TOP) * A26_W);
    uint32_t *const out = (uint32_t *)(void *)to;
    if (!hist_any[y] || !a26cv_steady) {
        for (int i = 0; i < A26_W / 4; i++) out[i] = p[i];
        return to;
    }
    for (int i = 0; i < A26_W / 4; i++) {
        uint32_t w = p[i];
        const uint32_t h = hist[y - TOP][i];
        if (h & 0xfefefefeu & ~((w >> 7 & 0x01010101u) * 255u)) {
            const uint32_t l = last[y - TOP][i];
            for (int s = 0; s < 32; s += 8) {
                const unsigned b = h >> s & 255;
                if ((held[b >> 3] >> (b & 7) & 1) || ((b & 3) == 2 && !sprite_near(y - TOP, i * 4 + s / 8))) w = (w & ~(255u << s)) | (l & 255u << s);
            }
        }
        out[i] = w;
    }
    return to;
}

// ---- the lines shown --------------------------------------------------------------------
// The games choose how many lines they draw and where. 192 lines of them are
// shown one for one, and once the game has been on for two seconds they stay
// where they are: a line appears at the top or bottom in the row that was
// always its own. Where they start comes from VBLANK, which a game turns off
// for the same lines in every frame, whatever is on them, moved if what's
// drawn wouldn't fit.
// Something drawn outside them later (and seen three times, so it's no
// frame gone wrong) moves them, once, as far as they go with all that was
// seen before still in. If it can't all be in 192 lines, the whole height
// the game uses is shown from then on, and some pairs of lines become one, by
// lib/scalen's rule, which keeps strokes a line thin. So a game's picture can
// move two or three times in its life, not each time something new is seen.
typedef struct { int a, b; } span_t;    // lines a to b - 1 (none: a > b)
static const span_t nothing = {A26_LINES, 0};
static span_t area;                     // VBLANK is off: the first and last line
static span_t used, recent;             // more than one colour has been on them: ever, and in these 8 seconds
static int age;                         // frames since the start
#define FREE 88                         // from here the looks count together
#define HELD 112                        // and from here the place is held
static int free_, held_from;            // the same, or sooner for a preview (a26cv_hurry)
static int pal_for;
static int off_top, off_bottom;         // looks that found something outside, in these 8 seconds
static bool shrunk;                     // it has gone back to 192 lines once
static int small;                       // times in a row 192 lines would have done
static int look_lines;
static int16_t row_src[ARC_H];              // each row's line, -1 none
static uint8_t row_pair[ARC_H];
static int win0, winn;
static uint8_t __attribute__((aligned(4))) shown[ARC_H][A26_W];     // what each row was made from
static uint8_t shown_bk[ARC_H];

static void join(span_t *s, span_t t) {
    if (t.a < s->a) s->a = t.a;
    if (t.b > s->b) s->b = t.b;
}
static int within(int v, int a, int b) { return v > b ? b : v < a ? a : v; }

static COLD void window_set(int a, int m) {
    if (m < ARC_H) m = ARC_H;
    if (a + m > A26_LINES) a = A26_LINES - m;
    if (a < 0) a = 0;
    if (a == win0 && m == winn) return;
    win0 = a;
    winn = m;
    // the pairs that become one: one in each of m - 192 equal parts, the two
    // lines most alike there
    const int pairs = m - ARC_H;
    int y = a, pair = 0, at = 0;
    for (int r = 0; r < ARC_H; r++) {
        if (pair < pairs && y == a + pair * m / pairs) {
            const int end = a + (pair + 1) * m / pairs - 1;
            int least = 1000;
            at = y;
            for (int q = y; q < end; q++) {
                if (q < TOP || q + 1 >= TOP + KEPT) continue;
                const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (q - TOP) * A26_W);
                int n1 = 0;
                for (int i = 0; i < A26_W / 4; i++) n1 += p[i] != p[i + A26_W / 4];
                n1 = 8 * n1 + (q - (y + end) / 2 < 0 ? (y + end) / 2 - q : q - (y + end) / 2) / 4;
                if (n1 < least) least = n1, at = q;
            }
            pair++;
        }
        row_src[r] = (int16_t)y;
        row_pair[r] = pairs && pair && y == at;
        y += row_pair[r] ? 2 : 1;
    }
}

// all the height there is, up to `most` lines of it, with s in the middle if it's more
static COLD void window_whole(span_t s) {
    const int most = a26cv_pal ? 280 : 240;
    span_t w = area;
    if (w.b - w.a > most) {
        w = s;
        const int more = most - (w.b - w.a);
        if (more > 0) w.a = within(w.a - more / 2, area.a, area.b - most), w.b = w.a + most;
    }
    join(&w, s);
    if (w.b - w.a > most) w.a = (w.a + w.b - most) / 2, w.b = w.a + most;
    window_set(w.a, w.b - w.a);
}

static COLD void window_look(void) {
    const int n = a26_lines < TOP + KEPT ? a26_lines : TOP + KEPT;
    span_t busy = nothing, off = nothing;
    int before_last = 0;
    for (int y = 3; y < a26_lines && y < A26_LINES; y++) {
        if (a26_blank[y]) continue;
        if (y < off.a) off.a = y;
        off.b = y + 1;
        if (y < TOP || y >= n || (y >= busy.a && y < recent.b && y >= recent.a && y < used.b)) continue;
        const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (y - TOP) * A26_W);
        const uint32_t w = p[4] & 0x7f7f7f7fu;
        uint32_t d = w ^ (w & 0x7f) * 0x01010101u;
        for (int i = 5; i < A26_W / 4; i++) d |= (p[i] ^ w) & 0x7f7f7f7fu;      // (not the first 8 pixels: a late HMOVE's black)
        if (!d) continue;
        if (y < busy.a) busy.a = y;
        busy.b = y + 1;
        if (y < a26_lines - 3) before_last = y + 1;
    }
    // (a line on its own at the frame's very end is no part of the picture)
    if (busy.b > a26_lines - 3 && before_last && before_last < a26_lines - 12) busy.b = before_last;
    const bool steady = a26_lines - look_lines < 3 && look_lines - a26_lines < 3;
    look_lines = a26_lines;
    if (off.b <= off.a || !steady) return;
    if (age <= held_from || !winn) {                              // the start: any place, what the last few looks found
        // (a game that never turns VBLANK on, or hardly: where most games' lines are)
        const int c = a26_lines / 2 + 6, most = a26cv_pal ? 280 : 236;
        area = off.b - off.a > most ? (span_t){c - most / 2 < 3 ? 3 : c - most / 2, c + most / 2} : off;
        if (age <= free_) used = nothing;
        if (busy.b > busy.a) join(&used, busy);
        recent = used;
        if (used.b - used.a > ARC_H) window_set(used.a, within(used.b - used.a, ARC_H, a26cv_pal ? 280 : 240));
        else window_set(within((area.a + area.b - ARC_H) / 2, used.b - ARC_H, used.a), ARC_H);
        return;
    }
    if (busy.b <= busy.a) return;
    off_top += busy.a < win0;
    off_bottom += busy.b > win0 + winn;
    span_t in = busy;                                       // (what's outside counts when it has been seen 3 times)
    if (off_top < 3 && in.a < win0) in.a = win0;
    if (off_bottom < 3 && in.b > win0 + winn) in.b = win0 + winn;
    join(&used, in);
    join(&recent, in);
    if (in.a < win0 || in.b > win0 + winn) {
        off_top = off_bottom = 0;
        if (used.b - used.a > ARC_H) {
            if (winn < (a26cv_pal ? 280 : 240)) window_whole(used);
        } else if (used.a < win0) {
            window_set(within(area.a, used.b - ARC_H, used.a), ARC_H);
        } else {
            window_set(within(area.b - ARC_H, used.b - ARC_H, used.a), ARC_H);
        }
    }
    static int since;                                       // a tall title, and a game that isn't: once, early
    if (age < 130) since = age;
    if (age - since >= 480) {
        since = age;
        small = recent.b > recent.a && recent.b - recent.a <= ARC_H ? small + 1 : 0;
        if (winn > ARC_H && !shrunk && small >= 2 && age < 2400) {
            shrunk = true;
            used = recent;
            window_set(within((area.a + area.b - ARC_H) / 2, used.b - ARC_H, used.a), ARC_H);
        }
        recent = nothing;
        off_top = off_bottom = 0;
    }
}
void a26cv_window(int *first, int *n) { *first = win0, *n = winn; }
void a26cv_hurry(int from, int to) { free_ = from, held_from = to; }
void a26cv_place(int first, int n, bool pal) {
    a26cv_hurry(0, 0);
    if (pal != a26cv_pal) {
        a26cv_pal = pal;
        colours();
    }
    window_set(first, n);
    area = used = recent = (span_t){win0, win0 + winn};
}
bool a26cv_settled(void) { return winn && age > held_from && !pal_for; }
void a26cv_line(int y, uint8_t *to) {
    if (y < TOP || y >= TOP + KEPT) memset(to, 0, A26_W);
    else {
        line_of(y, to);
        for (int x = 0; x < A26_W; x++) to[x] &= 127;
    }
}

// ---- the picture ------------------------------------------------------------------------
HOT static void merge(const uint8_t *a, const uint8_t *u, const uint8_t *v, const uint8_t *b, uint8_t *out) {
    for (int k = 0; k < A26_W; k += 4) {
        uint32_t x, y;
        memcpy(&x, u + k, 4);
        memcpy(&y, v + k, 4);
        if (x != y)
            for (int j = 0; j < 4; j++) {
                const uint8_t p = u[k + j], q = v[k + j];
                // q is a stroke (unlike both its neighbours) and p isn't: q. Else p
                out[k + j] = p == q || p != a[k + j] || q == b[k + j] ? p : q;
            }
        else memcpy(out + k, &x, 4);
    }
}

// Sprite colour a and colour b, over background bk, are one on the console: one
// of them gets the colour most like it that nothing beside it has.
static COLD void part(unsigned bk, unsigned a, unsigned b) {
    // the colours beside each, a bit a colour: over bk, and where it is the background itself
    uint32_t by[2][2][4] = {{{0}}};
    int many[2] = {0, 0};
    const unsigned pair[2] = {a, b};
    uint8_t *const m = map[bk];
    for (int r = 0; r < ARC_H; r++) {
        const int y = row_src[r];
        if (y < TOP || y >= TOP + KEPT) continue;
        const unsigned here = a26_line_bk[y];
        if (here != bk && here != a && here != b) continue;
        const uint8_t *p = a26cv_px + (y - TOP) * A26_W;
        for (int x = 9; x < A26_W; x++) {
            const unsigned c = p[x] & 127, e = p[x - 1] & 127;
            for (int i = 0; i < 2; i++) {
                if (here != bk && here != pair[i]) continue;
                uint32_t *const o = by[i][here != bk];
                if (c == pair[i]) many[i]++, o[e >> 5] |= 1u << (e & 31);
                if (e == pair[i]) o[c >> 5] |= 1u << (c & 31);
            }
        }
    }
    int least = 60000, who = -1, to = 0;
    for (int i = 0; i < 2; i++) {
        const unsigned c = pair[i];
        const uint32_t rgb = colour_of(c);
        if (c == bk || has_moved(bk, c) || bright(rgb) < 12) continue;  // (black stays black)
        const int was = MAP(m, c), at = MAP(m, bk);
        const int d = bright(rgb) - bright(colour_of(bk));
        for (int k = 1; k < 16; k++) {
            if (k == was || (k == at && differ(c, bk, bk)) || unlike(rgb, k) > unlike(rgb, was) + 18000) continue;
            int e = unlike(rgb, k) - unlike(rgb, was) / 2 + (many[i] < 20000 ? many[i] : 20000);
            const int t = bright(arc_tms_rgb[k]) - bright(arc_tms_rgb[at]);
            if ((d > 48 && t < 20) || (d < -48 && t > -20)) e += 12000;
            for (unsigned q = 0; q < 128; q++)
                if (q != c && (((by[i][0][q >> 5] >> (q & 31) & 1) && q != bk && MAP(m, q) == k && differ(c, q, bk)) ||
                               ((by[i][1][q >> 5] >> (q & 31) & 1) && MAP(map[c], q) == k && differ(c, q, c)))) e += 30000;
            if (e < least) least = e, who = i, to = k;
        }
    }
    if (who < 0) {                                          // nothing to be done
        has_moved_now(bk, a);
        has_moved_now(bk, b);
        return;
    }
    const unsigned c = pair[who];
    const uint8_t was = MAP(m, c);
    has_moved_now(bk, c);
    for (unsigned q = 0; q < 128; q++) {                    // over the other backgrounds too, so a sprite has one colour
        if (q != bk && (MAP(map[q], c) != was || MAP(map[q], q) == to || has_moved(q, c))) continue;
        map_set(q, c, (unsigned)to);
        for (int r = 0; r < ARC_H; r++)
            if (row_src[r] >= 0 && row_src[r] < A26_LINES && a26_line_bk[row_src[r]] == q) shown_bk[r] = 255;
    }
}

// Two colours that are both areas of the picture, and one on the console, or
// nearly (its two blues): one of them changes, if there's a colour for it
// that isn't in the picture already. Of two shades of one hue the light one
// gets a lighter colour of the family, or the dark one a darker. (Q*bert's
// third round: grey cubes, and light grey for a top that's done.) Only after
// a second, and a colour that has changed stays for ten at least.
static bool near_one(unsigned p, unsigned q) { return p == q || apart(arc_tms_rgb[p], arc_tms_rgb[q]) < 100; }
#define AREA  30                                            // times 4 pixels, of 30720
#define SPOT  4                                             // and enough to be somebody's colour
static COLD void colours_areas(void) {
    static const uint16_t family[] = {1 << 2 | 1 << 3 | 1 << 12, 1 << 4 | 1 << 5 | 1 << 7, 1 << 6 | 1 << 8 | 1 << 9, 1 << 10 | 1 << 11, 1 << 14 | 1 << 15};
    const unsigned bk = area_bk;
    for (int i = 0; i < 8; i++) resting[i].rest -= resting[i].rest > 0;
    const uint8_t *const m = map[bk];
    for (unsigned a = 0; a < 128; a++) {
        if (px_of[a] < AREA) continue;
        for (unsigned b = a + 1; b < 128; b++) {            // (of one hue b is the lighter one)
            if (px_of[b] < AREA || !near_one(MAP(m, a), MAP(m, b))) continue;
            if (MAP(m, a) == MAP(m, b) ? !differ(a, b, bk) : apart(colour_of(a), colour_of(b)) < 130) continue;
            const unsigned pair[2] = {a, b};
            const bool one_hue = a >> 3 == b >> 3;
            int least = 0x7fffffff, who = -1;
            unsigned to = 0;
            for (int i = 0; i < 2; i++) {
                const unsigned c = pair[i], was = MAP(m, c);
                bool rests = false;
                for (int j = 0; j < 8; j++) rests |= resting[j].rest && resting[j].c == c;
                if (rests || c == bk || bright(colour_of(c)) < 12) continue;
                unsigned fam = 0;
                for (int f = 0; f < 5; f++)
                    if (family[f] >> was & 1) fam = family[f];
                // (nothing far from what it is, and no dark colour a bright one)
                int far = unlike(colour_of(c), (int)was) + (one_hue && was >= 14 ? 5000 : 1700);
                if (far > 7000) far = 7000;
                for (unsigned k = 2; k < 16; k++) {
                    const int d = bright(arc_tms_rgb[k]) - bright(arc_tms_rgb[was]);
                    const int u = unlike(colour_of(c), (int)k);
                    if (k == was || u > far || (one_hue && (!(fam >> k & 1) || (i ? d <= 0 : d >= 0))) ||
                        (was == 1 && bright(arc_tms_rgb[k]) - bright(colour_of(c)) > 75)) continue;
                    bool taken = near_one(k, MAP(m, pair[!i]));
                    for (unsigned q = 0; q < 128 && !taken; q++) taken = q != c && px_of[q] >= SPOT && near_one(k, MAP(m, q));
                    if (!taken && u < least) least = u, who = i, to = k;
                }
            }
            if (who < 0) continue;
            if (area_a != a || area_b != b) area_a = (uint8_t)a, area_b = (uint8_t)b, area_n = 0;
            if (++area_n < 4) return;
            area_n = 0;
            const unsigned c = pair[who], was = MAP(m, c);
            resting[resting_at].c = (uint8_t)c;
            resting[resting_at].rest = 38;
            resting_at = (resting_at + 1) & 7;
            has_moved_now(bk, c);
            for (unsigned q = 0; q < 128; q++)
                if (q == bk || (MAP(map[q], c) == was && MAP(map[q], q) != to)) map_set(q, c, to);
            all_again = true;
            return;
        }
    }
    area_n = 0;
}

// an eighth of the picture's lines, looked at for sprites that can't be told
// from what's beside them
static __attribute__((noinline)) void colours_watch(void) {
    watch_at = (watch_at + 1) & 7;
    for (int r = watch_at; r < ARC_H; r += 8) {
        const int y = row_src[r];
        if (y < TOP || y >= TOP + KEPT) continue;
        const uint8_t *const p = a26cv_px + (y - TOP) * A26_W;
        if (!bk_votes) area_bk = a26_line_bk[y];
        bk_votes += a26_line_bk[y] == area_bk ? 1 : -1;
        for (int x = 8 + (r >> 3 & 3); x < A26_W; x += 4) px_of[p[x] & 127] = (uint8_t)(px_of[p[x] & 127] + (px_of[p[x] & 127] < 255));
    }
    if (watch_at == 7) {
        colours_areas();
        memset(px_of, 0, sizeof px_of);
        bk_votes = 0;
    }
    for (int r = watch_at; r < ARC_H; r += 8) {
        const int y = row_src[r];
        if (y < TOP || y >= TOP + KEPT || !a26_line_obj[y]) continue;
        const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (y - TOP) * A26_W);
        const unsigned bk = a26_line_bk[y];
        const uint8_t *const m = map[bk];
        for (int i = 3; i < A26_W / 4; i++) {
            const uint32_t w = p[i], q = w << 8 | p[i - 1] >> 24;
            if (!((w ^ q) & 0x7f7f7f7fu) || !((w | q) & 0x80808080u)) continue;
            for (int s = 0; s < 32; s += 8) {
                unsigned a = w >> s & 255, b = q >> s & 255;
                if (!((a ^ b) & 127) || !((a | b) & 128)) continue;
                a &= 127, b &= 127;
                if (MAP(m, a) != MAP(m, b)) continue;
                if (a > b) { const unsigned t = a; a = b; b = t; }
                if (!differ(a, b, bk)) continue;
                int k = 0;
                for (int j = 0; j < 16; j++) {
                    if (meet[j].n && meet[j].bk == bk && meet[j].a == a && meet[j].b == b) { k = j; break; }
                    if (meet[j].n < meet[k].n) k = j;
                }
                if (!meet[k].n || meet[k].bk != bk || meet[k].a != a || meet[k].b != b) {
                    if ((a == bk || has_moved(bk, a)) && (b == bk || has_moved(bk, b))) continue;
                    meet[k].bk = (uint8_t)bk, meet[k].a = (uint8_t)a, meet[k].b = (uint8_t)b, meet[k].n = 0;
                }
                if (++meet[k].n < 24) continue;
                meet[k].n = 0;
                part(bk, a, b);
                return;                                     // (one at a time)
            }
        }
    }
}

static int banner_left;                 // TV frames a message at the bottom stays

// More than two colours in 8 columns, which the TMS9918 can't show: the two
// that cover the most, but a sprite's colour goes before the playfield's and
// the background's, so that a shot or a thin sprite isn't lost. (col: the
// colours, src: the 2600's pixels they're from.) What's left takes the other
// one's colour, so the sprite keeps its shape.
static __attribute__((noinline)) HOT void two_of(uint8_t col[8], const uint8_t src[8]) {
    uint8_t n[16] = {0};
    uint16_t sprite = 0;
    for (int i = 0; i < 8; i++) {
        n[col[i]]++;
        if (src[i] & A26_OBJ) sprite |= (uint16_t)(1u << col[i]);
    }
    int a = 0, b = 0;
    for (int k = 1; k < 16; k++)
        if (n[k] && n[k] + (sprite >> k & 1) * 4 > (a ? n[a] + (sprite >> a & 1) * 4 : 0)) a = k;
    for (int k = 1; k < 16; k++)
        if (k != a && n[k] && n[k] + (sprite >> k & 1) * 4 > (b ? n[b] + (sprite >> b & 1) * 4 : 0)) b = k;
    const bool sa = sprite >> a & 1, sb = sprite >> b & 1;
    const uint8_t rest = (uint8_t)(sa != sb ? (sa ? b : a) : n[a] >= n[b] ? a : b);
    for (int i = 0; i < 8; i++)
        if (col[i] != a && col[i] != b) col[i] = rest;
}

// every 2nd frame or so: which lines are shown, NTSC or PAL, and which colours
void a26cv_look(void) {
    age += A26CV_EVERY;
    if (!winn || (age & (held_from < HELD && age <= held_from ? 1 : age < 80 ? 31 : 7)) == 0) window_look();
    // PAL: 50 frames a second of 312 lines, and other colours
    const bool pal = a26_lines >= 290;
    if (pal == a26cv_pal) pal_for = 0;
    else if (++pal_for >= 8) {
        a26cv_pal = pal;
        colours();
        all_again = true;
    }
    if (age > 60) colours_watch();
}

// The shape a 2600 has on a TV: its pixel is one and a half of the
// TMS9918's, so 2 columns and 1 in turns, 16 pixels to 3 cells, and the 160
// are 240 columns with a black cell at each side.
#define FIRST 1
HOT void a26cv_picture(void) {
    static uint8_t __attribute__((aligned(4))) buf[4][A26_W], merged[A26_W];
    static const uint8_t __attribute__((aligned(4))) none[A26_W];
    static const uint8_t from[3][8] = {{0, 0, 1, 2, 2, 3, 4, 4}, {5, 6, 6, 7, 8, 8, 9, 10}, {10, 11, 12, 12, 13, 14, 14, 15}};
    int have[4] = {-1, -1, -1, -1};
    static uint8_t owed;                                    // (the look is for every 2nd frame, however many pictures there are)
    if ((owed += gone) >= A26CV_EVERY) {
        owed = 0;
        a26cv_look();
    }
    const uint8_t step = gone < A26CV_EVERY ? gone : A26CV_EVERY;
    if (banner_left && (banner_left -= banner_left > step ? step : banner_left) == 0) all_again = true;
    for (int r = 0; r < ARC_H; r++) {
        if (banner_left && r >= 184) break;                 // the message's row
        const int y = row_src[r];
        const uint8_t *l = none;
        uint8_t bk = 0;
        if (y >= 0 && y < A26_LINES) {
            bk = a26_line_bk[y];
            const uint8_t *s[4];
            for (int k = row_pair[r] ? -1 : 0; k <= (row_pair[r] ? 2 : 0); k++) {
                const int q = y + k;
                if (q < TOP || q >= TOP + KEPT) {
                    s[k + 1] = none;
                    continue;
                }
                if (have[q & 3] != q) {
                    have[q & 3] = q;
                    line_of(q, buf[q & 3]);
                }
                s[k + 1] = buf[q & 3];
            }
            l = s[1];
            if (row_pair[r]) {
                merge(s[0], s[1], s[2], s[3], merged);
                l = merged;
            }
        }
        const bool all = all_again || shown_bk[r] != bk;
        shown_bk[r] = bk;
        const uint8_t *const m = map[bk];
        const unsigned base = (unsigned)((r >> 3) * 256 + (r & 7));
        bool changed = false;
        const uint32_t *p = (const uint32_t *)(const void *)l;
        uint32_t *o = (uint32_t *)(void *)shown[r];
        for (int g = 0; g < A26_W / 16; g++, p += 4, o += 4) {
            const uint32_t d0 = p[0] ^ o[0], d1 = p[1] ^ o[1], d2 = p[2] ^ o[2], d3 = p[3] ^ o[3];
            if (!(d0 | d1 | d2 | d3) && !all) continue;
            o[0] = p[0], o[1] = p[1], o[2] = p[2], o[3] = p[3];
            // which of its 3 cells: pixels 0-4, 5-10, 10-15
            const uint32_t d[3] = {d0 | (d1 & 0xff), (d1 & 0xffffff00u) | (d2 & 0xffffffu), (d2 & 0xffff0000u) | d3};
            const uint8_t *const px = (const uint8_t *)p;
            for (int k = 0; k < 3; k++) {
                if (!d[k] && !all) continue;
                const uint8_t *const f = from[k];
                uint8_t c[8];
                uint32_t seen = 0;
                for (int i = 0; i < 8; i++) {
                    const uint8_t v = px[f[i]] & 127;
                    c[i] = MAP(m, v);
                    seen |= 1u << c[i];
                }
                seen &= seen - 1;
                if (seen & (seen - 1)) {
                    uint8_t src[8];
                    for (int i = 0; i < 8; i++) src[i] = px[f[i]];
                    two_of(c, src);
                }
                arc_screen_span(&a26cv_screen, base + (unsigned)(FIRST + g * 3 + k) * 8, c);
                changed = true;
            }
        }
        if (all_again) {                                    // the sides
            static const uint8_t black[8] = {1, 1, 1, 1, 1, 1, 1, 1};
            arc_screen_span(&a26cv_screen, base, black);
            arc_screen_span(&a26cv_screen, base + 31 * 8, black);
        }
        if (changed) arc_screen_band(&a26cv_screen, (unsigned)(r >> 3));
    }
    all_again = false;
    arc_screen_done(&a26cv_screen);
}

bool a26cv_want_picture(void) {
    static bool longer;
    if (since < 255) since++;
    // (flicker as it is, with a picture every 2nd frame: 2 frames and 3 in turns, so that what's drawn in turns has its turn)
    if (since < a26cv_every + (longer && !a26cv_steady && a26cv_every > 1) || (arc_heal_busy(&heal, &a26cv_screen) && since < A26CV_SKIP)) return false;
    gone = since;
    since = 0;
    longer = !longer;
    return true;
}

// ---- the start, the text, the lists -----------------------------------------------------
void a26cv_init(void) {
    arc_screen_init(&a26cv_screen);
    arc_heal_init(&heal);
    a26snd_init(&snd);
    held_init();
    a26cv_pal = false;
}

void a26cv_start(void) {
    memset(a26cv_px, 0, sizeof a26cv_px);
    memset(hist, 0, sizeof hist);
    memset(hist_any, 0, sizeof hist_any);
    winn = age = banner_left = off_top = off_bottom = look_lines = small = 0;
    shrunk = false;
    free_ = FREE, held_from = HELD;
    for (int r = 0; r < ARC_H; r++) row_src[r] = -1;
    all_again = true;
    quiet = false;
    colours();
}

void a26cv_clear(void) {
    static const uint8_t black[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    for (unsigned a = 0; a < ARC_BYTES; a++) arc_screen_span(&a26cv_screen, a, black);
    for (unsigned b = 0; b < ARC_BYTES / 256; b++) arc_screen_band(&a26cv_screen, b);
    all_again = true;
}

void a26cv_text(int row, uint8_t colour, const char *str) {
    if (row < 0 || row >= 24) return;
    for (int cx = 0; cx < 32; cx++) {
        char ch = *str ? *str++ : ' ';
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        if (ch < 32 || ch > 95) ch = '?';
        for (int y = 0; y < 8; y++) {
            const uint8_t bits = font8[ch - 32][y];
            uint8_t c[8];
            for (int i = 0; i < 8; i++) c[i] = bits & (0x80 >> i) ? colour : 1;
            arc_screen_span(&a26cv_screen, (unsigned)(row * 256 + cx * 8 + y), c);
        }
    }
    arc_screen_band(&a26cv_screen, (unsigned)row);
    all_again = true;
}

void a26cv_banner(const char *str) {
    a26cv_text(23, 15, str);
    banner_left = 90;
}

void a26cv_quiet(bool on) { quiet = on; }

size_t a26cv_list(uint8_t *out) {
    uint8_t psg[A26SND_MAX];
    const int n = a26snd_psg(&snd, quiet, psg);
    return arc_screen_plain_list_heal(&a26cv_screen, &heal, out, psg, n, 32, 32);
}

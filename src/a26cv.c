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
static a26snd_t snd;
static arc_heal_t heal;
static bool quiet;

// ---- colours ----------------------------------------------------------------------------
uint32_t a26cv_rgb(unsigned c, bool pal) {
    static const uint32_t rgb[256] = {
#include "a26pal.inc"
    };
    return rgb[(c & 127) | (pal ? 128 : 0)];
}

// Each colour goes to the nearest of the TMS9918's 15. But there are few of
// them: a sprite can come out in its background's colour, or a score that
// was clearly brighter than its background no brighter. So each background
// has a map of its own, in which a colour clearly unlike the background's
// is another one too, and one clearly brighter (or darker) stays so.
static uint8_t map[128][64];            // (two to a byte)
#define MAP(m, c) ((m)[(c) >> 1] >> (((c) & 1) << 2) & 15)

static int bright(uint32_t c) { return (int)((c >> 16) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8; }
static int far2(uint32_t a, uint32_t b) {
    const int r = (int)(a >> 16) - (int)(b >> 16), g = (int)(a >> 8 & 255) - (int)(b >> 8 & 255), l = (int)(a & 255) - (int)(b & 255);
    return 3 * r * r + 5 * g * g + 2 * l * l;
}
// the nearest that is `by` brighter than TMS9918 colour ref (or darker), 0 if none
static uint8_t other(uint32_t rgb, int ref, int by, bool up) {
    int best = 0, d = 0x7fffffff;
    for (int k = 1; k < 16; k++) {
        const int b = bright(arc_tms_rgb[k]) - bright(arc_tms_rgb[ref]);
        if (k == ref || (up ? b < by : -b < by)) continue;
        const int e = far2(arc_tms_rgb[k], rgb);
        if (e < d) d = e, best = k;
    }
    return (uint8_t)best;
}

static void colours(bool pal) {
    uint8_t near[128];
    uint32_t rgb[128];
    for (unsigned c = 0; c < 128; c++) {
        rgb[c] = a26cv_rgb(c, pal);
        near[c] = (c & 7) == 0 ? 1 : arc_nearest(rgb[c], 0);
    }
    for (unsigned b = 0; b < 128; b++)
        for (unsigned c = 0; c < 128; c++) {
            uint8_t t = near[c];
            const int d = bright(rgb[c]) - bright(rgb[b]), e = bright(arc_tms_rgb[t]) - bright(arc_tms_rgb[near[b]]);
            const bool up = d > 0;
            uint8_t o = 0;
            if (d > 48 || d < -48) {
                if ((up ? e : -e) < 35) o = other(rgb[c], near[b], 35, up);
            } else if (t == near[b] && far2(rgb[b], rgb[c]) > 10 * 40 * 40) {
                o = other(rgb[c], near[b], 1, up);
            }
            const uint8_t v = o ? o : t;
            map[b][c >> 1] = c & 1 ? (uint8_t)(map[b][c >> 1] | v << 4) : v;
        }
}
uint8_t a26cv_colour(unsigned c, unsigned bk) { return MAP(map[bk & 127], c & 127); }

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

// line y as it's shown: 160 colours
HOT static const uint8_t *line_of(int y, uint8_t *to) {
    const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (y - TOP) * A26_W);
    uint32_t *const out = (uint32_t *)(void *)to;
    if (!hist_any[y] || !a26cv_steady) {
        for (int i = 0; i < A26_W / 4; i++) out[i] = p[i] & 0x7f7f7f7fu;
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
        out[i] = w & 0x7f7f7f7fu;
    }
    return to;
}

// ---- the lines shown --------------------------------------------------------------------
// The games choose how many lines they draw and where. The window is the
// lines with something on them, and for the first seconds it follows them.
// After that it only grows, so that the picture doesn't jump. 192 lines or
// fewer are shown one for one in the middle. With more, plain ones at the
// top and bottom go first. If that isn't enough, some pairs of lines become
// one, by lib/scalen's rule, which keeps strokes a line thin.
static int full0, full1, busy0, busy1;  // the lines that aren't black, and those with more than one colour
static int age;                         // frames since the start
static int row_src[ARC_H];              // each row's line, -1 none
static uint8_t row_pair[ARC_H];
static int win0, winn;
static bool all_again;
static uint8_t shown[ARC_H][A26_W];     // what each row was made from
static uint8_t shown_bk[ARC_H];

static void window_reset(void) {
    full0 = busy0 = A26_LINES;
    full1 = busy1 = 0;
}

static void window_look(void) {
    const int n = a26_lines < TOP + KEPT ? a26_lines : TOP + KEPT;
    const int f0 = full0, f1 = full1, b0 = busy0, b1 = busy1;
    for (int y = TOP; y < n; y++) {
        if (a26_blank[y] || (y >= busy0 && y < busy1)) continue;
        const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (y - TOP) * A26_W);
        uint32_t w = p[4] & 0x7f7f7f7fu, d = w ^ (w & 0x7f) * 0x01010101u;
        for (int i = 5; i < A26_W / 4; i++) d |= (p[i] ^ w) & 0x7f7f7f7fu;      // (not the first 8 pixels: a late HMOVE's black)
        if (d) {
            if (y < busy0) busy0 = y;
            if (y >= busy1) busy1 = y + 1;
        } else if (!w) {
            continue;
        }
        if (y < full0) full0 = y;
        if (y >= full1) full1 = y + 1;
    }
    if (winn && age > 480 && f0 == full0 && f1 == full1 && b0 == busy0 && b1 == busy1) return;
    if (full1 <= full0) return;
    const int most = a26cv_pal ? 280 : 240;
    int a = full0, m = full1 - full0;
    if (m > ARC_H) {
        if (busy1 - busy0 <= ARC_H) {                       // plain lines at the edges go
            a = busy1 > busy0 ? (busy0 + busy1) / 2 - ARC_H / 2 : a;
            if (a > full1 - ARC_H) a = full1 - ARC_H;
            if (a < full0) a = full0;
            m = ARC_H;
        } else {
            a = busy0;
            m = busy1 - busy0;
            if (m > most) m = most;
        }
    }
    if (winn && a == win0 && m == winn && (m <= ARC_H || age > 480)) return;
    win0 = a;
    winn = m;
    for (int r = 0; r < ARC_H; r++) row_src[r] = -1, row_pair[r] = 0;
    // the pairs that become one: one in each of m - 192 equal parts, the two
    // lines most alike there
    const int pairs = m > ARC_H ? m - ARC_H : 0;
    int y = a, pair = 0;
    for (int r = pairs ? 0 : (ARC_H - m) / 2; r < ARC_H && y < a + m; r++) {
        static int at;
        if (pair < pairs && y == a + pair * m / pairs) {
            const int end = a + (pair + 1) * m / pairs - 1;
            int least = 1000;
            for (int q = y; q < end; q++) {
                const uint32_t *p = (const uint32_t *)(const void *)(a26cv_px + (q - TOP) * A26_W);
                int n1 = 0;
                for (int i = 0; i < A26_W / 4; i++) n1 += p[i] != p[i + A26_W / 4];
                n1 = 8 * n1 + (q - (y + end) / 2 < 0 ? (y + end) / 2 - q : q - (y + end) / 2) / 4;
                if (n1 < least) least = n1, at = q;
            }
            pair++;
        }
        row_src[r] = y;
        row_pair[r] = pairs && y == at;
        y += row_pair[r] ? 2 : 1;
    }
}
void a26cv_window(int *first, int *n) { *first = win0, *n = winn; }
void a26cv_line(int y, uint8_t *to) {
    if (y < TOP || y >= TOP + KEPT) memset(to, 0, A26_W);
    else line_of(y, to);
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

static int banner_left;                 // TV frames a message at the bottom stays

HOT void a26cv_picture(void) {
    static uint8_t __attribute__((aligned(4))) buf[4][A26_W], merged[A26_W];
    static const uint8_t none[A26_W];
    int have[4] = {-1, -1, -1, -1};
    age += A26CV_EVERY;
    // (its extent is taken again in the first seconds, as the title goes and the game comes)
    if (age == 30 || age == 90 || age == 240 || age == 480) window_reset();
    if (age < 480 ? !winn || (age & 31) == 28 : (age & 7) == 0) window_look();
    // PAL: 50 frames a second of 312 lines, and other colours
    static int pal_for;
    const bool pal = a26_lines >= 290;
    if (pal == a26cv_pal) pal_for = 0;
    else if (++pal_for >= 8) {
        a26cv_pal = pal;
        colours(pal);
        all_again = true;
    }
    if (banner_left && (banner_left -= banner_left > A26CV_EVERY ? A26CV_EVERY : banner_left) == 0) all_again = true;
    for (int r = 0; r < ARC_H; r++) {
        if (banner_left && r >= 184) break;                 // the message's row
        const int y = row_src[r];
        const uint8_t *l = none;
        uint8_t bk = 0;
        if (y >= 0) {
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
        uint8_t *const was = shown[r];
        shown_bk[r] = bk;
        const uint8_t *const m = map[bk];
        const unsigned base = (unsigned)((r >> 3) * 256 + (r & 7));
        bool changed = false;
        for (int cx = 0; cx < 32; cx++) {                   // 5 pixels to 8 columns: 2 1 2 1 2
            const uint8_t *const p = l + 5 * cx;
            uint8_t *const o = was + 5 * cx;
            uint32_t a, b;
            memcpy(&a, p, 4);
            memcpy(&b, o, 4);
            if (a == b && p[4] == o[4] && !all) continue;
            memcpy(o, &a, 4);
            o[4] = p[4];
            uint8_t c[8];
            c[0] = c[1] = MAP(m, p[0]);
            c[2] = MAP(m, p[1]);
            c[3] = c[4] = MAP(m, p[2]);
            c[5] = MAP(m, p[3]);
            c[6] = c[7] = MAP(m, p[4]);
            arc_screen_span(&a26cv_screen, base + (unsigned)cx * 8, c);
            changed = true;
        }
        if (changed) arc_screen_band(&a26cv_screen, (unsigned)(r >> 3));
    }
    all_again = false;
    arc_screen_done(&a26cv_screen);
}

bool a26cv_want_picture(void) {
    static uint8_t since;
    static bool longer;
    if (since < 255) since++;
    // (flicker as it is: 2 frames and 3 in turns, so that what's drawn in turns has its turn)
    if (since < A26CV_EVERY + (longer && !a26cv_steady) || (arc_heal_busy(&heal, &a26cv_screen) && since < A26CV_SKIP)) return false;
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
    colours(false);
}

void a26cv_start(void) {
    memset(a26cv_px, 0, sizeof a26cv_px);
    memset(hist, 0, sizeof hist);
    memset(hist_any, 0, sizeof hist_any);
    window_reset();
    winn = age = banner_left = 0;
    for (int r = 0; r < ARC_H; r++) row_src[r] = -1;
    all_again = true;
    quiet = false;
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

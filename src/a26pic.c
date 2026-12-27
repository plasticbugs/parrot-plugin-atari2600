// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26pic.c -- see a26pic.h.
#include "a26pic.h"

#include <string.h>

const pic_size_t pic_sizes[PIC_SIZES] = {{128, 96, 0}, {192, 144, 3072}, {72, 56, 10240}};

typedef uint32_t line_t[A26_W / 4];

// line y of the frame on now, in the TMS9918's colours
static void line_now(int y, uint8_t *to) {
    line_t l;
    a26cv_line(y, (uint8_t *)l);
    const uint8_t bk = y < A26_LINES ? a26_line_bk[y] : 0, *const p = (const uint8_t *)l;
    int was = -1;
    uint8_t c = 0;
    for (int x = 0; x < A26_W; x++) {
        if (p[x] != was) {
            was = p[x];
            c = (uint8_t)(a26cv_colour(p[x], bk) | (p[x] == bk ? 0 : PIC_FRONT));
        }
        to[x] = c;
    }
}

bool pic_any(void) {
    line_t l;
    int first, n, other = 0, was = -1;
    a26cv_window(&first, &n);
    for (int y = 0; y < n; y += 2) {
        a26cv_line(first + y, (uint8_t *)l);
        const uint8_t *const p = (const uint8_t *)l;
        if (was < 0) was = p[8];
        for (int x = 8; x < A26_W; x++) other += p[x] != was;
        if (other >= 12) return true;
    }
    return false;
}

// changes of colour along the lines and down them, and the number of colours
int pic_score(void) {
    line_t buf[2];
    uint16_t count[128];
    int first, n, detail = 0, colours = 0;
    a26cv_window(&first, &n);
    memset(count, 0, sizeof count);
    if (n > PIC_LINES) n = PIC_LINES;
    for (int y = 0; y < n; y++) {
        uint8_t *const p = (uint8_t *)buf[y & 1];
        const uint8_t *const up = (const uint8_t *)buf[~y & 1];
        a26cv_line(first + y, p);
        for (int x = 8; x < A26_W; x++) {
            count[p[x] & 127]++;
            detail += p[x] != p[x - 1];
            if (y) detail += p[x] != up[x];
        }
    }
    for (int c = 0; c < 128; c++) colours += count[c] >= 12;
    if (detail > 3500) detail = 3500 - (detail - 3500) / 2;     // (more is noise)
    if (detail < 0) detail = 0;
    return colours < 2 ? 0 : detail + 250 * (colours > 9 ? 9 : colours);
}

void pic_take(pic_frame_t *f) {
    int first, n;
    a26cv_window(&first, &n);
    f->n = (uint32_t)(n > PIC_LINES ? PIC_LINES : n);
    f->first = first;
    f->pal = a26cv_pal;
    f->all = n;
    for (int y = 0; y < (int)f->n; y++) {
        line_t l;
        line_now(first + y, (uint8_t *)l);
        memcpy(f->px[y], l, A26_W);
    }
}

// ---- a size ------------------------------------------------------------------------------
static uint32_t apart(unsigned a, unsigned b) {
    static uint16_t t[16][16];                              // (in 16ths)
    if (!t[1][15])
        for (int i = 0; i < 16; i++)
            for (int j = 0; j < 16; j++) {
                const uint32_t p = arc_tms_rgb[i], q = arc_tms_rgb[j];
                const int r = (int)(p >> 16) - (int)(q >> 16), g = (int)(p >> 8 & 255) - (int)(q >> 8 & 255), l = (int)(p & 255) - (int)(q & 255);
                t[i][j] = (uint16_t)((3 * r * r + 5 * g * g + 2 * l * l) / 16);
            }
    return t[a][b];
}

// 8 pixels in the two colours that suit them best
static void pair(const uint8_t *p, uint8_t *pattern, uint8_t *colour) {
    uint8_t c[8], n[8], k = 0;
    for (int i = 0; i < 8; i++) {
        int j = 0;
        while (j < k && c[j] != p[i]) j++;
        if (j == k) c[k] = p[i], n[k++] = 0;
        n[j]++;
    }
    int bi = 0, bj = k > 1;
    if (k > 2) {
        uint32_t least = 0xffffffffu;
        for (int i = 0; i < k; i++)
            for (int j = i + 1; j < k; j++) {
                uint32_t sum = 0;
                for (int q = 0; q < k; q++) {
                    const uint32_t a = apart(c[q], c[i]), b = apart(c[q], c[j]);
                    sum += n[q] * (a < b ? a : b);
                }
                if (sum < least) least = sum, bi = i, bj = j;
            }
    }
    uint8_t bits = 0;
    for (int i = 0; i < 8; i++)
        if (p[i] == c[bi] || (p[i] != c[bj] && apart(p[i], c[bi]) < apart(p[i], c[bj]))) bits |= (uint8_t)(0x80 >> i);
    *pattern = bits;
    *colour = (uint8_t)(c[bi] << 4 | c[bj]);
}

void pic_strip(const pic_frame_t *f, int size, int row, uint8_t *out) {
    // (the shape on the TV: 15/16 of the box, black at the sides)
    const int box = pic_sizes[size].w, h = pic_sizes[size].h, w = (box * 15 / 16 + 1) & ~3, side = (box - w) / 2;
    int first = 0, n = 0;
    if (f) n = (int)f->n;
    else a26cv_window(&first, &n);
    if (n > PIC_LINES) n = PIC_LINES;
    const int all = n > ARC_H ? n : ARC_H, top = (all - n) / 2;
    line_t src[4], t;
    int have[4] = {-1, -1, -1, -1};
    for (int j = 0; j < 8; j++) {
        const int y = row * 8 + j, y0 = y * all / h - top, y1 = ((y + 1) * all + h - 1) / h - top;
        // the lines under it (4 at most), as they are kept
        const uint8_t *l[4];
        int ls = 0;
        for (int v = y0; v < y1 && ls < 4; v++) {
            uint8_t *const s = (uint8_t *)src[v & 3];
            if (have[v & 3] != v) {
                have[v & 3] = v;
                if (v < 0 || v >= n) memset(s, ARC_BLACK, A26_W);
                else if (f) memcpy(s, f->px[v], A26_W);
                else line_now(first + v, s);
            }
            l[ls++] = s;
        }
        // each pixel under it has a vote, and one that isn't the background has nearly two: thin things stay
        uint8_t *const to = (uint8_t *)t;
        uint8_t line[192];
        uint8_t *const all_o = w > A26_W ? line : to, *const o = all_o + side;
        memset(all_o, ARC_BLACK, (size_t)box);
        for (int x = 0, x0 = 0; x < w; x++) {
            const int x1 = ((x + 1) * A26_W + w - 1) / w;
            const uint8_t c0 = l[0][x0];
            bool same = true;
            for (int k = 0; k < ls; k++)
                for (int u = x0; u < x1; u++) same &= l[k][u] == c0;
            if (same) {
                o[x] = c0 & 15;
            } else {
                uint8_t votes[16] = {0};
                int win = 1;
                for (int k = 0; k < ls; k++)
                    for (int u = x0; u < x1; u++) votes[l[k][u] & 15] = (uint8_t)(votes[l[k][u] & 15] + (l[k][u] & PIC_FRONT ? 9 : 5));
                for (int c = 1; c < 16; c++)
                    if (votes[c] > votes[win]) win = c;
                o[x] = (uint8_t)win;
            }
            x0 = (x + 1) * A26_W / w;
        }
        for (int cx = 0; cx < box / 8; cx++) pair(all_o + cx * 8, &out[cx * 16 + j], &out[cx * 16 + 8 + j]);
    }
}

static uint8_t place_check(const uint8_t *p) { return (uint8_t)(0x5a + p[2] * 3 + p[3] * 5 + p[4] * 7 + p[5] * 11); }
bool pic_place(const uint8_t *p) {
    if (p[0] != 'P' || p[1] != 'L' || p[6] != place_check(p) || p[7] + p[6] != 255) return false;
    a26cv_place(p[2], p[3] | p[4] << 8, p[5]);
    return true;
}
void pic_encode(const pic_frame_t *f, int strip, uint8_t *pic) {
    int size = 0;
    if (!strip) {
        uint8_t *const p = pic + PIC_PLACE;
        p[0] = 'P', p[1] = 'L', p[2] = (uint8_t)f->first, p[3] = (uint8_t)f->all, p[4] = (uint8_t)(f->all >> 8), p[5] = f->pal;
        p[6] = place_check(p), p[7] = (uint8_t)~p[6];
    }
    while (strip >= pic_sizes[size].h / 8) strip -= pic_sizes[size++].h / 8;
    pic_strip(f, size, strip, pic + pic_sizes[size].at + strip * pic_sizes[size].w * 2);
}

// ---- the player ---------------------------------------------------------------------------
#define WATCH 240               // frames left alone (a demonstration, or a title)
#define MOST  1020              // and in all
#define EVERY 20

#define START 30                // frames a game gets before Reset when its title is left out
#define LONG  2400              // the longest it plays without Reset

void picm_start(picm_t *m, pic_frame_t *keep, int again) {
    *m = (picm_t){.keep = keep, .choosing = keep, .again = again};
}
void picm_skip(picm_t *m) { m->frame = WATCH - START; }

// How much of the picture has another shape than at the last call, in bands of
// 8 lines (a colour that cycles while a game waits is no change)
static int changed(picm_t *m) {
    line_t l;
    int first, n, d = 0;
    a26cv_window(&first, &n);
    for (int k = 0; k < PIC_LINES / 8; k++) {
        uint32_t h = 0;
        for (int y = k * 8; y < k * 8 + 8 && y < n; y++) {
            a26cv_line(first + y, (uint8_t *)l);
            const uint8_t *const p = (const uint8_t *)l;
            h = h * 31 + 1;
            for (int x = 9; x < A26_W; x++)
                if (p[x] != p[x - 1]) h = h * 31 + (uint32_t)x;
        }
        h ^= h >> 16;
        d += m->bands[k] != (uint16_t)h;
        m->bands[k] = (uint16_t)h;
    }
    return d;
}

bool picm_step(picm_t *m) {
    static const uint8_t way[8] = {A26_RIGHT, 0, A26_UP, A26_RIGHT, A26_LEFT, 0, A26_DOWN, A26_LEFT};
    const int f = m->frame++, p = f - WATCH;
    memset(&a26_in, 0, sizeof a26_in);
    a26_in.console = A26_COLOUR | (p >= 0 && p < 6 ? A26_RESET : 0);
    if (p > 30) {
        a26_in.joy[0] = way[(p / 24 + 3 * m->again) & 7] | (p % 40 < 8 ? A26_FIRE : 0);
        // (some games start with the button, some with a turn of the paddle)
        a26_in.paddle_fire[0] = p % 40 < 8;
    }
    a26_in.ctl[0] = a26_in.ctl[1] = a26_guess_ctl();
    memset(a26_in.paddle, 128, sizeof a26_in.paddle);
    a26_frame();
    a26cv_frame();
    if (f & 1) a26cv_look();
    if (a26_jammed) return m->choosing = false;
    if (f % EVERY != EVERY - 1) return true;
    if (m->choosing) {
        if (a26cv_settled() && f >= (m->again ? WATCH + 60 * (m->again % 6) : 100)) {
            const int s = pic_score() * (p > 60 ? 5 : 4) / 4;   // (a game being played, rather than its title)
            if (s > m->best) {
                if (s > m->best + m->best / 32) m->last_better = f;
                m->best = s;
                pic_take(m->keep);
            }
            // enough: a good one, and nothing better for 3 seconds of play
            if (p > 240 && m->best >= PIC_GOOD && f - m->last_better > 180) m->choosing = false;
        }
        if (m->frame >= MOST) m->choosing = false;
        return true;
    }
    // It's over, or it waits for something: Reset, and other moves. When that
    // doesn't help, it waits longer each time, so the picture doesn't jump.
    m->same = changed(m) > 1 ? 0 : m->same + EVERY;
    if (p > 1200) m->dull = 0;
    if (p > 0 && (m->same >= 240 << m->dull || p > LONG)) {
        if (m->same && m->dull < 3) m->dull++;
        m->same = 0;
        m->again++;
        m->frame = WATCH;
    }
    return true;
}

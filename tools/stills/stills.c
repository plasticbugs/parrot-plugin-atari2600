// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// stills.c -- makes the game browser's picture file from your own games.
// Each game runs in this plugin's emulator, first left alone and then with
// Reset pressed and a player who moves about. The frame with the most on it
// is kept, in three sizes, as the ColecoVision shows it.
//
//   stills OUT.PIC GAME...       (tools/stills/stills.sh builds and runs it)
//   stills --watch GAME...       what each game shows by itself after 1, 3 and 10 s
//
// The file, all little-endian:
//   0   "A26PICS1"
//   8   u32 the number of pictures, u32 the bytes of a picture, u32 where the first is, u32 0
//   24  the games' CRC-32s, u32 each, in rising order
//   then the pictures in the same order, each: 128x96, 192x144 and 72x56.
//   A size is its rows of 8x8 cells: 8 bytes of pattern and 8 of colour for each cell.
// So a game's picture is one search in memory and one read from the card.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "a26cv.h"

typedef struct { int w, h; } size2_t;
static const size2_t sizes[3] = {{128, 96}, {192, 144}, {72, 56}};
#define PICTURE (((128 * 96 + 192 * 144 + 72 * 56) / 4 + 511) / 512 * 512)

static uint8_t rom[A26_ROM_MAX + 1], work[A26_WORK], list[4096];
static struct { uint8_t px[256][A26_W], bk[256]; int n; } now, best;

static void take(void) {                                    // the lines shown now
    static uint32_t line[A26_W / 4];
    int first, n;
    a26cv_window(&first, &n);
    now.n = n > 256 ? 256 : n;
    for (int y = 0; y < now.n; y++) {
        a26cv_line(first + y, (uint8_t *)line);
        memcpy(now.px[y], line, A26_W);
        now.bk[y] = first + y < A26_LINES ? a26_line_bk[first + y] : 0;
    }
}

// how much there is to see: changes of colour along the lines and down them, and the number of colours
static int seen_colours, seen_detail;
static int worth(void) {
    static int count[128];
    int detail = 0, colours = 0;
    memset(count, 0, sizeof count);
    for (int y = 0; y < now.n; y++)
        for (int x = 8; x < A26_W; x++) {
            count[now.px[y][x]]++;
            detail += now.px[y][x] != now.px[y][x - 1];
            if (y) detail += now.px[y][x] != now.px[y - 1][x];
        }
    for (int c = 0; c < 128; c++) colours += count[c] >= 12;
    seen_colours = colours;
    seen_detail = detail;
    if (detail > 3500) detail = 3500 - (detail - 3500) / 2;  // (more is noise)
    if (detail < 0) detail = 0;
    return colours < 2 ? 0 : detail + 250 * (colours > 9 ? 9 : colours);
}

static void step(int f, bool play) {
    a26_in.console = A26_COLOUR | (play && f >= 60 && f < 66 ? A26_RESET : 0);
    a26_in.joy[0] = 0;
    if (play && f > 90) {
        static const uint8_t way[8] = {A26_RIGHT, 0, A26_UP, A26_RIGHT, A26_LEFT, 0, A26_DOWN, A26_LEFT};
        a26_in.joy[0] = way[f / 24 & 7] | (f % 40 < 8 ? A26_FIRE : 0);
    }
    a26_in.ctl[0] = a26_in.ctl[1] = a26_guess_ctl();
    memset(a26_in.paddle, 128, sizeof a26_in.paddle);
    a26_in.paddle_fire[0] = a26_in.joy[0] & A26_FIRE;
    a26_frame();
    a26cv_frame();
    a26cv_list(list);
    if (a26cv_want_picture()) a26cv_picture();
}

static const char *start(const char *path, uint32_t *crc) {
    FILE *const f = fopen(path, "rb");
    if (!f) return "can't open it";
    const size_t n = fread(rom, 1, sizeof rom, f);
    fclose(f);
    if (n > A26_ROM_MAX) return "too big";
    const char *const e = a26_load(rom, (uint32_t)n, work);
    *crc = a26_crc32(rom, (uint32_t)n);
    memset(&a26_in, 0, sizeof a26_in);
    a26cv_init();
    a26cv_start();
    a26_out = a26cv_px;
    return e;
}

static int far2(unsigned a, unsigned b) {
    const uint32_t p = arc_tms_rgb[a], q = arc_tms_rgb[b];
    const int r = (int)(p >> 16) - (int)(q >> 16), g = (int)(p >> 8 & 255) - (int)(q >> 8 & 255), l = (int)(p & 255) - (int)(q & 255);
    return 3 * r * r + 5 * g * g + 2 * l * l;
}

// the best frame as w x h, two colours to each 8 pixels
static uint8_t *shrink(int w, int h, uint8_t *out) {
    static uint8_t t[144][192];
    const int all = best.n > 192 ? best.n : 192, top = (all - best.n) / 2;
    for (int y = 0; y < h; y++) {
        const int y0 = y * all / h - top, y1 = ((y + 1) * all + h - 1) / h - top;
        for (int x = 0; x < w; x++) {
            const int x0 = x * A26_W / w, x1 = ((x + 1) * A26_W + w - 1) / w;
            // each pixel under it has a vote, and one that isn't the background has two: thin things stay
            int votes[16] = {0}, win = 1;
            for (int v = y0; v < y1; v++)
                for (int u = x0; u < x1 && u < A26_W; u++) {
                    const bool in = v >= 0 && v < best.n;
                    const uint8_t c = in ? best.px[v][u] : 0, bk = in ? best.bk[v] : 0;
                    votes[a26cv_colour(c, bk)] += c == bk ? 5 : 9;
                }
            for (int c = 1; c < 16; c++)
                if (votes[c] > votes[win]) win = c;
            t[y][x] = (uint8_t)win;
        }
    }
    for (int cy = 0; cy < h / 8; cy++)
        for (int cx = 0; cx < w / 8; cx++, out += 16)
            for (int y = 0; y < 8; y++) {
                const uint8_t *const p = t[cy * 8 + y] + cx * 8;
                int least = 0x7fffffff;
                for (int i = 0; i < 8; i++)
                    for (int j = i; j < 8; j++) {
                        int sum = 0;
                        uint8_t bits = 0;
                        for (int k = 0; k < 8; k++) {
                            const int a = far2(p[k], p[i]), b = far2(p[k], p[j]);
                            sum += a < b ? a : b;
                            if (a < b) bits |= (uint8_t)(0x80 >> k);
                        }
                        if (sum < least) least = sum, out[y] = bits, out[8 + y] = (uint8_t)(p[i] << 4 | p[j]);
                    }
            }
    return out;
}

typedef struct { uint32_t crc; uint8_t *data; } pic_t;
static int by_crc(const void *a, const void *b) {
    const uint32_t x = ((const pic_t *)a)->crc, y = ((const pic_t *)b)->crc;
    return x < y ? -1 : x > y;
}
static void u32(FILE *f, uint32_t v) {
    for (int k = 0; k < 4; k++) fputc((int)(v >> 8 * k & 255), f);
}

static int watch(int n, char **files) {
    for (int g = 0; g < n; g++) {
        uint32_t crc;
        const char *const e = start(files[g], &crc);
        printf("%08x", (unsigned)crc);
        for (int f = 0; f < 600 && !e; f++) {
            step(f, false);
            if (f == 59 || f == 179 || f == 599) {
                take();
                worth();
                printf("\t%d %d", seen_colours, seen_detail);
            }
        }
        printf("\t%s\n", e ? e : files[g]);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 2 && !strcmp(argv[1], "--watch")) return watch(argc - 2, argv + 2);
    if (argc < 3) {
        fprintf(stderr, "stills OUT.PIC GAME...\nstills --watch GAME...\n");
        return 2;
    }
    pic_t *const pics = calloc((size_t)argc, sizeof *pics);
    int n = 0;
    for (int g = 2; g < argc; g++) {
        uint32_t crc;
        const char *e = start(argv[g], &crc);
        int k = 0;
        while (k < n && pics[k].crc != crc) k++;
        if (!e && k < n) continue;                          // (the same game again)
        int most = -1;
        for (int play = 0; play < 2 && !e; play++) {
            if (play) start(argv[g], &crc);
            for (int f = 0; f < 1200; f++) {
                step(f, play);
                if (f < 120 || f % 30 != 29) continue;
                take();
                const int s = worth() * (play ? 5 : 4);     // (a game being played, rather than its title)
                if (s > most) most = s, best = now;
            }
        }
        if (!e && most <= 0) e = "nothing to see";
        if (e) {
            printf("no picture (%s): %s\n", e, argv[g]);
            continue;
        }
        pics[n].crc = crc;
        pics[n].data = calloc(1, PICTURE);
        uint8_t *to = pics[n++].data;
        for (int k2 = 0; k2 < 3; k2++) to = shrink(sizes[k2].w, sizes[k2].h, to);
    }
    qsort(pics, (size_t)n, sizeof *pics, by_crc);
    FILE *const f = fopen(argv[1], "wb");
    if (!f) {
        perror(argv[1]);
        return 1;
    }
    const uint32_t first = (24 + 4 * (uint32_t)n + 511) / 512 * 512;
    fwrite("A26PICS1", 1, 8, f);
    u32(f, (uint32_t)n), u32(f, PICTURE), u32(f, first), u32(f, 0);
    for (int k = 0; k < n; k++) u32(f, pics[k].crc);
    while (ftell(f) < (long)first) fputc(0, f);
    for (int k = 0; k < n; k++) fwrite(pics[k].data, 1, PICTURE, f);
    fclose(f);
    printf("%d pictures of %d bytes, %u in all\n", n, PICTURE, (unsigned)(first + (uint32_t)n * PICTURE));
    return 0;
}

// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26brow.c -- the game browser: three views (a list with a picture, one big
// picture, a grid of six), favorites, a filter, a jump by letter. A game
// without a picture runs by itself where its picture goes, silently, until
// a26pic.c has found a frame to keep. When nobody touches the controls, the
// other games get theirs, one at a time.
#include <stdio.h>
#include <string.h>

#include "a26main.h"
#include "cvfont.h"
#include "cvframes.h"

enum { BLACK = 1, GREEN = 2, BLUE = 4, CYAN = 7, RED = 9, YELLOW = 10, PALE = 11, GRAY = 14, WHITE = 15 };
enum { V_LIST, V_BIG, V_GRID, VIEWS };
enum { F_ALL, F_FAV, F_PLAYED, FILTERS };
#define ROWS 16
#define REST 15                 // TV frames the cursor rests before the game starts
#define IDLE 180                // and before the other games' pictures are made

// ---- the screen -----------------------------------------------------------------------------
// drawn in the PSRAM, a byte a pixel, and sent by the part that changed
static uint8_t *scr;

static void rect(int x, int y, int w, int h, uint8_t c) {
    for (int j = y; j < y + h; j++) memset(scr + j * ARC_W + x, c, (size_t)w);
}
static void push(int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++) {
        for (int cx = x >> 3; cx < (x + w + 7) >> 3; cx++) {
            uint32_t p[2];
            memcpy(p, scr + j * ARC_W + cx * 8, 8);
            arc_screen_span(&a26cv_screen, (unsigned)((j >> 3) * 256 + cx * 8 + (j & 7)), (const uint8_t *)p);
        }
        if ((j & 7) == 7 || j == y + h - 1) {
            arc_screen_band(&a26cv_screen, (unsigned)(j >> 3));
            feed();
        }
    }
    arc_screen_done(&a26cv_screen);
}
static void text(int x, int y, int cols, const char *s, uint8_t fg, uint8_t bg) {
    for (; cols--; x += 6) {
        int ch = *s ? (uint8_t)*s++ : ' ';
        if (ch < 32 || ch > 126) ch = '?';
        for (int j = 0; j < 8; j++) {
            const uint8_t b = cvfont[ch - 32][j];
            uint8_t *const p = scr + (y + j) * ARC_W + x;
            for (int i = 0; i < 6; i++) p[i] = b & (0x80 >> i) ? fg : bg;
        }
    }
}
static void centre(int x, int w, int y, const char *s, uint8_t fg) {
    int n = (int)strlen(s);
    if (n > w / 6) n = w / 6;
    text(x + (w - n * 6) / 2, y, n, s, fg, BLACK);
}
static void star(int x, int y, uint8_t fg) {
    static const uint8_t bits[8] = {0x10, 0x10, 0x7c, 0x38, 0x38, 0x6c, 0x44, 0};
    for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++)
            if (bits[j] & (0x80 >> i)) scr[(y + j) * ARC_W + x + i] = fg;
}
// n cells of a row of a picture's cells, from cell cx0
static void cells(const uint8_t *p, int cx0, int n, int x, int y) {
    p += cx0 * 16;
    for (int cx = 0; cx < n; cx++, p += 16, x += 8)
        for (int j = 0; j < 8; j++) {
            const uint8_t bits = p[j], fg = p[8 + j] >> 4, bg = p[8 + j] & 15;
            uint8_t *const to = scr + (y + j) * ARC_W + x;
            for (int i = 0; i < 8; i++) to[i] = bits & (0x80 >> i) ? fg : bg;
        }
}

// ---- the games shown --------------------------------------------------------------------------
static uint16_t *vis;                       // the filter's games, by title (in the PSRAM)
static int nvis, cur, top;                  // the cursor, the list's first row
static uint8_t done[LIB_MAX / 8 + 1];       // tried since the start: not again by itself
static uint32_t still;                      // TV frames since the last button
static int toast_left;
static uint8_t *pic_buf;                    // a picture's room, in the PSRAM

static bool is_done(int k) { return done[k >> 3] >> (k & 7) & 1; }
static void set_done(int k, bool on) {
    done[k >> 3] = (uint8_t)((done[k >> 3] & ~(1u << (k & 7))) | (unsigned)on << (k & 7));
}
static const lib_game_t *at(int i) { return lib_game(vis[i]); }

static int filter_count(int f) {
    int n = 0;
    for (int k = 0; k < lib_n; k++) {
        if ((k & 31) == 0) feed();
        const unsigned w = f == F_ALL ? 0 : st_flags(lib_game(k)->crc);
        if (f == F_ALL || (f == F_FAV && w & ST_FAV) || (f == F_PLAYED && w & ST_PLAYED)) vis[n++] = (uint16_t)k;
    }
    return n;
}
// the filter's games again, the cursor on game k or the next one there is
static void filter(int k) {
    nvis = filter_count(st_set.filter);
    if (!nvis) st_set.filter = F_ALL, nvis = filter_count(F_ALL);
    cur = 0;
    while (cur < nvis - 1 && vis[cur] < k) cur++;
    top = cur - ROWS / 2;
}

// ---- the views --------------------------------------------------------------------------------
static const int sizes[VIEWS] = {PIC_LIST, PIC_BIG, PIC_CELL};
// where game vis[i]'s picture is on the screen; false: it isn't
static bool place(int i, int *x, int *y) {
    if (st_set.view == V_GRID) {
        const int k = i - cur / 6 * 6;
        *x = 8 + k % 3 * 80;
        *y = 8 + k / 3 * 80;
        return k >= 0 && k < 6;
    }
    *x = st_set.view == V_LIST ? 120 : 32;
    *y = st_set.view == V_LIST ? 24 : 8;
    return i == cur;
}
// the picture of vis[i] (part of it), or what stands for it
static void picture(int i, int x, int y, int cx0, int n) {
    const int size = sizes[st_set.view], w = pic_sizes[size].w, h = pic_sizes[size].h;
    const uint32_t crc = at(i)->crc;
    const int k = st_find(crc);
    if (k >= 0 && st_read(k, size, pic_buf)) {
        for (int cy = 0; cy < h / 8; cy++) cells(pic_buf + cy * w * 2, cx0, n, x, y + cy * 8);
        return;
    }
    const bool none = st_flags(crc) & ST_NOPIC;
    rect(x, y, n * 8, h, none ? GRAY : BLUE);
    rect(x + (cx0 ? 0 : 8), y + 8, n * 8 - (cx0 ? 8 : cx0 + n < w / 8 ? 8 : 16), h - 16, BLACK);
    if (none && n == w / 8) centre(x + 8, w - 16, y + h / 2 - 4, "No picture", GRAY);
}
static void name_line(int i, char *to, int max) { lib_title(at(i), to, max); }

static void about(int y, int x, int w) {
    char b[48];
    const lib_game_t *const g = at(cur);
    snprintf(b, sizeof b, "%s%s%s", lib_maker(g), *lib_year(g) ? "  " : "", lib_year(g));
    centre(x, w, y, b, CYAN);
}
static void help(void) {
    rect(0, 180, ARC_W, 12, BLACK);
    if (st_set.view != V_BIG) {
        text(8, 184, 40, "1 View 2 Star 3 Filter 4 Letter 0 Photo", GRAY, BLACK);
        return;
    }
    const int at_letter = lib_letter(vis[cur]);
    for (int i = 0; i < 27; i++) {
        const char s[2] = {i ? (char)('A' + i - 1) : '#', 0};
        const uint8_t bg = i == at_letter ? BLUE : BLACK;
        rect(16 + i * 8, 180, 8, 8, bg);
        text(17 + i * 8, 180, 1, s, i == at_letter ? WHITE : GRAY, bg);
    }
}
static void toast(const char *s) {
    rect(0, 180, ARC_W, 12, BLACK);
    text(8, 184, 40, s, PALE, BLACK);
    push(0, 180, ARC_W, 12);
    toast_left = 90;
}
#define COLS 18
static void row(int i, int from) {                          // the list's row, its name from a letter on
    char b[96];
    const int y = 22 + (i - top) * 10;
    name_line(i, b, sizeof b);
    const bool here = i == cur;
    rect(0, y - 1, 120, 10, here ? CYAN : BLACK);
    text(8, y, COLS, b + from, here ? BLACK : WHITE, here ? CYAN : BLACK);
    if (st_flags(at(i)->crc) & ST_FAV) star(0, y, here ? BLACK : YELLOW);
}
static void two_lines(const char *t, int y) {               // 21 letters a line, broken at a space
    int k = (int)strlen(t);
    if (k > 21) {
        for (k = 21; k && t[k] != ' '; k--) {}
        if (!k) k = 21;
    }
    char one[22];
    memcpy(one, t, (size_t)k);
    one[k] = 0;
    text(120, y, 21, one, WHITE, BLACK);
    text(120, y + 10, 21, t[k] == ' ' ? t + k + 1 : t + k, WHITE, BLACK);
}
static void draw_list(bool all) {
    char b[96];
    if (top > nvis - ROWS) top = nvis - ROWS;
    if (cur < top || cur >= top + ROWS) top = cur < top ? cur - ROWS + 1 : cur;     // (a page at a time)
    if (top > nvis - ROWS) top = nvis - ROWS;
    if (top < 0) top = 0;
    if (all) rect(0, 0, ARC_W, ARC_H, BLACK);
    static const char *const heads[FILTERS] = {"Atari 2600", "Favorites", "Played"};
    rect(0, 0, ARC_W, 16, BLUE);
    text(8, 4, 12, heads[st_set.filter], WHITE, BLUE);
    snprintf(b, sizeof b, "%d of %d", cur + 1, nvis);
    text(248 - 6 * (int)strlen(b), 4, (int)strlen(b), b, WHITE, BLUE);
    for (int i = top; i < top + ROWS && i < nvis; i++) row(i, 0);
    picture(cur, 120, 24, 0, 16);
    rect(120, 120, 136, 60, BLACK);
    const lib_game_t *const g = at(cur);
    name_line(cur, b, sizeof b);
    two_lines(b, 126);
    text(120, 148, 21, lib_maker(g), CYAN, BLACK);
    text(120, 158, 21, lib_year(g), CYAN, BLACK);
    if (st_flags(g->crc) & ST_FAV) {
        star(120, 168, YELLOW);
        text(132, 168, 18, "Favorite", YELLOW, BLACK);
    }
}
static void draw_big(void) {
    char b[96];
    rect(0, 0, ARC_W, ARC_H, BLACK);
    if (cur) picture(cur - 1, 0, 8, 21, 3);
    if (cur < nvis - 1) picture(cur + 1, 232, 8, 0, 3);
    picture(cur, 32, 8, 0, 24);
    name_line(cur, b, sizeof b);
    centre(16, 224, 156, b, WHITE);
    if (st_flags(at(cur)->crc) & ST_FAV) star(8, 156, YELLOW);
    about(166, 8, 240);
}
static void cell_frame(int i, uint8_t c) {
    int x, y;
    if (i < 0 || i >= nvis || !place(i, &x, &y)) return;
    rect(x - 3, y - 3, 78, 3, c);
    rect(x - 3, y + 56, 78, 3, c);
    rect(x - 3, y, 3, 56, c);
    rect(x + 72, y, 3, 56, c);
    char b[96];
    name_line(i, b, sizeof b);
    rect(x, y + 61, 72, 8, BLACK);
    centre(x, 72, y + 61, b, c == BLACK ? GRAY : PALE);
    if (st_flags(at(i)->crc) & ST_FAV) star(x - 8, y + 61, YELLOW);
    else rect(x - 8, y + 61, 8, 8, BLACK);
}
static void grid_name(void) {
    char b[96];
    rect(0, 162, ARC_W, 18, BLACK);
    name_line(cur, b, sizeof b);
    centre(8, 240, 163, b, WHITE);
    about(172, 8, 240);
}
static void draw_grid(void) {
    rect(0, 0, ARC_W, ARC_H, BLACK);
    const int a = cur / 6 * 6;
    for (int i = a; i < a + 6 && i < nvis; i++) {
        int x, y;
        place(i, &x, &y);
        picture(i, x, y, 0, 9);
        cell_frame(i, i == cur ? PALE : BLACK);
    }
    grid_name();
}
static void draw(void) {
    if (st_set.view == V_LIST) draw_list(true);
    else if (st_set.view == V_BIG) draw_big();
    else draw_grid();
    if (!toast_left) help();
    push(0, 0, ARC_W, toast_left ? 180 : ARC_H);
}
// the cursor went from game `was`: no more than what changed
static void moved(int was) {
    const int t = top;
    if (st_set.view == V_LIST) {
        draw_list(false);
        if (t != top) {
            push(0, 0, 120, 184);
        } else {
            row(was, 0), row(cur, 0);
            push(0, 21 + (was - top) * 10, 120, 10);
            push(0, 21 + (cur - top) * 10, 120, 10);
            push(120, 0, 136, 16);
        }
        push(120, 16, 136, 164);
    } else if (st_set.view == V_GRID && was / 6 == cur / 6) {
        int x, y;
        cell_frame(was, BLACK);
        cell_frame(cur, PALE);
        place(was, &x, &y);
        push(x - 8, y - 3, 88, 72);
        place(cur, &x, &y);
        push(x - 8, y - 3, 88, 72);
        grid_name();
        push(0, 162, ARC_W, 18);
    } else {
        draw();
    }
}
static void scroll(void) {                                  // the long name under the cursor, letter by letter
    char b[96];
    if (st_set.view != V_LIST) return;
    name_line(cur, b, sizeof b);
    const int over = (int)strlen(b) - COLS;
    if (over <= 0 || still < 60 || still % 8) return;
    const int s = (int)(still - 60) / 8 % (over + 16), from = s < 8 ? 0 : s - 8 > over ? over : s - 8;
    row(cur, from);
    push(0, 21 + (cur - top) * 10, 120, 10);
}

// ---- making pictures --------------------------------------------------------------------------
enum { M_NONE, M_OPEN, M_READ, M_RUN, M_KEEP };
static int making, mk_i;                    // mk_i: the game's place in vis
static uint32_t mk_crc;
static picm_t mk;
static uint8_t anew;                        // the player asked for a new one: how often

static void mk_done(void) {                 // the best frame goes to the card
    making = M_KEEP;
    set_done(vis[mk_i], true);
    if (mk.best > 0) shot_begin(mk_crc, false);
    else st_set_flags(mk_crc, ST_NOPIC, 0);
}
static void mk_stop(void) {                 // the player moved on
    if (making == M_RUN && mk.best >= PIC_GOOD) mk_done();      // (it was good enough)
    making = M_NONE;
    anew = 0;
}
static void mk_begin(int i) {
    mk_i = i;
    mk_crc = at(i)->crc;
    st_trying(mk_crc);
    mk.best = 0;
    making = M_OPEN;
}
static bool wants(int i) {
    const lib_game_t *const g = at(i);
    return !is_done(vis[i]) && !(st_flags(g->crc) & ST_NOPIC) && st_find(g->crc) < 0;
}
static void mk_pick(void) {                 // the next game to do, if it's time
    if (still < REST || shot_busy()) return;
    if (wants(cur)) {
        mk_begin(cur);
        return;
    }
    if (still < IDLE || st_why || st_full) return;
    static int next;                        // (a few games each time, so the loop goes on)
    const int page = st_set.view == V_GRID ? cur / 6 * 6 : cur;
    if (st_set.view == V_GRID)
        for (int i = page; i < page + 6 && i < nvis; i++)
            if (wants(i)) {
                mk_begin(i);
                return;
            }
    for (int k = 0; k < 4; k++) {
        if (++next >= nvis) next = 0;
        const int i = (page + next) % nvis;
        if (wants(i)) {
            next--;
            mk_begin(i);
            return;
        }
    }
}
static void live(void) {                    // the game as it runs, where its picture goes
    int x, y;
    if (!place(mk_i, &x, &y)) return;
    const int size = sizes[st_set.view], w = pic_sizes[size].w / 8, h = pic_sizes[size].h / 8;
    uint8_t strip[24 * 16];
    for (int cy = 0; cy < h; cy++) {
        pic_strip(NULL, size, cy, strip);
        cells(strip, 0, w, x, y + cy * 8);
        push(x, y + cy * 8, w * 8, 8);
    }
}
static void mk_step(void) {
    if (making == M_OPEN) {
        // (that it's being tried is written first, and that may open a file of the store's: the
        // file system has one file open at a time)
        if (st_step(false)) return;
        fs_file_t f;
        lib_file(at(mk_i), &f);
        if (rom_open(&f)) mk_done();
        else making = M_READ;
    } else if (making == M_READ) {
        const int r = rom_more(8);
        if (r > 0) return;
        uint32_t crc;
        if (r < 0 || rom_start(&crc)) {
            mk_done();
            return;
        }
        lib_game_t *const g = lib_game(vis[mk_i]);
        g->crc = mk_crc = crc;              // (another file in the same place, if it isn't what it was)
        a26cv_quiet(true);
        picm_start(&mk, (pic_frame_t *)(void *)(big + BIG_FRAME), anew);
        making = M_RUN;
    } else if (making == M_RUN) {
        const bool more = picm_step(&mk);
        if ((mk.frame & 3) == 0) st_step(true);
        // (its first moments are blank: the cell stays as it was till there's something)
        if ((mk.frame & 7) == 7 && mk.frame > 20 && !a26_jammed) live();
        if (!more) mk_done();
    } else if (making == M_KEEP && !shot_busy()) {
        making = M_NONE;
        anew = 0;
        int x, y;
        const uint8_t *const p = st_find(mk_crc) < 0 && mk.best > 0 ? st_put_room() : NULL;
        if (!place(mk_i, &x, &y)) return;
        const int size = sizes[st_set.view], w = pic_sizes[size].w, h = pic_sizes[size].h;
        if (!p) {
            picture(mk_i, x, y, 0, w / 8);
        } else {                            // (it couldn't be written: shown all the same)
            for (int cy = 0; cy < h / 8; cy++) cells(p + pic_sizes[size].at + cy * w * 2, 0, w / 8, x, y + cy * 8);
            toast(st_why == ST_READONLY ? "The card can't be written to" : "No room on the card for pictures");
        }
        push(x, y, w, h);
    }
}

// ---- the controls -----------------------------------------------------------------------------
enum { A_PLAY = 1, A_VIEW, A_STAR, A_FILTER, A_LETTER, A_BACK_LETTER, A_PHOTO, A_PAGE_UP, A_PAGE_DOWN, A_FIRST, A_LAST, A_TYPED };

static int action(void) {                   // the button that went down
    static uint8_t held;
    static int8_t key = -1;
    static uint32_t pad;
    const uint8_t fire = in.held & (CVIN_FIRE_L | CVIN_FIRE_R), h = held;
    const int8_t k = in.console_key, was = key;
    uint32_t b = 0;
    for (int n = 0; n < CVUSB_PAD_MAX; n++) {
        gamepad_t p;
        if (cvusb_pad(n, &p)) b |= p.buttons;
    }
    const uint32_t down = b & ~pad;
    held = fire, key = k, pad = b;
    if (fire & ~h) return A_PLAY;
    if (k != was)
        switch (k) {
        case 1: return A_VIEW;
        case 2: return A_STAR;
        case 3: return A_FILTER;
        case 4: case CVIN_HASH: return A_LETTER;
        case CVIN_STAR: return A_BACK_LETTER;
        case 0: return A_PHOTO;
        default: break;
        }
    if (down & (GP_SOUTH | GP_EAST)) return A_PLAY;
    if (down & GP_WEST) return A_VIEW;
    if (down & GP_NORTH) return A_STAR;
    if (down & GP_MINUS) return A_FILTER;
    if (down & GP_R) return A_LETTER;
    if (down & GP_L) return A_BACK_LETTER;
    if (down & GP_ZL) return A_PAGE_UP;
    if (down & GP_ZR) return A_PAGE_DOWN;
    if (down & (GP_CAPTURE | GP_RSTICK)) return A_PHOTO;
    switch (kb.typed) {
    case 0: return 0;
    case KEY_ENTER: case ' ': return A_PLAY;
    case '1': case '\t': return A_VIEW;
    case '2': return A_STAR;
    case '3': return A_FILTER;
    case '4': case '#': return A_LETTER;
    case '*': return A_BACK_LETTER;
    case '0': case KEY_F12: return A_PHOTO;
    case KEY_PGUP: return A_PAGE_UP;
    case KEY_PGDN: return A_PAGE_DOWN;
    case KEY_HOME: return A_FIRST;
    case KEY_END: return A_LAST;
    default: return A_TYPED;
    }
}
// the directions, again and again while they're held
static uint8_t direction(void) {
    static uint8_t was;
    static int wait;
    const uint8_t d = (uint8_t)((in.held | kb.held) & (CVIN_UP | CVIN_DOWN | CVIN_LEFT | CVIN_RIGHT));
    if (!d || d != was) {
        was = d;
        wait = 20;
        return d;
    }
    if (--wait > 0) return 0;
    wait = 4;
    return d;
}
static int clamp(int i) { return i < 0 ? 0 : i >= nvis ? nvis - 1 : i; }
static int letter(int way) {                // the first game of the next letter there is, or of the one before
    const int l = lib_letter(vis[cur]);
    int i = cur;
    while (i >= 0 && i < nvis && lib_letter(vis[i]) == l) i += way;
    if (i >= nvis) return 0;
    if (i < 0) i = nvis - 1;
    if (way < 0)
        while (i > 0 && lib_letter(vis[i - 1]) == lib_letter(vis[i])) i--;
    return i;
}
static int typed(int c) {
    c = c >= 'a' && c <= 'z' ? c - 'a' + 1 : c >= 'A' && c <= 'Z' ? c - 'A' + 1 : -1;
    if (c < 0) return cur;
    for (int i = 0; i < nvis; i++)
        if (lib_letter(vis[i]) >= c) return i;
    return nvis - 1;
}

static void telling(int n, int all) {
    char b[40];
    snprintf(b, sizeof b, "  READING THE GAMES %d%%", n * 100 / (all ? all : 1));
    a26cv_text(8, WHITE, b);
    a26cv_text(10, GRAY, "  (ONLY NEW ONES, NEXT TIME)");
    feed();
}

lib_game_t *browser(uint32_t start) {
    static bool loaded;
    scr = big + BIG_CANVAS;
    pic_buf = scr + ARC_W * ARC_H;
    vis = (uint16_t *)(void *)(pic_buf + 7168);
    a26cv_quiet(true);
    if (!loaded) {
        store_open();
        if (!lib_load(&fs, big + BIG_LIB, sector, telling)) return NULL;
        loaded = true;
        if (st_set.view >= VIEWS) st_set.view = 0;
        if (st_set.filter >= FILTERS) st_set.filter = 0;
    }
    if (!start) start = st_set.last;
    int k = 0;
    while (k < lib_n && lib_game(k)->crc != start) k++;
    filter(k < lib_n ? k : 0);
    making = M_NONE;
    still = 0;
    toast_left = 0;
    read_controls();
    action();                               // (what's held now doesn't count)
    draw();
    bool dirty = false;                     // the last game isn't on the card yet
    int sure = 0;                           // the photo key asked: again to replace the player's picture
    uint32_t tv = cvf_frames();
    for (;;) {
        feed();
        const uint32_t now = cvf_frames();
        if (now != tv) {
            still += now - tv;
            tv = now;
            read_controls();
            const int was = cur;
            int a = action(), to = cur;
            const uint8_t d = direction();
            if (d || a) still = 0;
            if (d) {
                const int page = st_set.view == V_LIST ? ROWS : 1;
                if (st_set.view == V_GRID) to += d & CVIN_UP ? -3 : d & CVIN_DOWN ? 3 : d & CVIN_LEFT ? -1 : 1;
                else if (st_set.view == V_LIST) to += d & CVIN_UP ? -1 : d & CVIN_DOWN ? 1 : d & CVIN_LEFT ? -page : page;
                else if (d & (CVIN_LEFT | CVIN_RIGHT)) to += d & CVIN_LEFT ? -1 : 1;
                else a = d & CVIN_UP ? A_BACK_LETTER : A_LETTER;
                to = clamp(to);
            }
            bool all = false;
            if (a != A_PHOTO) sure = 0;
            switch (a) {
            case A_PLAY: {
                mk_stop();
                lib_game_t *const g = lib_game(vis[cur]);
                st_set.last = g->crc;
                st_set_flags(g->crc, ST_PLAYED, 0);
                st_trying(0);
                st_changed();
                while (shot_step() || st_step(true)) feed();
                return g;
            }
            case A_VIEW: st_set.view = (uint8_t)((st_set.view + 1) % VIEWS); all = true; break;
            case A_STAR: {
                const uint32_t crc = at(cur)->crc;
                const bool on = !(st_flags(crc) & ST_FAV);
                st_set_flags(crc, on ? ST_FAV : 0, on ? 0 : ST_FAV);
                if (st_set.filter == F_FAV) filter(vis[cur]);
                toast_left = 0;
                draw();
                toast(st_why ? (st_why == ST_FULL ? "The card is full: not kept" : "The card is locked: not kept") : on ? "A favorite" : "Not a favorite now");
                mk_stop();
                break;
            }
            case A_FILTER: {
                const int k0 = vis[cur];
                do st_set.filter = (uint8_t)((st_set.filter + 1) % FILTERS); while (!filter_count(st_set.filter));
                filter(k0);
                all = true;
                break;
            }
            case A_LETTER: to = letter(1); break;
            case A_BACK_LETTER: to = letter(-1); break;
            case A_PAGE_UP: to = clamp(cur - (st_set.view == V_LIST ? ROWS : 6)); break;
            case A_PAGE_DOWN: to = clamp(cur + (st_set.view == V_LIST ? ROWS : 6)); break;
            case A_FIRST: to = 0; break;
            case A_LAST: to = nvis - 1; break;
            case A_TYPED: to = typed(kb.typed); break;
            case A_PHOTO:
                if (st_yours(st_find(at(cur)->crc)) && !sure) {
                    sure = 1;
                    toast("That one is yours. 0 again replaces it");
                    break;
                }
                sure = 0;
                if (making == M_KEEP || shot_busy()) break;
                st_set_flags(at(cur)->crc, 0, ST_NOPIC);
                {
                    static uint8_t times;
                    anew = ++times ? times : (times = 1);
                }
                mk_begin(cur);
                toast("Making a new picture");
                break;
            default: break;
            }
            if (all) {
                mk_stop();
                toast_left = 0;
                draw();
                if (a == A_FILTER) {
                    static const char *const f[FILTERS] = {"All the games", "Your favorites", "The games you've played"};
                    toast(f[st_set.filter]);
                }
                dirty = true;
            } else if (to != cur) {
                mk_stop();
                cur = to;
                moved(was);
                if (toast_left) toast_left = 1;
                else if (st_set.view == V_BIG) help(), push(0, 180, ARC_W, 12);
                dirty = true;
            }
            if (toast_left && !--toast_left) help(), push(0, 180, ARC_W, 12);
            scroll();
            if (dirty && still > 120) {
                dirty = false;
                st_set.last = at(cur)->crc;
                st_changed();
            }
        }
        // one thing a pass: the controls come first
        if (making == M_OPEN || making == M_READ || making == M_RUN) mk_step();
        else if (!shot_step() && !(still > 10 && st_step(true))) {
            if (making == M_KEEP) mk_step();
            else mk_pick();
        }
    }
}

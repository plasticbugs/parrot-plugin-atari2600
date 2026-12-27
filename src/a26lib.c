// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26lib.c -- see a26lib.h.
#include "a26lib.h"
#include "a26zip.h"

#include <stdio.h>
#include <string.h>

#define TITLES_MAX 0x40000
#define DIRS 64
typedef struct {
    uint8_t titles[TITLES_MAX];
    lib_game_t game[LIB_MAX];
    uint16_t order[LIB_MAX], by_crc[LIB_MAX];
    fs_file_t dir[DIRS];
} room_t;
_Static_assert(sizeof(room_t) <= LIB_ROOM, "LIB_ROOM");

static room_t *L;
static uint32_t titles;                 // records, 0: no TITLES.DAT
static uint32_t titles_size;
int lib_n;
bool lib_more;

static uint32_t u32(uint32_t at) {
    uint32_t v;
    memcpy(&v, L->titles + at, 4);
    return v;
}
static void poll(int i) { if ((i & 31) == 0 && a26_poll) a26_poll(); }       // (the PSRAM is slow, and the console waits)
static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

// ---- titles -------------------------------------------------------------------------------
static void titles_load(fs_t *fs, const fs_file_t *f, uint8_t *sector) {
    titles = 0;
    if (f->size < 16 || f->size > TITLES_MAX || fs_open(fs, f) != FS_OK) return;
    for (uint32_t k = 0; k * 512 < f->size; k++) {
        const uint32_t lba = fs_lba(fs, k);
        if (!lba || !fs->read(lba, sector)) return;
        memcpy(L->titles + k * 512, sector, 512);
    }
    titles_size = (uint32_t)f->size;
    if (memcmp(L->titles, "A26TITL1", 8) || u32(12) != titles_size || L->titles[titles_size - 1]) return;
    if (u32(8) <= (titles_size - 16) / 8) titles = u32(8);
}
static uint32_t title_of(uint32_t crc) {
    uint32_t a = 0, b = titles;
    while (a < b) {
        const uint32_t m = (a + b) / 2, c = u32(16 + 8 * m);
        if (c == crc) {
            uint32_t at = u32(20 + 8 * m);
            int ends = 0;                                   // (four texts, all of them inside)
            for (uint32_t q = at; q < titles_size && ends < 4; q++) ends += !L->titles[q];
            return at >= 16 && ends == 4 ? at : 0;
        }
        if (c < crc) a = m + 1;
        else b = m;
    }
    return 0;
}
static const char *part(const lib_game_t *g, int n) {
    if (!g->text) return "";
    const char *s = (const char *)L->titles + g->text;
    while (n--) s += strlen(s) + 1;
    return s;
}
const char *lib_maker(const lib_game_t *g) { return part(g, 2); }
const char *lib_year(const lib_game_t *g) { return part(g, 3); }
void lib_title(const lib_game_t *g, char *to, int max) {
    if (!g->text || (g->tagged && !*part(g, 1))) {          // the file's name, if that's all there is to tell it by
        const int n = g->stem < max - 1 ? g->stem : max - 1;
        memcpy(to, g->file, (size_t)n);
        to[n] = 0;
        return;
    }
    if (g->tagged && *part(g, 1)) snprintf(to, (size_t)max, "%s (%s)", part(g, 0), part(g, 1));
    else snprintf(to, (size_t)max, "%s", part(g, 0));
}

// ---- the order ----------------------------------------------------------------------------
static int cmp_text(const lib_game_t *a, const lib_game_t *b) {
    const char *s = a->text ? part(a, 0) : a->file, *t = b->text ? part(b, 0) : b->file;
    int n = a->text ? 255 : a->stem, m = b->text ? 255 : b->stem;
    for (;; s++, t++) {
        const char x = n-- ? low(*s) : 0, y = m-- ? low(*t) : 0;
        if (x != y || !x) return (uint8_t)x - (uint8_t)y;
    }
}
static int cmp_title(const lib_game_t *a, const lib_game_t *b) {
    const int c = cmp_text(a, b);
    return c ? c : strcmp(a->file, b->file);
}
static int cmp_crc(const lib_game_t *a, const lib_game_t *b) {
    return a->crc != b->crc ? (a->crc < b->crc ? -1 : 1) : strcmp(a->file, b->file);
}
static void sort(uint16_t *o, int n, int (*cmp)(const lib_game_t *, const lib_game_t *)) {
    static const uint16_t gaps[] = {1750, 701, 301, 132, 57, 23, 10, 4, 1};
    for (unsigned g = 0; g < sizeof gaps / sizeof *gaps; g++) {
        const int gap = gaps[g];
        for (int i = gap; i < n; i++) {
            const uint16_t t = o[i];
            poll(i);
            int j = i;
            for (; j >= gap && cmp(&L->game[o[j - gap]], &L->game[t]) > 0; j -= gap) o[j] = o[j - gap];
            o[j] = t;
        }
    }
}

// ---- the folders ---------------------------------------------------------------------------
static int ends(const char *s, const char *e) {             // the length without the ending, or 0
    const int n = (int)strlen(s), k = (int)strlen(e);
    if (n <= k) return 0;
    for (int i = 0; i < k; i++)
        if (low(s[n - k + i]) != e[i]) return 0;
    return n - k;
}
static uint32_t hash(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}
static bool crc_of(fs_t *fs, lib_game_t *g, uint8_t *sector) {
    fs_file_t f;
    lib_file(g, &f);
    if (fs_open(fs, &f) != FS_OK) return false;
    if (g->zip) {                                           // (0: no game in it)
        zip_t z;
        const int r = zip_find(fs, sector, g->size, &z);
        g->crc = r > 0 ? z.crc : 0;
        return r >= 0;
    }
    uint32_t c = 0;
    for (uint32_t k = 0; k * 512 < g->size; k++) {
        const uint32_t lba = fs_lba(fs, k);
        if (!lba || !fs->read(lba, sector)) return false;
        c = a26_crc32_more(c, sector, g->size - k * 512 < 512 ? g->size - k * 512 : 512);
    }
    g->crc = c;
    return true;
}
void lib_file(const lib_game_t *g, fs_file_t *f) {
    memset(f, 0, sizeof *f);
    memcpy(f->name, g->file, sizeof f->name);
    f->size = g->size;
    f->first_clus = g->clus;
    f->contig = g->contig;
}
lib_game_t *lib_game(int k) { return &L->game[L->order[k]]; }
int lib_letter(int k) {
    const lib_game_t *const g = lib_game(k);
    const char c = low(g->text ? *part(g, 0) : g->file[0]);
    return c >= 'a' && c <= 'z' ? c - 'a' + 1 : 0;
}

int lib_load(fs_t *fs, uint8_t *room, uint8_t *sector, void (*tell)(int, int)) {
    L = (room_t *)(void *)room;
    lib_more = false;
    lib_n = 0;
    int n = 0, dirs = 0;
    fs_file_t e, words = {0};
    if (fs_find(fs, ST_HOME, &e) != FS_OK || !e.is_dir) return 0;
    L->dir[dirs++] = e;
    for (int d = 0; d < dirs; d++) {
        const fs_file_t in = L->dir[d];
        if (fs_dir_open(fs, &fs->dir, &in) != FS_OK) continue;
        while (fs_dir_next(fs, &fs->dir, &e) > 0) {
            const char *const full = fs->dir.lname;
            if (full[0] == '.' || (e.attr & (FS_A_HIDDEN | FS_A_SYSTEM))) continue;
            if (e.is_dir) {
                if (dirs < DIRS) L->dir[dirs++] = e;
                else lib_more = true;
                continue;
            }
            if (!d && !strcmp(e.name, "TITLES.DAT")) words = e;
            int stem = ends(full, ".bin");
            if (!stem) stem = ends(full, ".a26");
            const bool zip = !stem && (stem = ends(full, ".zip"));
            if (!stem || e.size < (zip ? 98 : 1024) || e.size > (zip ? ZIP_MAX : A26_ROM_MAX)) continue;
            if (n == LIB_MAX) {
                lib_more = true;
                break;
            }
            lib_game_t *const g = &L->game[n++];
            memset(g, 0, sizeof *g);
            memcpy(g->file, e.name, sizeof g->file);
            g->file[FS_NAME - 1] = 0;
            g->stem = (uint8_t)(stem < FS_NAME - 1 ? stem : FS_NAME - 1);
            g->clus = e.first_clus;
            g->size = (uint32_t)e.size;
            g->contig = e.contig;
            g->zip = zip;
        }
    }
    titles_load(fs, &words, sector);
    // each file's CRC: GAMES.DAT's, if it's the same file in the same place
    uint32_t known;
    st_game_t *const k = st_games(&known);
    uint32_t at = 0;
    int read = 0, m = 0;
    for (int i = 0; i < n; i++) {
        lib_game_t *const g = &L->game[i];
        poll(i);
        const uint32_t h = hash(g->file);
        uint32_t j = 0;
        for (; j < known; j++, at++) {                      // (they come in the same order)
            if (at >= known) at = 0;
            if (k[at].clus == g->clus && k[at].size == g->size && k[at].name == h) break;
        }
        if (j < known) {
            g->crc = k[at++].crc;
        } else {
            if ((read++ & 3) == 0 && tell) tell(i, n);
            if (!crc_of(fs, g, sector)) g->size = 0;
        }
        if (g->size) L->order[m] = L->by_crc[m] = (uint16_t)i, m++;
    }
    if (read || known != (uint32_t)m) {
        for (int i = 0; i < m; i++) {
            const lib_game_t *const g = &L->game[L->order[i]];
            k[i] = (st_game_t){g->clus, g->size, hash(g->file), g->crc};
        }
        st_games_write((uint32_t)m);
    }
    sort(L->by_crc, m, cmp_crc);
    int u = 0;
    for (int i = 0; i < m; i++) {
        lib_game_t *const g = &L->game[L->by_crc[i]];
        poll(i);
        if (g->zip && !g->crc) continue;
        if (u && L->game[L->order[u - 1]].crc == g->crc) continue;
        g->text = title_of(g->crc);
        L->order[u++] = L->by_crc[i];
    }
    sort(L->order, u, cmp_title);
    lib_n = u;
    for (int i = 1; i < u; i++) {
        poll(i);
        if (!cmp_text(lib_game(i - 1), lib_game(i))) lib_game(i - 1)->tagged = lib_game(i)->tagged = 1;
    }
    return u;
}

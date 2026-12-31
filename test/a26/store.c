// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// store.c -- the browser's files on card images, with the power cut at
// every write: before it, and halfway through it when the sector is one of
// the browser's own. After each cut the card starts again: the other files
// must be as they were, the pictures and favorites from before must be
// there, and the new ones whole or not there at all.
//
//   store CARD.img OTHER-FILE [KEEP.img]     OTHER-FILE: a path on the card
//   store CARD.img                           how many pictures and favorites it has
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/a26store.c"

static uint8_t *card, *room;
static uint32_t card_secs;
static struct { uint32_t lba; uint8_t was[512]; } *undo;
static int nundo, writes, cut_at, torn;     // cut_at: the write that doesn't happen, -1 never
static bool off;
static fs_t the_fs;
static const char *other;
static uint32_t other_sum;
static int bad;

#define CHECK(x, ...) do { if (!(x)) { bad++; printf("FAIL line %d (cut %d%s): ", __LINE__, cut_at, torn ? " torn" : ""); printf(__VA_ARGS__); puts(""); if (bad > 20) exit(1); } } while (0)

static bool ours(uint32_t lba) {
    for (int k = 0; k < chunks; k++)
        for (int i = 0; i < CHUNK_SECS; i++) if (R->lba[k][i] == lba) return true;
    for (unsigned i = 0; i < STATE_SECS; i++) if (R->state_lba[i] == lba) return true;
    for (unsigned i = 0; i < GAMES_SECS; i++) if (R->games_lba[i] == lba) return true;
    return false;
}
static bool rd_card(uint32_t lba, uint8_t *b) {
    if (off || lba >= card_secs) return false;
    memcpy(b, card + (size_t)lba * 512, 512);
    return true;
}
static bool wr_card(uint32_t lba, const uint8_t *b) {
    if (off || lba >= card_secs) return false;
    uint8_t *const to = card + (size_t)lba * 512;
    const bool last = writes++ == cut_at;
    undo[nundo].lba = lba;
    memcpy(undo[nundo++].was, to, 512);
    if (last) {
        off = true;
        if (torn && ours(lba)) memcpy(to, b, 256);
        return false;
    }
    memcpy(to, b, 512);
    return true;
}
static bool wr_locked(uint32_t lba, const uint8_t *b) { (void)lba, (void)b; return false; }
static void back_to(int n) {
    while (nundo > n) nundo--, memcpy(card + (size_t)undo[nundo].lba * 512, undo[nundo].was, 512);
}
static void start(fs_write_fn w) {                          // the console switched on
    static uint32_t s = 7;
    off = false;
    CHECK(fs_mount(&the_fs, rd_card) == FS_OK, "the card doesn't mount");
    if (w) fs_set_writer(&the_fs, w);
    memset(room, 0xa5, ST_ROOM);
    st_open(&the_fs, room, s += 12345);
}
static uint32_t file_sum(const char *path) {
    fs_file_t f;
    if (fs_find(&the_fs, path, &f) != FS_OK || fs_open(&the_fs, &f) != FS_OK) return 0;
    uint32_t c = 0;
    uint8_t b[512];
    for (uint32_t k = 0; k < (f.size + 511) / 512; k++) {
        if (!rd_card(fs_lba(&the_fs, k), b)) return 0;
        c = c * 31 + a26_crc32(b, 512);
    }
    return c;
}
static void fill(uint8_t *p, unsigned seed) {
    for (int i = 0; i < PIC_BYTES; i++) p[i] = (uint8_t)((seed = seed * 1103515245u + 12345u) >> 16);
}
static void drain(void) { for (int i = 0; i < 100000 && st_step(true); i++) {} }
static void put(uint32_t crc, unsigned seed, bool yours) {
    uint8_t *const p = st_put_room();
    if (!p) return;
    fill(p, seed);
    st_put(crc, yours);
    drain();
}
// which of the pictures made from seeds a and b the game has: 0 none, 1 a, 2 b, -1 something else
static int which(uint32_t crc, unsigned a, unsigned b) {
    static uint8_t want[PIC_BYTES], got[PIC_BYTES];
    const int k = st_find(crc);
    if (k < 0) return 0;
    int r = 3;
    for (int s = 0; s < PIC_SIZES; s++) {
        if (!st_read(k, s, got)) return -1;
        const uint32_t n = size_bytes(s);
        fill(want, a);
        if (memcmp(got, want + pic_sizes[s].at, n)) r &= ~1;
        fill(want, b);
        if (memcmp(got, want + pic_sizes[s].at, n)) r &= ~2;
    }
    return r ? r : -1;
}
static void others(void) { CHECK(file_sum(other) == other_sum, "another file changed"); }

// a first run, from no files at all
static void first(void) {
    put(0x111, 1, false);
    st_set_flags(0x111, ST_FAV, 0);
    st_trying(0x222);
    drain();
    uint32_t n;
    st_game_t *const g = st_games(&n);
    for (int i = 0; i < 100; i++) g[i] = (st_game_t){(uint32_t)i, 4096, 1, (uint32_t)i * 7};
    st_games_write(100);
}
static void later(void) {                                   // the player's picture over it, a second game, the state
    put(0x111, 2, true);
    st_set_flags(0x333, ST_PLAYED, 0);
    st_set_flags(0x111, 0, ST_FAV);
    st_set = (st_set_t){.view = 2, .filter = 1, .mouse = 1, .roller = 2, .drive = 1, .last = 0x333};
    st_changed();
    drain();
    put(0x333, 3, false);
}
static void after_first(bool whole) {
    uint32_t n;
    others();
    const int w = which(0x111, 1, 1);
    CHECK(w == 0 || w == 3, "a picture that's neither there nor not (%d)", w);
    if (whole) CHECK(w == 3 && st_flags(0x111) == ST_FAV, "it isn't all there");
    CHECK((st_flags(0x111) & ~(unsigned)ST_FAV) == 0, "flags %x", st_flags(0x111));
    const st_game_t *const g = st_games(&n);
    CHECK(n == 0 || (n == 100 && g[99].crc == 693), "GAMES.DAT: %u", n);
    if (whole) CHECK(n == 100, "no GAMES.DAT");
}
static void after_later(bool whole) {
    others();
    const int w = which(0x111, 1, 2), v = which(0x333, 3, 3);
    CHECK(w == 1 || w == 2, "the picture from before is gone (%d)", w);
    CHECK(st_yours(st_find(0x111)) == (w == 2), "whose picture it is");
    CHECK(v == 0 || v == 3, "the second picture (%d)", v);
    const bool was = st_flags(0x111) == ST_FAV && st_flags(0x333) == 0 && st_set.last == 0;
    const bool is = st_flags(0x111) == 0 && st_flags(0x333) == ST_PLAYED && st_set.last == 0x333 && st_set.view == 2 && st_set.mouse == 1 && st_set.roller == 2 && st_set.drive == 1;
    CHECK(was || is, "a state that's neither the old one nor the new one");
    if (whole) CHECK(w == 2 && v == 3 && is, "it isn't all there");
}

// every write of what(), cut
static int cuts(void (*what)(void), void (*after)(bool)) {
    const int base = nundo;
    start(wr_card);
    writes = 0, cut_at = -1, torn = 0;
    what();
    const int n = writes;
    start(wr_card);
    after(true);
    back_to(base);
    for (cut_at = 0; cut_at < n; cut_at++)
        for (torn = 0; torn < 2; torn++) {
            start(wr_card);
            writes = 0;
            what();
            const int c = cut_at;
            cut_at = -1;
            start(wr_card);                                 // on again
            cut_at = c;
            writes = 1 << 30;
            after(false);
            what();                                         // and it all works from there
            start(wr_card);
            after(true);
            back_to(base);
        }
    cut_at = -1, torn = 0;
    return n;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    rewind(f);
    card = malloc((size_t)size);
    room = malloc(ST_ROOM);
    undo = malloc(400000 * sizeof *undo);
    if (fread(card, 1, (size_t)size, f) != (size_t)size) return 2;
    fclose(f);
    card_secs = (uint32_t)(size / 512);
    cut_at = -1;
    if (argc == 2) {
        start(NULL);
        int whole = 0, favs = 0;
        for (int i = 0; i < chunks * ST_PER; i++)
            if (R->pic[i].state == HERE) {
                static uint8_t got[PIC_BYTES];
                whole += st_read(i, PIC_LIST, got) && st_read(i, PIC_BIG, got) && st_read(i, PIC_CELL, got);
            }
        for (uint32_t i = 0; i < nrec; i++) favs += R->rec[i].flags & ST_FAV;
        printf("%d pictures, %d favorites, view %d\n", whole, favs, st_set.view);
        return bad != 0;
    }
    other = argv[2];
    // the free sectors aren't zeros: an old copy of these files is the worst they can hold
    start(wr_card);
    other_sum = file_sum(other);
    CHECK(other_sum, "no %s", other);

    // locked, or no writer: everything reads, nothing is kept, nothing hangs
    start(NULL);
    first();
    CHECK(st_why == ST_READONLY && st_count() == 0, "no writer");
    start(wr_locked);
    first();
    CHECK(st_why == ST_READONLY && st_count() == 0, "a locked card");
    st_finish();

    const int a = cuts(first, after_first);
    start(wr_card);
    first();
    const int b = cuts(later, after_later);
    printf("%s: %d and %d writes, each cut, clean and torn\n", the_fs.type == FS_EXFAT ? "exFAT" : the_fs.type == FS_FAT32 ? "FAT32" : "FAT16", a, b);

    // spoiled data is noticed, and that game is without a picture
    start(wr_card);
    card[(size_t)R->lba[0][2] * 512 + 9] ^= 1;
    static uint8_t got[PIC_BYTES];
    CHECK(!st_read(st_find(0x111), PIC_LIST, got) && st_find(0x111) < 0, "a spoiled picture");
    card[(size_t)R->lba[0][2] * 512 + 9] ^= 1;

    // a game that is running each time the power goes is given up at the 4th start
    for (int k = 0; k < 4; k++) {
        start(wr_card);
        CHECK(!!(st_flags(0x999) & ST_NOPIC) == (k == 3), "tries, start %d", k);
        st_trying(0x999);
        st_step(false);
    }
    start(wr_card);
    st_trying(0x998);
    st_finish();                                            // (RESET, not the power: it doesn't count)
    CHECK(trying.crc == 0, "still trying");

    // many pictures, over files that were deleted, until the card is full
    start(wr_card);
    int n = 0;
    while (n < 400 && !st_why) put(0x1000 + (uint32_t)n, 50 + (unsigned)n, false), n++;
    const int have = st_count();
    start(wr_card);
    CHECK(st_count() == have, "%d pictures, then %d", have, st_count());
    for (int i = 0; i < have - 1; i += 13) CHECK(which(0x1000 + (uint32_t)i, 50 + (unsigned)i, 0) & 1, "picture %d", i);
    others();
    printf("  %d pictures in %d files%s\n", have, chunks, n < 400 ? ", then the card was full" : "");
    // the folder deleted and its files made again in the same places: the old pictures don't come back
    uint16_t w[16];
    char name[16];
    for (int k = 0; k < chunks; k++) {
        file_name(name, k);
        CHECK(fs_delete(&the_fs, ST_DIR, w, name16(name, w)) == FS_OK, "delete %s", name);
    }
    start(wr_card);
    CHECK(st_count() == 0, "pictures with no files");
    put(0x777, 9, false);
    start(wr_card);
    CHECK(st_count() == 1 && which(0x777, 9, 0) == 1, "%d pictures after a new start", st_count());
    others();
    // more records than there's room for: the favorites stay
    st_set_flags(0xfaf, ST_FAV, 0);
    for (uint32_t i = 0; i < ST_RECS + 200; i++) st_set_flags(0x50000 + i, ST_PLAYED, 0);
    drain();
    start(wr_card);
    CHECK(nrec == ST_RECS && st_flags(0xfaf) == ST_FAV && st_flags(0x50000 + ST_RECS + 199) == ST_PLAYED, "a full state");
    // a card in pieces: full of small files, every other one of them deleted
    const uint32_t cl = 512u << the_fs.spc_shift;
    int small = 0;
    for (bool made; small < 3000; small++) {
        fs_file_t e;
        snprintf(name, sizeof name, "F%04d.X", small);
        if (fs_create(&the_fs, "/GAMES", w, name16(name, w), small < 2400 ? cl : 200 * cl, &e, &made) != FS_OK) break;
    }
    for (int k = 0; k < small && k < 2400; k += 2) {
        snprintf(name, sizeof name, "F%04d.X", k);
        fs_delete(&the_fs, "/GAMES", w, name16(name, w));
    }
    start(wr_card);
    const int before = st_count(), room_left = chunks * ST_PER - before;
    for (n = 0; n < room_left + 70 && !st_why; n++) put(0x90000 + (uint32_t)n, 7000 + (unsigned)n, false);
    int pieces = 0;
    for (int i = 1; i < CHUNK_SECS && chunks > 1; i++) pieces += R->lba[1][i] != R->lba[1][i - 1] + 1;
    start(wr_card);
    for (int i = 0; i < st_count() - before; i += 5) CHECK(which(0x90000 + (uint32_t)i, 7000 + (unsigned)i, 0) & 1, "picture %d on a card in pieces", i);
    others();
    printf("  a card in pieces: %d more pictures, a file in %d pieces, %s\n", st_count() - before, pieces + 1, chunks < 2 ? "then no room" : "room for more");
    if (argc > 3 && (f = fopen(argv[3], "wb"))) {
        fwrite(card, 1, (size_t)size, f);
        fclose(f);
    }
    printf(bad ? "%d FAILED\n" : "  all right\n", bad);
    return bad != 0;
}

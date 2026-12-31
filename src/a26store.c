// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26store.c -- see a26store.h.
#include "a26store.h"

#include <string.h>

#define CHUNK_SECS (1 + ST_PER * ST_SECTORS)
#define COPY_SECS  17                   // the state: a header and 16 sectors of records
#define STATE_SECS (2 + 2 * COPY_SECS)  // the file's own header, the game being tried, two copies
#define GAMES_SECS (1 + ST_GAMES * sizeof(st_game_t) / 512)

typedef struct { char magic[4]; uint32_t id, what, check; } head_t;             // a file's first sector
typedef struct {
    char magic[4];
    uint32_t id, slot, crc, seq, flags, sum[PIC_SIZES], check;
} pic_head_t;
typedef struct { uint32_t crc, seq, sum[PIC_SIZES]; uint8_t yours, state; } pic_t;     // state: FREE ...
enum { FREE, HERE, BAD };                // (FREE: also a picture that a newer one has replaced)
typedef struct { uint32_t crc; uint8_t flags, tries; uint16_t stamp; } rec_t;
typedef struct {
    char magic[4];
    uint32_t id, seq, n, sum, last, stamp;
    uint8_t view, filter, mouse, roller;    // (roller: and 3 for each of st_set.drive)
    uint32_t check;
} state_head_t;
typedef struct { char magic[4]; uint32_t id, crc, tries, check; } try_t;

// where it all is in the PSRAM
typedef struct {
    uint32_t lba[ST_CHUNKS][CHUNK_SECS];
    pic_t pic[ST_CHUNKS * ST_PER];
    uint32_t state_lba[STATE_SECS], games_lba[GAMES_SECS];
    st_game_t games[ST_GAMES];
    rec_t rec[ST_RECS];
    fs_file_t file[ST_CHUNKS + 2];      // what's in the folder: PICSnn.DAT, STATE.DAT, GAMES.DAT (no name: not there)
    uint8_t put[(ST_SECTORS - 1) * 512], image[COPY_SECS * 512];
} room_t;
_Static_assert(sizeof(room_t) <= ST_ROOM, "ST_ROOM");
_Static_assert(ST_RECS * sizeof(rec_t) == (COPY_SECS - 1) * 512, "COPY_SECS");

static room_t *R;
static fs_t *fs;
static uint32_t salt;
static uint32_t chunk_id[ST_CHUNKS], state_id, games_id, seq;
static uint8_t chunks;                  // picture files looked at so far (used or not)
static uint64_t chunk_ok;               // the ones that can be used
static uint8_t __attribute__((aligned(4))) sec[512];
int st_why;
st_set_t st_set;

static uint32_t nrec, stamp, state_seq;
static uint8_t state_at;                // the copy to write next
static bool state_dirty, state_there;
static int state_job = -1;              // the sector of the copy to write, COPY_SECS ... 0
static try_t trying;
static bool try_dirty, try_was;         // (try_was: from the start before this one)
static int put_job = -1, put_slot;      // data sectors 0-21, then the header at 22; -2: the place not found yet
static uint32_t put_crc;
static bool put_yours;
bool st_full;

static bool rd(uint32_t lba, void *to) { return lba && fs->read(lba, to); }
static bool wr(uint32_t lba, const void *from) {
    if (lba && fs->write && fs->write(lba, from)) return true;
    st_why = ST_READONLY;               // no more writes: the card is locked, or it's failing
    return false;
}
static uint32_t check_of(const void *p, size_t n) { return a26_crc32(p, (uint32_t)n) ^ 0xa2600a26u; }
static uint32_t new_id(void) {
    salt = salt * 1664525u + 1013904223u;
    return salt ^ salt >> 15;
}

// ---- files --------------------------------------------------------------------------------
static int name16(const char *s, uint16_t *to) {
    int n = 0;
    while (s[n]) to[n] = (uint8_t)s[n], n++;
    return n;
}
// FAT32 says how many clusters are free, if it knows: the card isn't searched when it's full
static bool room_for(uint32_t bytes) {
    if (fs->type != FS_FAT32 || !fs->fsinfo_lba || !rd(fs->fsinfo_lba, sec)) return true;
    uint32_t a, b, n;
    memcpy(&a, sec, 4);
    memcpy(&b, sec + 484, 4);
    memcpy(&n, sec + 488, 4);
    if (a != 0x41615252u || b != 0x61417272u || n == 0xffffffffu) return true;
    return n >= (bytes >> 9 >> fs->spc_shift) + 3;
}
enum { STATE_FILE = ST_CHUNKS, GAMES_FILE };
static void file_name(char *to, int which) {
    memcpy(to, which == STATE_FILE ? "STATE.DAT" : which == GAMES_FILE ? "GAMES.DAT" : "PICS00.DAT", which < ST_CHUNKS ? 11 : 10);
    if (which >= ST_CHUNKS) return;
    to[4] = (char)('0' + which / 10);
    to[5] = (char)('0' + which % 10);
}
// The folder read once: a path is slow to look up when its folder holds 765 games
static void folder_read(void) {
    memset(R->file, 0, sizeof R->file);
    fs_file_t e;
    if (fs_find(fs, ST_DIR, &e) != FS_OK || !e.is_dir || fs_dir_open(fs, &fs->dir, &e) != FS_OK) return;
    while (fs_dir_next(fs, &fs->dir, &e) > 0)
        for (int k = 0; k < ST_CHUNKS + 2; k++) {
            char name[16];
            file_name(name, k);
            if (!strcmp(name, e.name)) R->file[k] = e;
        }
}
// The file, its sectors' places in lba[] and its id: 1 there, 0 not there, -1
// it can't be used. make: it's made if it isn't there, and a file whose
// header says nothing (cut short as it was made) gets a new one.
static int file_open(int which, const char *magic, uint32_t secs, uint32_t *lba, uint32_t *id, bool make) {
    fs_file_t f = R->file[which];
    bool made = false;
    if (make && (st_why || !fs->write)) return -1;
    if (!f.name[0]) {
        if (!make) return 0;
        char name[16];
        uint16_t w[16];
        file_name(name, which);
        fs_file_t d;
        int r = room_for(secs * 512) ? fs_mkdir(fs, ST_HOME, w, name16(".browser", w), &d, &made) : FS_EFULL;
        const int n = name16(name, w);
        if (r == FS_OK) r = fs_create(fs, ST_DIR, w, n, secs * 512, &f, &made);
        if (r != FS_OK) {
            if (r == FS_EFULL && which < ST_CHUNKS) st_full = true;     // (favorites may still fit)
            else st_why = r == FS_EFULL ? ST_FULL : ST_READONLY;
            return -1;
        }
        R->file[which] = f;
        memcpy(R->file[which].name, name, sizeof name);
    }
    if (f.is_dir || f.size != secs * 512 || (f.attr & FS_A_RDONLY) || fs_open(fs, &f) != FS_OK) return -1;
    for (uint32_t k = 0; k < secs; k++)
        if (!(lba[k] = fs_lba(fs, k))) return -1;
    head_t h;
    if (!made) {
        if (!rd(lba[0], sec)) return -1;
        memcpy(&h, sec, sizeof h);
        if (!memcmp(h.magic, magic, 4) && h.what == secs && h.check == check_of(&h, sizeof h - 4)) {
            *id = h.id;
            return 1;
        }
    }
    if (!make) return 0;
    // (its sectors hold whatever the card had there: with a new id none of it counts)
    memset(sec, 0, sizeof sec);
    memcpy(h.magic, magic, 4);
    h.id = *id = new_id();
    h.what = secs;
    h.check = check_of(&h, sizeof h - 4);
    memcpy(sec, &h, sizeof h);
    return wr(lba[0], sec) ? 1 : -1;
}

// ---- pictures -----------------------------------------------------------------------------
static bool chunk_open(int k, bool make) {
    const int r = file_open(k, "A26P", CHUNK_SECS, R->lba[k], &chunk_id[k], make);
    if (r == 0) return false;
    chunks = (uint8_t)(k + 1);
    if (r < 0) return !make;            // someone else's file of that name: left alone
    chunk_ok |= 1ull << k;
    for (int i = 0; i < ST_PER; i++) {
        pic_t *const p = &R->pic[k * ST_PER + i];
        *p = (pic_t){0};
        if (!rd(R->lba[k][1 + i * ST_SECTORS], sec)) {
            p->state = BAD;
            continue;
        }
        pic_head_t h;
        memcpy(&h, sec, sizeof h);
        if (memcmp(h.magic, "PIC1", 4) || h.id != chunk_id[k] || h.slot != (uint32_t)i || h.check != check_of(&h, sizeof h - 4)) continue;
        const int old = st_find(h.crc);
        if (old >= 0) {                 // two pictures of a game: the newer one
            if (R->pic[old].seq > h.seq) continue;
            R->pic[old].state = FREE;
        }
        p->crc = h.crc;
        p->seq = h.seq;
        p->yours = h.flags & 1;
        p->state = HERE;
        memcpy(p->sum, h.sum, sizeof p->sum);
        if (h.seq > seq) seq = h.seq;
    }
    return true;
}
int st_find(uint32_t crc) {
    for (int i = 0; i < chunks * ST_PER; i++)
        if (R->pic[i].crc == crc && R->pic[i].state == HERE) return i;
    return -1;
}
bool st_yours(int pic) { return pic >= 0 && R->pic[pic].yours; }
int st_count(void) {
    int n = 0;
    for (int i = 0; i < chunks * ST_PER; i++) n += R->pic[i].state == HERE;
    return n;
}
static uint32_t size_bytes(int size) { return (uint32_t)pic_sizes[size].w * pic_sizes[size].h / 4; }

bool st_read(int pic, int size, uint8_t *to) {
    pic_t *const p = &R->pic[pic];
    const uint32_t *const lba = &R->lba[pic / ST_PER][2 + pic % ST_PER * ST_SECTORS + pic_sizes[size].at / 512], n = size_bytes(size);
    for (uint32_t k = 0; k * 512 < n; k++) {
        if (!rd(lba[k], sec)) return false;                 // (perhaps the card is out: the picture stays)
        memcpy(to + k * 512, sec, n - k * 512 < 512 ? n - k * 512 : 512);
    }
    if (a26_crc32(to, n) == p->sum[size]) return true;
    p->state = BAD;                     // spoiled: this place isn't used again until the next start
    return false;
}
const uint8_t *st_place(int pic) {
    return rd(R->lba[pic / ST_PER][2 + pic % ST_PER * ST_SECTORS + PIC_PLACE / 512], sec) ? sec + PIC_PLACE % 512 : NULL;
}
uint8_t *st_put_room(void) { return put_job == -1 ? R->put : NULL; }
void st_put(uint32_t crc, bool yours) {
    if (put_job != -1 || st_why || st_full || !fs->write) return;
    put_crc = crc;
    put_yours = yours;
    put_job = -2;
}
// a place nobody needs
static int place(void) {
    for (int k = 0; k < ST_CHUNKS; k++) {
        if (k >= chunks && !chunk_open(k, true)) return -1;
        if (!(chunk_ok >> k & 1)) continue;
        for (int i = k * ST_PER; i < (k + 1) * ST_PER; i++)
            if (R->pic[i].state == FREE) return i;
    }
    st_full = true;
    return -1;
}
static void put_step(void) {
    if (put_job == -2) {
        put_slot = place();
        put_job = put_slot < 0 ? -1 : 0;
        return;
    }
    pic_t *const p = &R->pic[put_slot];
    const uint32_t *const lba = &R->lba[put_slot / ST_PER][1 + put_slot % ST_PER * ST_SECTORS];
    if (put_job < ST_SECTORS - 1) {
        memcpy(sec, R->put + put_job * 512, 512);
        if (!wr(lba[1 + put_job], sec)) put_job = -1;
        else put_job++;
        return;
    }
    // the header: from here it's this game's picture
    pic_head_t h = {.magic = {'P', 'I', 'C', '1'}, .id = chunk_id[put_slot / ST_PER], .slot = (uint32_t)(put_slot % ST_PER),
                    .crc = put_crc, .seq = seq + 1, .flags = put_yours};
    for (int k = 0; k < PIC_SIZES; k++) h.sum[k] = a26_crc32(R->put + pic_sizes[k].at, size_bytes(k));
    h.check = check_of(&h, sizeof h - 4);
    memset(sec, 0, sizeof sec);
    memcpy(sec, &h, sizeof h);
    put_job = -1;
    if (!wr(lba[0], sec)) return;
    const int old = st_find(put_crc);
    if (old >= 0) R->pic[old].state = FREE;
    *p = (pic_t){.crc = put_crc, .seq = ++seq, .yours = put_yours, .state = HERE};
    memcpy(p->sum, h.sum, sizeof p->sum);
}

// ---- the state ----------------------------------------------------------------------------
static rec_t *rec_of(uint32_t crc) {
    for (uint32_t i = 0; i < nrec; i++)
        if (R->rec[i].crc == crc) return &R->rec[i];
    return NULL;
}
unsigned st_flags(uint32_t crc) {
    const rec_t *const r = rec_of(crc);
    return r ? r->flags : 0;
}
void st_changed(void) { state_dirty = true; }
void st_set_flags(uint32_t crc, unsigned set, unsigned clear) {
    rec_t *r = rec_of(crc);
    if (!r) {
        if (!set) return;
        if (nrec < ST_RECS) {
            r = &R->rec[nrec++];
        } else {                        // full: the game played longest ago that isn't a favorite goes
            for (uint32_t i = 0; i < nrec; i++)
                if (!(R->rec[i].flags & ST_FAV) && (!r || R->rec[i].stamp < r->stamp)) r = &R->rec[i];
            if (!r) return;
        }
        *r = (rec_t){.crc = crc};
    }
    const uint8_t f = (uint8_t)((r->flags | set) & ~clear);
    if (f == r->flags && !(set & ST_PLAYED)) return;
    r->flags = f;
    if (set & ST_PLAYED) r->stamp = (uint16_t)(stamp < 65535 ? ++stamp : stamp);
    state_dirty = true;
}
static bool copy_read(int c, uint32_t *n) {                 // -> R->image
    const uint32_t *const lba = &R->state_lba[2 + c * COPY_SECS];
    if (!rd(lba[0], sec)) return false;
    state_head_t h;
    memcpy(&h, sec, sizeof h);
    if (memcmp(h.magic, "STA1", 4) || h.id != state_id || h.n > ST_RECS || h.check != check_of(&h, sizeof h - 4)) return false;
    memcpy(R->image, sec, 512);
    const uint32_t bytes = h.n * (uint32_t)sizeof(rec_t);
    for (uint32_t k = 0; k * 512 < bytes; k++) {
        if (!rd(lba[1 + k], sec)) return false;
        memcpy(R->image + 512 * (k + 1), sec, 512);
    }
    *n = h.n;
    return a26_crc32(R->image + 512, bytes) == h.sum;
}
static void state_open(void) {
    state_there = file_open(STATE_FILE, "A26S", STATE_SECS, R->state_lba, &state_id, false) > 0;
    if (!state_there) return;
    for (int c = 0; c < 2; c++) {
        uint32_t n;
        state_head_t h;
        if (!copy_read(c, &n)) continue;
        memcpy(&h, R->image, sizeof h);
        if (h.seq <= state_seq) continue;
        state_seq = h.seq;
        stamp = h.stamp;
        st_set = (st_set_t){.view = h.view, .filter = h.filter, .mouse = h.mouse < 3 ? h.mouse : 0, 
                             .roller = h.roller < 9 ? h.roller % 3 : 0, .drive = h.roller < 9 ? h.roller / 3 : 0, .last = h.last};
        nrec = n;
        memcpy(R->rec, R->image + 512, n * sizeof(rec_t));
        state_at = (uint8_t)!c;
    }
    // a game that was being tried when the power went
    if (!rd(R->state_lba[1], sec)) return;
    try_t t;
    memcpy(&t, sec, sizeof t);
    if (memcmp(t.magic, "TRY1", 4) || t.id != state_id || t.check != check_of(&t, sizeof t - 4) || !t.crc) return;
    trying = t;
    try_was = true;
    if (t.tries >= 3 && st_find(t.crc) < 0) st_set_flags(t.crc, ST_NOPIC, 0);
}
void st_trying(uint32_t crc) {
    if (st_why || (crc == trying.crc && !try_was)) return;
    trying.tries = !crc ? 0 : crc == trying.crc ? trying.tries + 1 : 1;
    try_was = false;
    trying.crc = crc;
    try_dirty = true;
}
static bool try_write(void) {
    try_dirty = false;
    memcpy(trying.magic, "TRY1", 4);
    trying.id = state_id;
    trying.check = check_of(&trying, sizeof trying - 4);
    memset(sec, 0, sizeof sec);
    memcpy(sec, &trying, sizeof trying);
    return wr(R->state_lba[1], sec);
}
static bool state_make(void) {
    if (state_there) return true;
    state_there = file_open(STATE_FILE, "A26S", STATE_SECS, R->state_lba, &state_id, true) > 0;
    if (!state_there) state_dirty = try_dirty = false;
    return state_there;
}
static void state_step(void) {
    if (state_job < 0) {                // a new copy, over the older one: its records, then its header
        state_dirty = false;
        memset(R->image, 0, sizeof R->image);
        memcpy(R->image + 512, R->rec, nrec * sizeof(rec_t));
        state_head_t h = {.magic = {'S', 'T', 'A', '1'}, .id = state_id, .seq = ++state_seq, .n = nrec, .last = st_set.last, .stamp = stamp,
                          .view = st_set.view, .filter = st_set.filter, .mouse = st_set.mouse, .roller = (uint8_t)(st_set.roller + 3 * st_set.drive)};
        h.sum = a26_crc32(R->image + 512, nrec * (uint32_t)sizeof(rec_t));
        h.check = check_of(&h, sizeof h - 4);
        memcpy(R->image, &h, sizeof h);
        state_job = (int)((nrec * sizeof(rec_t) + 511) / 512);
        return;
    }
    memcpy(sec, R->image + state_job * 512, 512);
    if (!wr(R->state_lba[2 + state_at * COPY_SECS + state_job], sec)) {
        state_job = -1;
        return;
    }
    if (--state_job < 0) state_at ^= 1;
}

// ---- the writes ---------------------------------------------------------------------------
bool st_step(bool now) {
    if (!R || st_why || !fs->write) {
        put_job = state_job = -1;
        try_dirty = state_dirty = false;
        return false;
    }
    if (try_dirty) {
        if (state_make()) try_write();
        return true;
    }
    if (state_job >= 0) {
        state_step();
        return true;
    }
    if (put_job != -1) {
        put_step();
        return true;
    }
    if (state_dirty && now) {
        if (state_make()) state_step();
        return true;
    }
    return false;
}
// is there something st_step(false) would do?
bool st_busy(void) { return R && !st_why && fs->write && (try_dirty || state_job >= 0 || put_job != -1); }
void st_finish(void) {
    if (!R) return;
    if (put_job == -2) put_job = -1;    // (not begun: let it go)
    st_trying(0);
    while (st_step(true)) {}
}

// ---- GAMES.DAT ----------------------------------------------------------------------------
typedef struct { char magic[4]; uint32_t id, n, sum, check; } games_head_t;

st_game_t *st_games(uint32_t *n) {
    *n = 0;
    if (file_open(GAMES_FILE, "A26G", GAMES_SECS, R->games_lba, &games_id, false) <= 0) return R->games;
    games_head_t h;
    if (!rd(R->games_lba[1], sec)) return R->games;
    memcpy(&h, sec, sizeof h);
    if (memcmp(h.magic, "GAM1", 4) || h.id != games_id || h.n > ST_GAMES - 32 || h.check != check_of(&h, sizeof h - 4)) return R->games;
    const uint32_t bytes = h.n * (uint32_t)sizeof(st_game_t);
    for (uint32_t k = 0; k * 512 < bytes; k++) {
        if (!rd(R->games_lba[2 + k], sec)) return R->games;
        memcpy((uint8_t *)R->games + k * 512, sec, 512);
    }
    if (a26_crc32((const uint8_t *)R->games, bytes) == h.sum) *n = h.n;
    return R->games;
}
void st_games_write(uint32_t n) {
    if (n > ST_GAMES - 32) n = ST_GAMES - 32;
    if (file_open(GAMES_FILE, "A26G", GAMES_SECS, R->games_lba, &games_id, true) <= 0) return;
    memset(sec, 0, sizeof sec);
    if (!wr(R->games_lba[1], sec)) return;                  // (cut from here on, there's no list, and the next start makes it)
    const uint32_t bytes = n * (uint32_t)sizeof(st_game_t);
    for (uint32_t k = 0; k * 512 < bytes; k++) {
        memcpy(sec, (const uint8_t *)R->games + k * 512, 512);
        if (!wr(R->games_lba[2 + k], sec)) return;
    }
    games_head_t h = {.magic = {'G', 'A', 'M', '1'}, .id = games_id, .n = n, .sum = a26_crc32((const uint8_t *)R->games, bytes)};
    h.check = check_of(&h, sizeof h - 4);
    memset(sec, 0, sizeof sec);
    memcpy(sec, &h, sizeof h);
    wr(R->games_lba[1], sec);
}

void st_open(fs_t *f, uint8_t *room, uint32_t s) {
    fs = f;
    R = (room_t *)(void *)room;
    salt = s;
    chunks = 0;
    chunk_ok = 0;
    seq = nrec = stamp = state_seq = 0;
    state_at = 0;
    state_dirty = state_there = try_dirty = try_was = st_full = false;
    state_job = put_job = -1;
    memset(&trying, 0, sizeof trying);
    st_set = (st_set_t){0};
    st_why = fs->write ? ST_OK : ST_READONLY;
    folder_read();
    memset(R->pic, 0, sizeof R->pic);
    for (int k = 0; k < ST_CHUNKS; k++)
        if (R->file[k].name[0]) chunk_open(k, false);   // (one that's missing between them is left out)
    state_open();
}

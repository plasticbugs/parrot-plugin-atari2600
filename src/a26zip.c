// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26zip.c -- see a26zip.h.
#include "a26zip.h"

#include "a26.h"

static fs_t *fs;
static uint8_t *sec;                    // sector k of the file
static uint32_t k, size;
static bool failed;

static uint32_t get(uint32_t at, int n) {   // n bytes, the low one first
    uint32_t v = 0;
    for (int i = 0; i < n; i++, at++) {
        if (failed || at >= size) return 0;
        if (at / 512 != k) {
            k = at / 512;
            if ((k & 15) == 0 && a26_poll) a26_poll();
            const uint32_t lba = fs_lba(fs, k);
            if (!lba || !fs->read(lba, sec)) {
                failed = true;
                return 0;
            }
        }
        v |= (uint32_t)sec[at % 512] << 8 * i;
    }
    return v;
}

int zip_find(fs_t *f, uint8_t *sector, uint32_t bytes, zip_t *z) {
    fs = f, sec = sector, size = bytes, k = ~0u, failed = false;
    int found = 0;
    if (size >= 98 && get(0, 4) == 0x04034b50) {
        uint32_t end = size - 22;           // the end record (a comment may follow it)
        const uint32_t stop = end > 0xffff ? end - 0xffff : 0;
        while ((get(end, 4) != 0x06054b50 || end + 22 + get(end + 20, 2) != size) && end > stop && !failed) end--;
        int left = (int)get(end + 10, 2);
        for (uint32_t at = get(end + 16, 4); left-- && !found && get(at, 4) == 0x02014b50;) {
            const uint32_t how = get(at + 10, 2), n = get(at + 28, 2), name = get(at + 46 + n - 4, 4) | 0x20202000u, local = get(at + 42, 4);
            *z = (zip_t){.crc = get(at + 16, 4), .packed = get(at + 20, 4), .size = get(at + 24, 4), .deflated = how == 8};
            // (.bin or .a26, no password)
            if (n > 4 && (name == 0x6e69622eu || name == 0x3632612eu) && (how == 8 || (!how && z->packed == z->size)) && !(get(at + 8, 2) & 1) &&
                z->size >= 1024 && z->size <= A26_ROM_MAX && z->packed < size && get(local, 4) == 0x04034b50) {
                z->at = local + 30 + get(local + 26, 2) + get(local + 28, 2);
                found = z->at < size && z->packed <= size - z->at;
            }
            at += 46 + n + get(at + 30, 2) + get(at + 32, 2);
        }
    }
    return failed ? -1 : found;
}

// ---- deflate (RFC 1951) -----------------------------------------------------------------
// A code is known by how many symbols have each length, and the symbols in
// order. It's read a bit at a time: a game is small.
typedef struct { uint16_t count[16], symbol[288]; } code_t;
typedef struct { code_t sym, dist; uint8_t length[320]; } room_t;
_Static_assert(sizeof(room_t) <= ZIP_ROOM, "ZIP_ROOM");
static const uint8_t *in, *in_end;
static uint32_t held;                       // bits read and not used: n_held of them
static int n_held;

static uint32_t bits(int n) {
    while (n_held < n) {
        if (in == in_end) {
            failed = true;
            return 0;
        }
        held |= (uint32_t)*in++ << n_held;
        n_held += 8;
    }
    const uint32_t v = held & ((1u << n) - 1);
    held >>= n;
    n_held -= n;
    return v;
}
static unsigned symbol(const code_t *c) {
    int code = 0, first = 0, at = 0;
    for (int len = 1; len < 16 && !failed; len++) {
        code |= (int)bits(1);
        const int n = c->count[len];
        if (code - n < first) return c->symbol[at + code - first];
        at += n;
        first = (first + n) << 1;
        code <<= 1;
    }
    failed = true;
    return 256;
}
static void code_from(code_t *c, const uint8_t *length, unsigned n) {
    uint16_t at[16];
    int left = 1;
    for (int l = 0; l < 16; l++) c->count[l] = 0;
    for (unsigned s = 0; s < n; s++) c->count[length[s]]++;
    at[1] = 0;
    for (int l = 1; l < 16; l++) {
        left = left * 2 - c->count[l];
        if (left < 0) {                     // (more codes than there can be)
            failed = true;
            return;
        }
        if (l < 15) at[l + 1] = (uint16_t)(at[l] + c->count[l]);
    }
    for (unsigned s = 0; s < n; s++)
        if (length[s]) c->symbol[at[length[s]]++] = (uint16_t)s;
}

bool zip_unpack(const zip_t *z, const uint8_t *from, uint8_t *to, void *room) {
    room_t *const r = room;
    uint8_t *o = to, *const end = to + z->size;
    in = from, in_end = from + z->packed, held = 0, n_held = 0, failed = false;
    bool last = false;
    if (!z->deflated) {
        while (o < end) *o++ = *in++;       // (as many as are packed: zip_find saw to it)
        return true;
    }
    while (!last && !failed) {
        last = bits(1);
        const uint32_t kind = bits(2);
        if (kind == 0) {
            n_held = 0, held = 0;
            uint32_t n = bits(8);
            n |= bits(8) << 8;
            const uint32_t not = bits(8);
            if ((n ^ (not | bits(8) << 8)) != 0xffff || n > (uint32_t)(in_end - in) || n > (uint32_t)(end - o)) return false;
            while (n--) *o++ = *in++;
            continue;
        }
        if (kind == 3) return false;
        unsigned nsym = 288, ndist = 30;
        if (kind == 1) {
            for (unsigned s = 0; s < 318; s++) r->length[s] = s < 144 ? 8 : s < 256 ? 9 : s < 280 ? 7 : s < 288 ? 8 : 5;
        } else {
            static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            nsym = bits(5) + 257, ndist = bits(5) + 1;
            const unsigned n = bits(4) + 4;
            if (nsym > 286 || ndist > 30) return false;
            for (unsigned s = 0; s < 19; s++) r->length[order[s]] = s < n ? (uint8_t)bits(3) : 0;
            code_from(&r->sym, r->length, 19);
            for (unsigned s = 0; s < nsym + ndist && !failed;) {
                const unsigned v = symbol(&r->sym);
                if (v < 16) {
                    r->length[s++] = (uint8_t)v;
                    continue;
                }
                const uint8_t again = v == 16 && s ? r->length[s - 1] : 0;
                unsigned times = v == 16 ? 3 + bits(2) : v == 17 ? 3 + bits(3) : 11 + bits(7);
                if ((v == 16 && !s) || s + times > nsym + ndist) return false;
                while (times--) r->length[s++] = again;
            }
        }
        if (failed) return false;
        code_from(&r->sym, r->length, nsym);
        code_from(&r->dist, r->length + nsym, ndist);
        while (!failed) {
            unsigned v = symbol(&r->sym);
            if (v == 256) break;
            if (v < 256) {
                if (o == end) return false;
                *o++ = (uint8_t)v;
                continue;
            }
            v -= 257;
            if (v > 28) return false;
            int e = v < 8 || v == 28 ? 0 : (int)(v - 4) >> 2;
            uint32_t n = v == 28 ? 258 : v < 8 ? 3 + v : 3 + ((4 + (v & 3)) << e);
            n += bits(e);
            v = symbol(&r->dist);
            if (v > 29) return false;
            e = v < 4 ? 0 : (int)(v - 2) >> 1;
            uint32_t back = v < 4 ? 1 + v : 1 + ((2 + (v & 1)) << e);
            back += bits(e);
            if (failed || back > (uint32_t)(o - to) || n > (uint32_t)(end - o)) return false;
            for (; n; n--, o++) *o = o[-(int)back];
        }
    }
    return !failed && o == end;
}

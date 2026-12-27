// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// zip.c DIR -- src/a26zip.c with the zips mkzip.py made in DIR (NAME.zip, and
// NAME.want if there's a game in it), and with the same ones spoiled
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a26.h"
#include "a26zip.h"

static uint8_t *file, *packed, *out;
static size_t size;
void (*a26_poll)(void);
uint32_t fs_lba(fs_t *fs, uint32_t k) { (void)fs; return k * 512 < size ? k + 1 : 0; }
static bool rd(uint32_t lba, uint8_t *to) {
    const size_t at = (size_t)(lba - 1) * 512;
    memset(to, 0, 512);
    memcpy(to, file + at, size - at < 512 ? size - at : 512);
    return true;
}
static fs_t fs;
static uint8_t sector[512];
static uint16_t room[ZIP_ROOM / 2];

static int unpack(zip_t *z) {               // as main.c does: 1 it came out right
    if (zip_find(&fs, sector, (uint32_t)size, z) <= 0) return 0;
    packed = malloc(z->packed);             // (just as big as they are, so a read past the end is seen)
    out = malloc(z->size);
    memcpy(packed, file + z->at, z->packed);
    const bool ok = zip_unpack(z, packed, out, room);
    free(packed);
    return ok ? 1 : -1;
}

int main(int argc, char **argv) {
    static const char *const names[] = {"plain", "stored", "second", "comment", "folder", "upper", "big", "fixed", "none", "locked", "notzip"};
    int bad = 0, spoiled = 0, caught = 0;
    fs.read = rd;
    if (argc < 2) return 2;
    for (unsigned t = 0; t < sizeof names / sizeof *names; t++) {
        char path[1000];
        uint8_t *want = NULL;
        size_t wants = 0;
        for (int w = 0; w < 2; w++) {
            snprintf(path, sizeof path, "%s/%s.%s", argv[1], names[t], w ? "want" : "zip");
            FILE *f = fopen(path, "rb");
            uint8_t *b = f ? malloc(1 << 20) : NULL;
            const size_t n = f ? fread(b, 1, 1 << 20, f) : 0;
            if (f) fclose(f);
            if (w) want = b, wants = n;
            else file = b, size = n;
        }
        zip_t z;
        const int r = unpack(&z);
        if (r != (want != NULL) || (want && (z.size != wants || memcmp(out, want, wants)))) bad++, printf("FAIL: %s.zip: %d\n", names[t], r);
        if (r) free(out);
        srand(t + 1);
        for (int k = 0; r && k < 3000; k++) {               // a byte wrong, or two: no harm, and never more bytes than fit
            const size_t a = (size_t)rand() % size, b = (size_t)rand() % size;
            const uint8_t x = file[a], y = file[b];
            file[a] = (uint8_t)rand(), file[b] ^= (uint8_t)(k & 1 ? 1 << (k >> 1 & 7) : 0);
            const int s = unpack(&z);
            if (s) free(out);
            spoiled++, caught += s != 1;
            file[b] = y, file[a] = x;
        }
        free(file), free(want);
    }
    if (!bad) printf("zip: all right (%d spoiled ones, %d of them turned down before the CRC)\n", spoiled, caught);
    return bad != 0;
}

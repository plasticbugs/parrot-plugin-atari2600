// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// fmt.c -- src/a26fmt.c says what the C library's snprintf says
#include <limits.h>
#include <stdio.h>
#include <string.h>
#define FMT(name) a26_##name
#include "a26fmt.c"

static int bad;
#define SAME(max, ...) do { \
        char x[80], y[80]; \
        memset(x, '#', sizeof x), memset(y, '#', sizeof y); \
        const int m = snprintf(x, max, __VA_ARGS__), n = a26_snprintf(y, max, __VA_ARGS__); \
        if (m != n || memcmp(x, y, sizeof x)) bad++, printf("FAIL: \"%s\" for \"%s\"\n", y, x); \
    } while (0)

int main(void) {
    SAME(80, "%d %i %u %x %X %c %s %%", -5, INT_MIN, UINT_MAX, 0xbeefu, 0xbeefu, 'q', "text");
    SAME(80, "%lu %ld %lx %zu %08lx %02x %04X", 123456789ul, -9l, 0xabcul, (size_t)77, 0x12ful, 7u, 0xau);
    SAME(80, "[%5d] [%-5d] [%05d] [%5s] [%-5s] [%.3s] [%.30s] [%*d] [%.*s]", -42, -42, -42, "ab", "ab", "abcdef", "abc", 6, 3, 2, "xyz");
    SAME(80, "%s%s%s", "", "  ", "1983");
    SAME(10, "%s of %d", "a long one", 12);
    SAME(1, "%d", 5);
    SAME(80, "%d%%", 0);
    if (!bad) puts("fmt: all right");
    return bad != 0;
}

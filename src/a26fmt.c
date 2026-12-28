// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26fmt.c -- a small snprintf in place of the Pico SDK's, which is 3 KB of
// RAM: %d %i %u %x %X %c %s %p %%, with 0, -, a width, a precision for %s,
// and l, h, z (all of 32 bits here). CMakeLists.txt takes the SDK's out.
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !defined(FMT) && defined(_MSC_VER)
#define FMT(name) a26_##name                    // (the simulator on Windows has its C library's, and can't have two)
#elif !defined(FMT)
#define FMT(name) name
#endif
int FMT(vsnprintf)(char *to, size_t max, const char *f, va_list a);
int FMT(snprintf)(char *to, size_t max, const char *f, ...);

int FMT(vsnprintf)(char *to, size_t max, const char *f, va_list a) {
    size_t n = 0;
#define PUT(c) do { const char c_ = (c); if (n + 1 < max) to[n] = c_; n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') {
            PUT(*f);
            continue;
        }
        bool zero = false, left = false, minus = false;
        int width = 0, most = -1;
        for (f++; *f == '0' || *f == '-'; f++) *f == '0' ? (zero = true) : (left = true);
        for (; *f >= '0' && *f <= '9'; f++) width = width * 10 + *f - '0';
        if (*f == '*') width = va_arg(a, int), f++;
        if (*f == '.') {
            most = 0;
            for (f++; *f >= '0' && *f <= '9'; f++) most = most * 10 + *f - '0';
            if (*f == '*') most = va_arg(a, int), f++;
        }
        bool wide = false;
        for (; *f == 'l' || *f == 'h' || *f == 'z'; f++) wide |= *f != 'h';
        char b[24], *s = b + sizeof b;
        int len = 0;
        if (!*f) break;
        if (*f == 's') {
            s = va_arg(a, char *);
            if (!s) s = (char *)(uintptr_t)"(null)";
            while ((most < 0 || len < most) && s[len]) len++;
        } else if (*f == 'c' || *f == '%') {
            *--s = *f == 'c' ? (char)va_arg(a, int) : '%';
            len = 1;
        } else {
            const bool sign = *f == 'd' || *f == 'i';
            const unsigned base = sign || *f == 'u' ? 10 : 16;
            unsigned long v = *f == 'p' ? (unsigned long)(uintptr_t)va_arg(a, void *)
                              : wide ? va_arg(a, unsigned long) : sign ? (unsigned long)(long)va_arg(a, int) : va_arg(a, unsigned);
            if (sign && (long)v < 0) minus = true, v = 0 - v;
            do *--s = (char)((v % base < 10 ? '0' : (*f == 'X' ? 'A' : 'a') - 10) + v % base), len++; while (v /= base);
            if (minus && !zero) *--s = '-', len++, minus = false;
            if (minus) {
                PUT('-');
                width--;
            }
        }
        if (!left)
            for (; width > len; width--) PUT(zero ? '0' : ' ');
        for (int i = 0; i < len; i++) PUT(s[i]);
        for (; width > len; width--) PUT(' ');
    }
    if (max) to[n < max ? n : max - 1] = 0;
    return (int)n;
}
int FMT(snprintf)(char *to, size_t max, const char *f, ...) {
    va_list a;
    va_start(a, f);
    const int n = FMT(vsnprintf)(to, max, f, a);
    va_end(a);
    return n;
}

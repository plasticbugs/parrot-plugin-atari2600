// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// page.c -- the browser's page moves (src/a26page.h): every title is shown on
// the way down and on the way up, from any row and any first page
#include <stdio.h>
#include <string.h>
#include "a26page.h"

static int bad;
#define CHECK(c) do { if (!(c) && bad++ < 9) printf("FAIL %s: n %d rows %d top %d row %d\n", #c, n, rows, top0, row); } while (0)
static char shown[1000];
static void show(int top, int rows, int n) { for (int i = top; i < top + rows && i < n; i++) shown[i] = 1; }

int main(void) {
    static const int sizes[] = {1, 5, 6, 7, 15, 16, 17, 32, 33, 728};
    int runs = 0;
    for (int rows = 6; rows <= 16; rows += 10)
        for (unsigned s = 0; s < sizeof sizes / sizeof *sizes; s++)
            for (int n = sizes[s], top0 = 0; top0 < rows && top0 < n; top0 += rows == 6 ? 6 : 1)
                for (int row = 0; row < rows && top0 + row < n; row++, runs++) {
                    page_t p = {-1, -1, 0};
                    int top = top0, cur = top0 + row, steps = 0;
                    memset(shown, 0, sizeof shown);
                    show(top, rows, n);
                    while (top + rows < n && steps++ < 1000) {
                        const int t = top, c = cur;
                        page_move(&p, 1, rows, n, &top, &cur);
                        CHECK(top == t + rows && cur >= top && cur < n && (cur - top == row || cur == n - 1));
                        show(top, rows, n);
                        page_t q = p;
                        int t2 = top, c2 = cur;
                        page_move(&q, -1, rows, n, &t2, &c2);           // back: where it was
                        CHECK(t2 == t && c2 == c);
                    }
                    CHECK(!memchr(shown + top0, 0, (size_t)(n - top0)));
                    page_move(&p, 1, rows, n, &top, &cur);
                    CHECK(cur == n - 1 && top + rows >= n);
                    memset(shown, 0, sizeof shown);
                    show(top, rows, n);
                    while (top > 0 && steps++ < 1000) {
                        page_move(&p, -1, rows, n, &top, &cur);
                        CHECK(cur == (top + row < n ? top + row : n - 1));
                        show(top, rows, n);
                    }
                    CHECK(!memchr(shown, 0, (size_t)n));
                    page_move(&p, -1, rows, n, &top, &cur);
                    CHECK(top == 0 && cur == 0);
                }
    if (!bad) printf("pages: every title shown both ways, from %d places\n", runs);
    return bad != 0;
}

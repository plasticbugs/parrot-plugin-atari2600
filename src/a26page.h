// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26page.h -- a page up or down in a list: the page moves by a whole page, so
// no title is passed over, and the cursor keeps its row. The last page may be
// a short one. The row is remembered: a short page, or the list's end, moves
// the cursor up, and a page back puts it where it was.
#ifndef A26PAGE_H
#define A26PAGE_H
typedef struct { int top, cur, row; } page_t;   // the last page move's end, and its row
static inline void page_move(page_t *p, int way, int rows, int n, int *top, int *cur) {
    if (p->top != *top || p->cur != *cur) p->row = *cur - *top;     // (another key has been used since)
    if (way > 0 && *top + rows >= n) *cur = n - 1;
    else if (way < 0 && *top <= 0) *cur = 0;
    else {
        *top += way > 0 ? rows : -rows;
        if (*top < 0) *top = 0;
        *cur = *top + p->row;
        if (*cur >= n) *cur = n - 1;
    }
    p->top = *top;
    p->cur = *cur;
}
#endif

// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26shot.c -- a frame on its way to the card (a26main.h).
#include "a26main.h"

static int strip = -1;
static uint32_t crc_;
static bool yours_;

pic_frame_t *shot_room(void) { return strip < 0 && st_put_room() ? (pic_frame_t *)(void *)(big + BIG_FRAME) : NULL; }
void shot_begin(uint32_t crc, bool yours) {
    crc_ = crc;
    yours_ = yours;
    strip = 0;
}
bool shot_busy(void) { return strip >= 0 || !st_put_room(); }
bool shot_step(void) {
    if (strip < 0) return st_step(false);
    pic_encode((const pic_frame_t *)(const void *)(big + BIG_FRAME), strip, st_put_room());
    if (++strip == PIC_STRIPS) {
        strip = -1;
        st_put(crc_, yours_);
    }
    return true;
}

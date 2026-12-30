// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// test/bench.c -- the 2600 for a frame each list, for tools/armcount (the
// commands are in docs/BENCH.md). The game comes in with --load bench_data=GAME.
#include <stdint.h>
#include <string.h>

#include "a26.h"
#include "a26cv.h"
#include "benchclock.h"

uint8_t bench_data[0x10000];
uint32_t bench_size = 0;
static uint8_t work[A26_WORK], list[4096];
static uint32_t frame;

static void bench_list(void) {
    if (!frame) {
        uint32_t n = sizeof bench_data;
        while (n > 2048 && !bench_data[n - 1]) n--;
        uint32_t z = 2048;
        while (z < n) z *= 2;
        if (n > 10240 && n <= 10496) z = 10495;
        if (n > 8192 && n <= 8448) z = 8448;                // (a Supercharger's tape)
        a26_load(bench_data, z, work);
        a26cv_init();
        a26cv_start();
#ifdef BENCH_EVERY
        a26cv_every = BENCH_EVERY;
#endif
        a26_out = a26cv_px;
    }
    frame++;
    a26_in.console = (uint8_t)(A26_COLOUR | (frame >= 60 && frame < 70 ? A26_RESET : 0));
    a26_in.joy[0] = frame > 120 && frame / 20 % 3 == 0 ? A26_FIRE | A26_RIGHT : 0;
    a26_frame();
    a26cv_frame();
    if (a26cv_want_picture()) a26cv_picture();
    a26cv_list(list);
}

#ifdef BENCH_HOST
void bench_mark(void);
#else
void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }
#endif

int main(void) {
    bench_load(bench_data, sizeof bench_data);
    for (;;) {
        bench_list();
        bench_mark();
    }
}

#ifndef BENCH_HOST
extern uint32_t __stack_top;
void __attribute__((naked, noreturn)) _start(void) {
    __asm volatile("ldr sp, =__stack_top\n bl main\n b .");
}
void *_sbrk(int n) { (void)n; return (void *)-1; }
#endif

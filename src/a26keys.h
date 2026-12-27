// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26keys.h -- a USB keyboard, for the browser and the games: which of the
// keys that move are held, and what was typed.
//   arrows      the stick
//   Space, Ctrl the fire button (in the browser Space and Enter play)
//   0-9 * #     the keypad
//   P, F12      keep this picture (in a game)
//   Esc         back to the browser
#pragma once
#include <stdint.h>

#include "cvinput.h"
#include "cvusb.h"

enum { KEY_ENTER = 13, KEY_ESC = 27, KEY_PGUP = 128, KEY_PGDN, KEY_HOME, KEY_END, KEY_F12 };
typedef struct {
    uint8_t held;                           // CVIN_UP ... CVIN_FIRE_L
    int8_t digit;                           // the keypad key held (cvinput.h's), -1 none
    uint8_t typed;                          // the key that went down: a character or KEY_*, 0 none
} a26keys_t;

// once a frame
static inline void a26keys_update(a26keys_t *k) {
    cvkey_t e;
    k->typed = 0;
    while (cvusb_key(&e)) {
        uint8_t bit = 0, c = (uint8_t)e.ascii;
        switch (e.usage) {
        case 0x4f: bit = CVIN_RIGHT; break;
        case 0x50: bit = CVIN_LEFT; break;
        case 0x51: bit = CVIN_DOWN; break;
        case 0x52: bit = CVIN_UP; break;
        case 0x2c: case 0xe0: case 0xe4: bit = CVIN_FIRE_L; break;
        case 0x4a: c = KEY_HOME; break;
        case 0x4b: c = KEY_PGUP; break;
        case 0x4d: c = KEY_END; break;
        case 0x4e: c = KEY_PGDN; break;
        case 0x45: c = KEY_F12; break;
        default: break;
        }
        if (e.down) k->held |= bit;
        else k->held &= (uint8_t)~bit;
        const int d = c >= '0' && c <= '9' ? c - '0' : c == '*' ? CVIN_STAR : c == '#' ? CVIN_HASH : -1;
        if (d >= 0 && e.down) k->digit = (int8_t)d;
        else if (d == k->digit) k->digit = -1;
        if (e.down && c) k->typed = c;
    }
}

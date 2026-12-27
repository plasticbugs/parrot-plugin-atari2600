// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26snd.h -- the TIA's two voices as the ColecoVision's SN76489, from its
// registers once a TV frame (and Pitfall II's three music voices).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define A26SND_MAX 12
typedef struct {
    uint8_t noise_ctl;          // the noise control byte last written (0xff: none yet)
} a26snd_t;

void a26snd_init(a26snd_t *s);
// the chip's writes for the registers as they are now: every pitch and
// volume (10 bytes), and the noise's control when it changes. The count.
int a26snd_psg(a26snd_t *s, bool quiet, uint8_t *out);

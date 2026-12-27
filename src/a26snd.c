// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26snd.c -- see a26snd.h.
//
// Each of the TIA's voices is a clock of 31.4 kHz divided by AUDF + 1, and
// then by what AUDC says, or fed to a shift register for noise. A tonal
// voice becomes one of the first two tones. Noise is the SN76489's white
// noise with its shift clock from the third tone, so it has the TIA's own
// pitch. A tone below 110 Hz, the lowest the chip's tones go (engines,
// rumbles), is its periodic noise, clocked by the third tone too: a pulse
// at a 15th of it. That one voice has to share, so when it's taken a low
// tone goes up by octaves instead.
#include "a26snd.h"

#include <string.h>

#include "a26.h"

#define TIA_X16 502392u                 // 31,399.5 Hz in 1/16 Hz
#define PSG_X16 (3579545u / 2u)         // 3,579,545 / 32 in 1/16 Hz: a tone's pitch is this over its N

// a linear volume (0-15) as the SN76489's attenuation (2 dB a step, 15 off)
static const uint8_t att_of[16] = {15, 12, 9, 7, 6, 5, 4, 3, 3, 2, 2, 1, 1, 1, 0, 0};
// AUDC: what divides the clock after AUDF (0: silent; 1: noise)
static const uint16_t div_of[16] = {0, 15, 465, 1, 2, 2, 31, 31, 1, 31, 31, 0, 6, 6, 93, 93};

void a26snd_init(a26snd_t *s) {
    memset(s, 0, sizeof *s);
    s->noise_ctl = 0xff;
}

static uint16_t clamp(uint32_t n) { return (uint16_t)(n < 1 ? 1 : n > 1023 ? 1023 : n); }

int a26snd_psg(a26snd_t *s, bool quiet, uint8_t *out) {
    uint16_t tone[3] = {0, 0, 0};
    uint8_t att[4] = {15, 15, 15, 15}, ctl = 0;
    int noise = -1, low = -1;
    uint32_t hz[2] = {0, 0};
    if (!quiet) {
        for (int ch = 0; ch < 2; ch++) {
            const unsigned c = a26_aud[ch] & 15, f = (a26_aud[2 + ch] & 31) + 1u, v = a26_aud[4 + ch] & 15;
            if (!div_of[c] || !v) continue;
            if (c == 8 || c == 3) {
                if (noise < 0 || v > (a26_aud[4 + noise] & 15u)) noise = ch;
                continue;
            }
            hz[ch] = TIA_X16 / (f * div_of[c]);
            if (hz[ch] < 110 * 16 && (low < 0 || v > (a26_aud[4 + low] & 15u))) low = ch;
        }
        if (noise >= 0) {
            low = -1;
            tone[2] = clamp(PSG_X16 * ((a26_aud[2 + noise] & 31) + 1u) / TIA_X16);
            att[3] = att_of[a26_aud[4 + noise] & 15];
            ctl = 0xe7;
        } else if (low >= 0) {
            tone[2] = clamp((PSG_X16 / 15 + hz[low] / 2) / hz[low]);
            att[3] = att_of[a26_aud[4 + low] & 15];
            ctl = 0xe3;
        }
        for (int ch = 0; ch < 2; ch++) {
            if (!hz[ch] || ch == low) continue;
            uint32_t h = hz[ch];
            while (h < 110 * 16) h *= 2;
            tone[ch] = clamp((PSG_X16 + h / 2) / h);
            att[ch] = att_of[a26_aud[4 + ch] & 15];
        }
        a26_dpc_voice_t m[3];
        if (a26_dpc_voices(m)) {                            // three tones at once, all at one volume
            for (int k = 0; k < 3; k++) {
                if (!m[k].on || !m[k].hz_x16 || att[k] < 15 || (k == 2 && ctl)) continue;
                uint32_t h = m[k].hz_x16;
                while (h < 110 * 16) h *= 2;
                tone[k] = clamp((PSG_X16 + h / 2) / h);
                att[k] = 5;
            }
        }
    }
    int at = 0;
    for (int k = 0; k < 3; k++) {
        out[at++] = (uint8_t)(0x80 | k << 5 | (tone[k] & 15));
        out[at++] = (uint8_t)(tone[k] >> 4);
        out[at++] = (uint8_t)(0x90 | k << 5 | att[k]);
    }
    out[at++] = (uint8_t)(0xf0 | att[3]);
    if (ctl && ctl != s->noise_ctl) {                       // (writing it starts the noise again: only when it changes)
        s->noise_ctl = ctl;
        out[at++] = ctl;
    }
    return at;
}

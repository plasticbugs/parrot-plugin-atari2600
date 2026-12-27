// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26.h -- the Atari 2600: its 6507, TIA, RIOT and carts, in plain C. The
// same files build for the cart, the Mac tests and the speed bench.
//
//   a26_load(rom, size, work, work_size);  // NULL, or why the cart can't run
//   for (;;) {
//       a26_in.joy[0] = A26_UP;            // the controls
//       a26_out = my_pixels;               // where the frame's lines go, or NULL
//       a26_frame();                       // to the game's next VSYNC
//   }
//
// The 6507 runs a bus access at a time, as the real one does (each cycle
// is one). The TIA (a26tia.c) catches up only when the game touches it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- carts ------------------------------------------------------------------------------
typedef enum {
    A26_AUTO, A26_2K, A26_4K, A26_F8, A26_F6, A26_F4, A26_E0, A26_E7, A26_3F, A26_3E, A26_FE,
    A26_UA, A26_CV, A26_FA, A26_F0, A26_0840, A26_EF, A26_DPC, A26_AR, A26_32IN1, A26_FV, A26_SB,
    A26_TYPES
} a26_type_t;
extern const char *const a26_type_names[A26_TYPES];

typedef struct {
    a26_type_t type;
    bool sc;                    // the Superchip's 128 bytes of RAM
    uint32_t size;
} a26_cart_t;
extern a26_cart_t a26_cart;

#define A26_ROM_MAX  0x40000    // 256 KB
#define A26_WORK     0x2000     // the cart's own RAM, and the Supercharger's 6 KB and ROM

// The cart's kind from its bytes. NULL, or why it can't run ("NEEDS AN ARM CHIP").
const char *a26_identify(const uint8_t *rom, uint32_t size, a26_cart_t *cart);
uint32_t a26_crc32(const uint8_t *p, uint32_t n);
uint32_t a26_crc32_more(uint32_t crc, const uint8_t *p, uint32_t n);     // carried on from crc (0 at the start)
// rom stays where it is, and is read as the game runs. work: A26_WORK bytes.
const char *a26_load(const uint8_t *rom, uint32_t size, uint8_t *work);
void a26_power(void);           // the console switched off and on (a 32 in 1 cart's next game)

// ---- the controls -----------------------------------------------------------------------
enum { A26_UP = 1, A26_DOWN = 2, A26_LEFT = 4, A26_RIGHT = 8, A26_FIRE = 16 };
enum { A26_RESET = 1, A26_SELECT = 2, A26_COLOUR = 8, A26_DIFF0_A = 0x40, A26_DIFF1_A = 0x80 };
typedef enum { A26_STICK, A26_PADDLES, A26_KEYPAD, A26_DRIVING } a26_ctl_t;
typedef struct {
    uint8_t joy[2];             // A26_UP ... held, for each port
    uint8_t console;            // A26_RESET, A26_SELECT held; A26_COLOUR and A26_DIFFn_A as the switches stand
    a26_ctl_t ctl[2];           // what's plugged into each port
    uint8_t paddle[4];          // 0 (fully right) to 255 (fully left)
    uint8_t paddle_fine[4];     // and 1/256ths of a step
    bool paddle_fire[4];
    uint16_t keypad[2];         // the 12 keys held: bit 0 is 1 ... bit 8 is 9, bit 9 *, bit 10 0, bit 11 #
    uint8_t wheel[2];           // the driving controller's position, 0-3
} a26_in_t;
extern a26_in_t a26_in;
// What the game seems to read, from how it has read its ports so far.
a26_ctl_t a26_guess_ctl(void);
// How the game asked for each paddle the last time, from when it let the capacitors go:
// when first and last (in colour clocks), and how often it wasn't full, and was.
typedef struct { uint32_t first, last; uint16_t empty, full; } a26_pot_t;
extern a26_pot_t a26_pot[4];
// Which paddle (0-3) a player (0, 1) needs: a few games for one ask for the
// second or the fourth, and in a few for two the first player has the second.
int a26_paddle_of(int player);

// ---- the picture ------------------------------------------------------------------------
#define A26_W 160
#define A26_LINES 320           // lines counted, from the start of VSYNC
#define A26_TOP 24              // the lines drawn: from this one (before it is VSYNC, and what no TV shows) ...
#define A26_ROWS 272            // ... this many
extern uint8_t *a26_out;        // A26_W * A26_ROWS bytes (4-byte aligned): colours 0-127 (COLUxx >> 1), or NULL
#define A26_OBJ 0x80            // set in the pixels of players, missiles and the ball
extern uint8_t a26_line_bk[A26_LINES];      // each line's background as it ended
extern uint8_t a26_blank[A26_LINES];        // 1: VBLANK was on for the whole line
extern uint8_t a26_line_obj[A26_LINES];     // 1: a player, a missile or the ball is on it
extern int a26_lines;           // the lines in the last frame
extern void (*a26_poll)(void);  // called every 64 lines or so, when set

// ---- the sound --------------------------------------------------------------------------
extern uint8_t a26_aud[6];      // AUDC0 AUDC1 AUDF0 AUDF1 AUDV0 AUDV1
extern uint16_t a26_vol_writes[2];          // writes to AUDV0 and 1 since the plugin cleared it (sampled sound)
typedef struct { bool on; uint32_t hz_x16; } a26_dpc_voice_t;
bool a26_dpc_voices(a26_dpc_voice_t v[3]);  // Pitfall II's music: false on other carts

// ---- the machine ------------------------------------------------------------------------
int a26_frame(void);            // to the next VSYNC (or A26_LINES lines): the lines run
extern uint8_t a26_ram[128];
extern uint32_t a26_cyc;        // the 6507's cycles (it wraps)
extern uint32_t a26_until;
extern bool a26_jammed;         // the 6507 stopped at a JAM instruction
uint16_t a26_pc(void);

// for the tests: every TIA write (register, value, the cycle), when set
extern void (*a26_tia_tap)(unsigned reg, unsigned value, uint32_t cyc);

// ---- inside -----------------------------------------------------------------------------
// the cart's 4 KB as 32 pages of 128 bytes; NULL pages go through a26_cart_read
extern const uint8_t *a26_map[64];            // the 6507's 8 KB by 128 bytes (NULL: a chip, or a switch), the cart last
#define a26_page (a26_map + 32)
extern void (*a26_snoop)(uint16_t a, uint8_t v);    // every access that isn't plain RAM or ROM, for carts that watch the bus
extern bool a26_hooks;
extern uint32_t a26_ram_mask;                 // which writes are the RAM and nothing else: (address & this) == $80
extern void (*a26_low_write)(unsigned r, uint8_t v);    // writes to $00-$3F, for carts switched there
extern const uint8_t *a26_latch_page;       // when set: a read of $F0xx comes from here, and
extern uint8_t a26_latch;                   // leaves its address here (the Supercharger)
extern void (*a26_stack)(uint16_t a, uint8_t v);        // the stack at $180-$1FF, for the FE carts
uint8_t a26_cart_read(uint16_t a);
void a26_cart_write(uint16_t a, uint8_t v);
extern uint8_t a26_bus;         // the last byte on the data bus

void a26_tia_reset(void);
uint8_t a26_tia_read(unsigned r);
void a26_tia_write(unsigned r, uint8_t v);
void a26_tia_line(void);        // finish the lines that are over
extern bool a26_frame_done;
void a26_tia_frame_start(void);

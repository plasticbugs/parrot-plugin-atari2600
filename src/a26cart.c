// license:BSD-3-Clause
// copyright-holders:Fabio Priuli, Cowering, Christian Speckner, Parrot Cart contributors
//
// a26cart.c -- the 2600's carts: how each kind switches its banks, and
// which kind a file is. The kinds and most of the bytes that give them
// away come from MAME's vcs_slot.cpp, rom.cpp, dpc.cpp and scharger.cpp
// (BSD 3-Clause), a few from 6502.ts's CartridgeDetector (MIT).
//
// The cart's 4 KB is 32 pages of 128 bytes. The 6507 reads a page through
// its pointer. A page with a switch or RAM in it has none, and comes here.
#include <string.h>

#include "a26.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define HOT __attribute__((section(".time_critical.a26cart")))
#else
#define HOT
#endif
// (for what's done once a game: small)
#if defined(__GNUC__) && !defined(__clang__)
#define COLD __attribute__((noinline, optimize("Os")))
#else
#define COLD
#endif

const char *const a26_type_names[A26_TYPES] = {"AUTO", "2K", "4K", "F8", "F6", "F4", "E0", "E7", "3F", "3E", "FE",
                                               "UA", "CV", "FA", "F0", "0840", "EF", "DPC", "AR", "32IN1", "FV", "SB"};

a26_cart_t a26_cart;
const uint8_t *a26_map[64];
void (*a26_snoop)(uint16_t a, uint8_t v);
void (*a26_low_write)(unsigned r, uint8_t v);
void (*a26_stack)(uint16_t a, uint8_t v);
const uint8_t *a26_latch_page;
uint8_t a26_latch;

static const uint8_t *rom;
static uint32_t rom_size;
static uint8_t *ram;                        // A26_WORK bytes
static const uint8_t *seg[4];               // the 1 KB pieces shown (4 KB carts: all from one bank)
static int bank;

// ---- which kind -------------------------------------------------------------------------
static int count_of(const uint8_t *p, uint32_t n, const char *sig, uint32_t len) {
    int k = 0;
    for (uint32_t i = 0; i + len <= n; i++)
        if (p[i] == (uint8_t)sig[0] && !memcmp(p + i, sig, len)) k++;
    return k;
}
#define HAS(s) count_of(p, n, s, sizeof(s) - 1)

// a Superchip's cart has the same 128 bytes twice where its RAM is, in every bank
static bool superchip(const uint8_t *p, uint32_t n) {
    for (uint32_t b = 0; b < n; b += 0x1000)
        if (memcmp(p + b, p + b + 0x80, 0x80)) return false;
    return true;
}

static bool e0_code(const uint8_t *p, uint32_t n) {
    return HAS("\x8d\xe0\x1f") || HAS("\x8d\xe0\x5f") || HAS("\x8d\xe9\xff") || HAS("\x0c\xe0\x1f") || HAS("\xad\xe0\x1f") ||
           HAS("\xad\xe9\xff") || HAS("\xad\xed\xff") || HAS("\xad\xf3\xbf");
}
static bool e7_code(const uint8_t *p, uint32_t n) {
    return HAS("\xad\xe2\xff") || HAS("\xad\xe5\xff") || HAS("\xad\xe5\x1f") || HAS("\xad\xe7\x1f") || HAS("\x0c\xe7\x1f") ||
           HAS("\x8d\xe7\xff") || HAS("\x8d\xe7\x1f");
}
static bool fe_code(const uint8_t *p, uint32_t n) {
    return HAS("\x20\x00\xd0\xc6\xc5") || HAS("\x20\xc3\xf8\xa5\x82") || HAS("\xd0\xfb\x20\x73\xfe") || HAS("\x20\x00\xf0\x84\xd6");
}

COLD const char *a26_identify(const uint8_t *p, uint32_t n, a26_cart_t *c) {
    *c = (a26_cart_t){A26_4K, false, n};
    if (n < 64) return "THE FILE IS TOO SMALL";
    if (n > A26_ROM_MAX) return "THE ROM IS TOO BIG";
    if (n % 8448 == 0 || n == 6144) {
        c->type = A26_AR;
        return NULL;
    }
    if (n >= 0x7000 && HAS("DPC+") >= 2) return "IT NEEDS AN ARM CHIP (DPC+)";
    if (n >= 0x8000 && (HAS("CDF") >= 3 || HAS("PLUSCDFJ"))) return "IT NEEDS AN ARM CHIP (CDF)";
    if (n >= 10240 && n <= 10496) {
        c->type = A26_DPC;
        return NULL;
    }
    if (n <= 0x800) {
        c->type = n == 0x800 && (HAS("\x9d\xff\xf3") || HAS("\x99\x00\xf4")) ? A26_CV : A26_2K;
    } else if (n <= 0x1000) {
        c->type = n == 0x1000 && (HAS("\x9d\xff\xf3") || HAS("\x99\x00\xf4")) ? A26_CV : A26_4K;
    } else if (n >= 0x2000 && n < 0x2100) {
        const bool f8 = HAS("\x8d\xf9\x1f") >= 2 || HAS("\x8d\xf9\xff") >= 2 || HAS("\x8d\xf9\x9f") >= 2;
        c->type = !memcmp(p, p + 0x1000, 0x1000) ? A26_4K                   // the same 4 KB twice
                  : superchip(p, 0x2000) ? A26_F8
                  : e0_code(p, n) ? A26_E0
                  : HAS("\x85\x3f") >= 2 && !f8 ? A26_3F
                  : HAS("\x8d\x40\x02") || HAS("\xad\x40\x02") || HAS("\xbd\x1f\x02") ? A26_UA
                  : !f8 && fe_code(p, n) ? A26_FE
                  : HAS("\x2c\xd0\xff") ? A26_FV
                  : HAS("\xad\x00\x08") >= 2 || HAS("\xad\x40\x08") >= 2 || HAS("\x2c\x00\x08") >= 2 || HAS("\x0c\x00\x08\x4c") >= 2 ||
                    HAS("\x0c\xff\x0f\x4c") >= 2 ? A26_0840
                  : A26_F8;
        c->sc = c->type == A26_F8 && superchip(p, 0x2000);
    } else if (n == 0x3000) {
        c->type = A26_FA;
    } else if (n == 0x4000) {
        c->type = superchip(p, n) ? A26_F6 : e7_code(p, n) ? A26_E7 : HAS("\x85\x3f") >= 4 && HAS("\x85\x3e") ? A26_3E : A26_F6;
        c->sc = c->type == A26_F6 && superchip(p, n);
    } else if (n == 0x8000) {
        c->type = superchip(p, n) ? A26_F4 : HAS("\x85\x3e\xa9\x00") ? A26_3E : HAS("\x85\x3f") >= 2 ? A26_3F : A26_F4;
        c->sc = c->type == A26_F4 && superchip(p, n);
    } else if (n == 0x10000) {
        c->type = !memcmp(p + 0xfff8, "EFEF", 4) || !memcmp(p + 0xfff8, "EFSC", 4) || HAS("\x0c\xe0\xff") || HAS("\xad\xe0\xff") ||
                          HAS("\x0c\xe0\x1f") || HAS("\xad\xe0\x1f") ? A26_EF
                  : HAS("\xad\xf0\xff") || HAS("\x8d\xf0\xff") || HAS("\xad\xf0\x1f") || HAS("\x8d\xf0\x1f") || HAS("\x2c\xf0\xff") ? A26_F0
                  : HAS("\x85\x3e\xa9\x00") ? A26_3E
                  : HAS("\x85\x3f") >= 2 ? A26_3F
                  : A26_32IN1;
        c->sc = c->type == A26_EF && superchip(p, n);
    } else if (n >= 0x20000) {
        c->type = HAS("\xbd\x00\x08") || HAS("\xad\x00\x08") ? A26_SB : HAS("\x85\x3e\xa9\x00") ? A26_3E : A26_3F;
    } else if (n > 0x1000 && n < 0x2000) {
        c->type = A26_4K;                                   // 4 KB and something after it
    } else {
        return "AN UNKNOWN KIND OF CART";
    }
    return NULL;
}

uint32_t a26_crc32(const uint8_t *p, uint32_t n) { return a26_crc32_more(0, p, n); }
uint32_t a26_crc32_more(uint32_t c, const uint8_t *p, uint32_t n) {
    c = ~c;
    static const uint32_t t[16] = {0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
                                   0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    while (n--) {
        c ^= *p++;
        c = c >> 4 ^ t[c & 15];
        c = c >> 4 ^ t[c & 15];
    }
    return ~c;
}

// ---- the pages --------------------------------------------------------------------------
static void show(int i, const uint8_t *p) {                 // 1 KB piece i
    seg[i] = p;
    for (int k = 0; k < 8; k++) a26_page[i * 8 + k] = p + k * 128;
}
static void hide(int first, int last) {
    for (int k = first; k <= last; k++) a26_page[k] = NULL;
}
static void show4k(const uint8_t *p) {
    for (int i = 0; i < 4; i++) show(i, p + i * 0x400);
}
// 4 KB bank b, for the kinds that switch it whole. Page 31 has the switches
// (and for F0 and FV too), pages 0 to 3 the RAM.
static HOT void bank4k(int b) {
    bank = b;
    show4k(rom + ((uint32_t)b * 0x1000) % rom_size);
    hide(31, 31);
    if (a26_cart.sc) hide(0, 1);
    if (a26_cart.type == A26_FA) hide(0, 3);
    if (a26_cart.type == A26_DPC) hide(0, 0);
}

// ---- the Supercharger -------------------------------------------------------------------
// 6 KB of RAM in three banks and a 2 KB ROM that reads tapes. A write goes
// by way of the address bus: a read of $F0xx says the byte, and the fifth
// access after it says where. The ROM is Starpath's, so a small one of our
// own takes its place: it asks for a load ($FFF9, answered at once from the
// file), clears the RAM as Starpath's does, sets the banks and starts it.
#define AR_ROM 0x1800                       // in ram[]: 6 KB, then the ROM
static struct { uint8_t count; bool pending, write_on, rom_shown; uint16_t last; } ar;

static const uint8_t ar_boot[] = {
    // $F800: power on: load 0
    0x78, 0xd8,                             // SEI, CLD
    0xa9, 0x00, 0xa2, 0xff, 0x9a,           // LDA #0, LDX #$FF, TXS
    0x95, 0x00, 0xca, 0xd0, 0xfb,           // STA 0,X  DEX  BNE: the TIA and the RAM cleared
    0x85, 0x80,                             // STA $80
    0x4c, 0x50, 0xf8,                       // JMP $F850
};
static const uint8_t ar_load[] = {
    // $F850: a game asks for its load number ($80)
    0xa9, 0x00, 0x85, 0x01, 0x85, 0x1b, 0x85, 0x1c,     // LDA #0, VBLANK, GRP0, GRP1 off
    0xa6, 0x80, 0x8e, 0xf9, 0xff,           // LDX $80, STX $FFF9: the load goes into RAM here
    0xa2, 0x02,                             // LDX #2
    0xbd, 0x90, 0xf8, 0x95, 0xfa, 0xca, 0x10, 0xf8,     // copy "CMP $FFF8" and "JMP" to $FA-$FF
    0xa2, 0x02,
    0xbd, 0x93, 0xf8, 0x95, 0xfd, 0xca, 0x10, 0xf8,
    0xad, 0x96, 0xf8, 0x85, 0x80,           // $80 = the control byte, as Starpath's leaves it
    0xaa,                                   // TAX
    0xa9, 0xff, 0xa0, 0x00,                 // LDA #$FF, LDY #0
    0xdd, 0x00, 0xf0,                       // CMP $F000,X: the control byte
    0xa2, 0xff, 0x9a, 0xa2, 0x00,           // TXS ($FF), LDX #0
    0x4c, 0xfa, 0x00,                       // JMP $00FA
};

// Only the reads that matter come here: $F000-$F0FF (a byte to write) and
// $FF80 on. After one of the first, with writing on, every access is
// watched until the write.
static void snoop_ar(uint16_t a, uint8_t v);
static void ar_pages(void) {
    // (with writing off a read of $F0xx is only remembered: a26cpu.c does that at once)
    a26_latch_page = a26_snoop || ar.write_on ? NULL : seg[0];
    // (watched, everything goes the slow way, the console's RAM too)
    a26_hooks = a26_snoop != NULL;
    a26_ram_mask = a26_snoop ? 0 : 0x1280;
    for (int k = 0; k < 32; k++) a26_map[k] = !a26_snoop && (k & 5) == 1 ? a26_ram : NULL;
    if (a26_snoop) {
        hide(0, 31);
    } else {
        for (int i = 0; i < 4; i++) show(i, seg[i]);
        hide(0, 1);
        hide(31, 31);
    }
}
static HOT void ar_watch(bool on) {
    a26_snoop = on ? snoop_ar : NULL;
    ar_pages();
    a26_until = 0;                          // (the 6507 goes on the other way from its next instruction)
}

static void ar_map(uint8_t control) {
    static const uint8_t lo[8] = {2, 0, 2, 0, 2, 1, 2, 1}, hi[8] = {3, 3, 0, 2, 3, 3, 1, 2};
    const int m = control >> 2 & 7;
    ar.write_on = control & 2;
    ar.rom_shown = hi[m] == 3;
    show(0, ram + lo[m] * 0x800);
    show(1, ram + lo[m] * 0x800 + 0x400);
    show(2, ram + hi[m] * 0x800);
    show(3, ram + hi[m] * 0x800 + 0x400);
    ar_pages();
}

COLD static void ar_fill(uint8_t id) {
    const uint32_t n = rom_size / 8448;
    const uint8_t *load = rom, *head = rom + 0x2000;
    if (rom_size == 6144) {                                 // three banks as they are, no header
        memcpy(ram, rom, 6144);
        ram[AR_ROM + 0x94] = rom[0x17fc];
        ram[AR_ROM + 0x95] = rom[0x17fd];
        ram[AR_ROM + 0x96] = 0x0d;
        return;
    }
    for (uint32_t k = 0; k < n; k++)
        if (rom[k * 8448 + 0x2005] == id) {
            load = rom + k * 8448;
            head = load + 0x2000;
            break;
        }
    for (int k = 0; k < head[3] && k < 48; k++) {
        const uint8_t at = head[16 + k];
        const int b = at & 3, page = at >> 2 & 7;
        if (b < 3) memcpy(ram + b * 0x800 + page * 256, load + k * 256, 256);
    }
    ram[AR_ROM + 0x94] = head[0];
    ram[AR_ROM + 0x95] = head[1];
    ram[AR_ROM + 0x96] = head[2];
}

COLD static void ar_reset(void) {
    memset(ram, 0, AR_ROM);
    uint8_t *const r = ram + AR_ROM;
    memset(r, 0, 0x800);
    memcpy(r, ar_boot, sizeof ar_boot);
    memcpy(r + 0x50, ar_load, sizeof ar_load);
    r[0x90] = 0xcd; r[0x91] = 0xf8; r[0x92] = 0xff;         // CMP $FFF8
    r[0x93] = 0x4c;                                         // JMP the start
    r[0x7fc] = 0x00; r[0x7fd] = 0xf8;
    r[0x7fe] = 0x00; r[0x7ff] = 0xf8;
    memset(&ar, 0, sizeof ar);
    ar_map(0);
}

static HOT uint8_t ar_access(uint16_t a, uint8_t bus) {
    uint8_t v = seg[a >> 10][a & 0x3ff];
    if (a < 0x100 && (!ar.pending || !ar.write_on)) {
        a26_latch = (uint8_t)a;
        ar.count = 0;
        ar.pending = true;
        if (ar.write_on && !a26_snoop) {
            ar.count = 1;
            ar.last = (uint16_t)(0x1000 | a);
            ar_watch(true);
        }
    } else if (a == 0xff8) {
        ar.pending = false;
        if (a26_snoop) ar_watch(false);
        ar_map(a26_latch);
    } else if (a == 0xff9 && ar.rom_shown) {
        ar_fill(bus);
    } else if (ar.pending && ar.write_on && ar.count == 5) {
        ar.pending = false;
        if (a < 0x800 || !ar.rom_shown) {
            ((uint8_t *)(uintptr_t)seg[a >> 10])[a & 0x3ff] = a26_latch;
            v = a26_latch;
        }
        ar_watch(false);
    }
    return v;
}
// ---- Pitfall II's DPC -------------------------------------------------------------------
static struct {
    uint8_t top[8], bottom[8], low[8], high[8], flag[8];
    bool music[3];
    uint8_t rnd;
    uint32_t clocked;           // the 6507's cycle the music has got to, in 20 kHz clocks
} dpc;

#define DPC_CYCLES 60u          // 1.19 MHz / 20 kHz

static void dpc_music(void) {
    const uint32_t n = a26_cyc / DPC_CYCLES - dpc.clocked;
    if (!n) return;
    dpc.clocked += n;
    for (int k = 0; k < 3; k++) {
        const int f = 5 + k;
        if (!dpc.music[k]) continue;
        const uint32_t span = dpc.top[f] + 1u;
        uint32_t low = dpc.low[f];
        const uint32_t m = n % span;
        low = low >= m ? low - m : low + span - m;
        dpc.low[f] = (uint8_t)low;
        dpc.flag[f] = low <= dpc.bottom[f] ? 0 : low <= dpc.top[f] ? 0xff : dpc.flag[f];
    }
}

static HOT uint8_t dpc_read(uint16_t a) {
    const int f = a & 7;
    if (a < 8) {
        if (a < 4) {
            const uint8_t s = dpc.rnd;
            dpc.rnd = (uint8_t)(s << 1 | (~(s >> 7 ^ s >> 5 ^ s >> 4 ^ s >> 3) & 1));
            return dpc.rnd;
        }
        static const uint8_t amp[8] = {0x00, 0x04, 0x05, 0x09, 0x06, 0x0a, 0x0b, 0x0f};
        dpc_music();
        return amp[(dpc.music[0] && dpc.flag[5] ? 1 : 0) | (dpc.music[1] && dpc.flag[6] ? 2 : 0) | (dpc.music[2] && dpc.flag[7] ? 4 : 0)];
    }
    if (f > 4 && dpc.music[f - 5]) dpc_music();
    // the flag: the low count between top and bottom
    if (dpc.low[f] == dpc.top[f]) dpc.flag[f] = 0xff;
    else if (dpc.low[f] == dpc.bottom[f]) dpc.flag[f] = 0;
    const uint8_t d = rom[0x2000 + (0x7ff - ((dpc.low[f] | dpc.high[f] << 8) & 0x7ff))], m = dpc.flag[f];
    uint8_t v = 0;
    switch (a >> 3 & 7) {
    case 1: v = d; break;
    case 2: v = d & m; break;
    case 3: v = (uint8_t)(d << 4 | d >> 4) & m; break;
    case 4: {
        uint8_t r = 0;
        for (int i = 0; i < 8; i++) r |= (uint8_t)((d >> i & 1) << (7 - i));
        v = r & m;
        break;
    }
    case 5: v = (d >> 1) & m; break;
    case 6: v = (uint8_t)(d << 1) & m; break;
    case 7: v = m; break;
    default: break;
    }
    if (f < 5 || !dpc.music[f - 5])
        if (dpc.low[f]-- == 0) dpc.high[f]--;
    return v;
}

static HOT void dpc_write(uint16_t a, uint8_t v) {          // $40-$7F
    const int f = a & 7;
    if (f > 4) dpc_music();
    switch (a >> 3 & 7) {
    case 0: dpc.top[f] = v; dpc.flag[f] = 0; break;
    case 1: dpc.bottom[f] = v; break;
    case 2: dpc.low[f] = f > 4 && dpc.music[f - 5] ? dpc.top[f] : v; break;
    case 3:
        dpc.high[f] = v & 7;
        if (f > 4) dpc.music[f - 5] = v & 0x10;
        break;
    case 6: dpc.rnd = 0; break;
    default: break;
    }
}

bool a26_dpc_voices(a26_dpc_voice_t out[3]) {
    if (a26_cart.type != A26_DPC) return false;
    for (int k = 0; k < 3; k++) {
        const uint8_t top = dpc.top[5 + k];
        out[k].on = dpc.music[k] && top > 0 && dpc.bottom[5 + k] < top;
        out[k].hz_x16 = 19912u * 16u / (top + 1u);
    }
    return true;
}

// ---- the reads and writes that aren't plain ROM -----------------------------------------
static int e7_ram;                          // the 256-byte piece of its RAM at $F800
static int three_ram;                       // 3E: the RAM bank shown, -1 the ROM
static int next_game;                       // 32 in 1: which game
static bool fe_armed, fv_used;

static void e0_show(int i, int b) {
    show(i, rom + b * 0x400);
    show(3, rom + 0x1c00);
    hide(31, 31);
}
static void e7_show(int b) {
    bank = b;
    if (b == 7) {
        show(0, ram);
        show(1, ram);
        hide(0, 7);
    } else {
        show(0, rom + b * 0x800);
        show(1, rom + b * 0x800 + 0x400);
    }
    show(2, rom + 0x3800);
    show(3, rom + 0x3c00);
    hide(16, 17);                                           // $F800-$F8FF its RAM's writes
    a26_page[18] = ram + 0x400 + e7_ram * 256;              // $F900-$F9FF its reads
    a26_page[19] = a26_page[18] + 128;
    hide(31, 31);
}
static void three_show(uint8_t b) {                         // 3F: 2 KB bank b, then the last
    const uint32_t n = rom_size / 0x800;
    bank = (int)(b % n);
    show(0, rom + (uint32_t)bank * 0x800);
    show(1, rom + (uint32_t)bank * 0x800 + 0x400);
    show(2, rom + rom_size - 0x800);
    show(3, rom + rom_size - 0x400);
    three_ram = -1;
}

// the switches at the cart's end, whether read or written
static HOT void hotspot(uint16_t a) {
    switch (a26_cart.type) {
    case A26_F8: if (a == 0xff8 || a == 0xff9) bank4k(a - 0xff8); break;
    case A26_F6: if (a >= 0xff6 && a <= 0xff9) bank4k(a - 0xff6); break;
    case A26_F4: if (a >= 0xff4 && a <= 0xffb) bank4k(a - 0xff4); break;
    case A26_FA: if (a >= 0xff8 && a <= 0xffa) bank4k(a - 0xff8); break;
    case A26_EF: if (a >= 0xfe0 && a <= 0xfef) bank4k(a - 0xfe0); break;
    case A26_DPC: if (a == 0xff8 || a == 0xff9) bank4k(a - 0xff8); break;
    case A26_F0: if (a == 0xff0) bank4k((bank + 1) & 15); break;
    case A26_FV:
        if (a == 0xfd0 && !fv_used && (a26_pc() & 0x1f00) == 0x1f00) {
            fv_used = true;
            bank4k(bank ^ 1);
        }
        break;
    case A26_E0: if (a >= 0xfe0 && a <= 0xff7) e0_show(a >> 3 & 3, a & 7); break;
    case A26_E7:
        if (a >= 0xfe0 && a <= 0xfe7) e7_show(a & 7);
        else if (a >= 0xfe8 && a <= 0xfeb) { e7_ram = a & 3; e7_show(bank); }
        break;
    default: break;
    }
}

static void stack_fe(uint16_t a, uint8_t v);
HOT uint8_t a26_cart_read(uint16_t a) {
    if (a26_cart.type == A26_AR) return ar_access(a, a26_bus);
    if (a26_cart.type == A26_FE) {
        const uint8_t v = seg[a >> 10][a & 0x3ff];
        stack_fe((uint16_t)(0x1000 | a), v);
        return v;
    }
    if (a >= 0xf80) {
        hotspot(a);
        if (a == 0xfec && a26_cart.type == A26_F0) return (uint8_t)bank;
        return seg[3][a & 0x3ff];
    }
    switch (a26_cart.type) {
    case A26_F8: case A26_F6: case A26_F4: case A26_EF:     // the Superchip: written at 0, read at $80
        if (a >= 0x80) return ram[a & 0x7f];
        return ram[a] = a26_bus;                            // a read there writes what's on the bus
    case A26_FA: return a >= 0x100 ? ram[a & 0xff] : (ram[a] = a26_bus);
    case A26_DPC: return a < 0x40 ? dpc_read(a) : seg[0][a];
    case A26_CV: return a < 0x400 ? ram[a] : (ram[a & 0x3ff] = a26_bus);
    case A26_E7: return a < 0x400 ? (ram[a] = a26_bus) : a < 0x800 ? ram[a & 0x3ff] : (ram[0x400 + e7_ram * 256 + (a & 0xff)] = a26_bus);
    case A26_3E: return a < 0x400 ? ram[a] : (ram[a & 0x3ff] = a26_bus);
    default: return seg[a >> 10][a & 0x3ff];
    }
}

HOT void a26_cart_write(uint16_t a, uint8_t v) {
    if (a26_cart.type == A26_AR) {
        ar_access(a, v);
        return;
    }
    if (a >= 0xf80) {
        hotspot(a);
        return;
    }
    switch (a26_cart.type) {
    case A26_F8: case A26_F6: case A26_F4: case A26_EF: if (a26_cart.sc && a < 0x80) ram[a] = v; break;
    case A26_FA: if (a < 0x100) ram[a] = v; break;
    case A26_DPC: if (a >= 0x40 && a < 0x80) dpc_write(a, v); break;
    case A26_CV: if (a >= 0x400 && a < 0x800) ram[a & 0x3ff] = v; break;
    case A26_E7:
        if (bank == 7 && a < 0x400) ram[a] = v;
        else if (a >= 0x800 && a < 0x900) ram[0x400 + e7_ram * 256 + (a & 0xff)] = v;
        break;
    case A26_3E: if (three_ram >= 0 && a >= 0x400 && a < 0x800) ram[three_ram * 0x400 + (a & 0x3ff)] = v; break;
    default: break;
    }
}

// ---- the carts that watch the console's own addresses -----------------------------------
static HOT void low_3f(unsigned r, uint8_t v) {             // $3F and $3E are TIA addresses that do nothing there
    if (r == 0x3f) {
        three_show(v);
    } else if (r == 0x3e && a26_cart.type == A26_3E) {
        three_ram = v & 7;                                  // (32 KB on the biggest carts: 8 here)
        show(0, ram + three_ram * 0x400);
        hide(8, 15);
    }
}
// Decathlon and Robot Tank: the byte on the bus after $01FE says which bank.
// That's a JSR's or an RTS's high byte, so it comes from the stack or from
// the cart, whose pages are hidden until it has come.
static HOT void stack_fe(uint16_t a, uint8_t v) {
    if (fe_armed) {
        fe_armed = false;
        show4k(rom + (v & 0x20 ? 0 : 0x1000));
    }
    if ((a & 0x1fff) == 0x1fe) {
        fe_armed = true;
        hide(0, 31);
    }
}
static HOT void snoop_ua(uint16_t a, uint8_t v) {
    (void)v;
    if ((a & 0x1260) == 0x220) show4k(rom);
    else if ((a & 0x1260) == 0x240) show4k(rom + 0x1000);
}
static HOT void snoop_0840(uint16_t a, uint8_t v) {
    (void)v;
    if ((a & 0x1840) == 0x800) show4k(rom);
    else if ((a & 0x1840) == 0x840) show4k(rom + 0x1000);
}
static HOT void snoop_sb(uint16_t a, uint8_t v) {
    (void)v;
    if ((a & 0x1800) == 0x800) show4k(rom + ((uint32_t)(a & 0x3f) * 0x1000) % rom_size);
}
static HOT void snoop_ar(uint16_t a, uint8_t v) {
    (void)v;
    if (a != ar.last && ar.count < 6) ar.count++;
    ar.last = a;
}

// ---- the start --------------------------------------------------------------------------
void a26_cpu_reset(void);
void a26_known_ctl(uint32_t crc);

COLD void a26_power(void) {
    a26_snoop = NULL;
    a26_low_write = NULL;
    a26_stack = NULL;
    a26_latch_page = NULL;
    a26_latch = 0;
    memset(ram, 0, A26_WORK);
    // the console's RAM is anything at power on. Always the same here.
    for (int i = 0; i < 128; i++) a26_ram[i] = 0;
    fe_armed = fv_used = false;
    e7_ram = 0;
    memset(&dpc, 0, sizeof dpc);
    switch (a26_cart.type) {
    case A26_2K: {                                          // smaller ones repeat too
        const uint32_t n = rom_size < 0x400 ? rom_size : 0x400;
        for (int i = 0; i < 4; i++) show(i, rom + (rom_size > 0x400 ? (uint32_t)(i & 1) * 0x400 : 0));
        if (n < 0x400)
            for (int k = 0; k < 32; k++) a26_page[k] = rom + ((uint32_t)k * 128) % (rom_size & ~127u ? rom_size & ~127u : 128);
        break;
    }
    case A26_4K: show4k(rom); break;
    case A26_F8: {
        // a real one starts with either. The second, unless its reset vector
        // is no address (MAME: always the first)
        const unsigned v = rom[0x1ffc] | rom[0x1ffd] << 8;
#ifdef A26_LIKE_MAME
        bank4k(0 * v);
#else
        bank4k(!(v & 0x1000) || v == 0xffff ? 0 : 1);
#endif
        break;
    }
    case A26_F6: bank4k(0); break;
    case A26_F4: bank4k(7); break;
    case A26_FA: bank4k(2); break;
    case A26_F0: bank4k(15); break;
    case A26_EF: bank4k(15); break;
    case A26_DPC: bank4k(1); dpc.rnd = 1; break;
    case A26_FV: bank4k(0); break;
    case A26_32IN1:
        for (int i = 0; i < 4; i++) show(i, rom + (uint32_t)next_game * 0x800 + (uint32_t)(i & 1) * 0x400);
        next_game = (next_game + 1) & 31;
        break;
    case A26_E0:
        show(0, rom + 0x1000);
        show(1, rom + 0x1400);
        e0_show(2, 6);
        break;
    case A26_E7: e7_show(0); break;
    case A26_3F: case A26_3E: three_show(0); a26_low_write = low_3f; break;
    case A26_FE: show4k(rom); a26_stack = stack_fe; break;
    case A26_UA: show4k(rom); a26_snoop = snoop_ua; break;
    case A26_0840: show4k(rom); a26_snoop = snoop_0840; break;
    case A26_SB: show4k(rom + rom_size - 0x1000); a26_snoop = snoop_sb; break;
    case A26_CV:
        for (int i = 0; i < 4; i++) show(i, rom + (uint32_t)(i & 1) * 0x400 + (rom_size > 0x800 ? 0x800 : 0));
        if (rom_size > 0x800) memcpy(ram, rom, 0x400);
        hide(0, 15);
        break;
    case A26_AR: ar_reset(); break;
    default: break;
    }
    const bool one = a26_cart.type == A26_32IN1;           // (the game on now)
    a26_known_ctl(one ? a26_crc32(rom + (uint32_t)((next_game + 31) & 31) * 0x800, 0x800) : rom_size <= 0x1000 ? a26_crc32(rom, rom_size) : 0);
    a26_tia_reset();
    a26_cpu_reset();
    a26_hooks = a26_stack || a26_snoop || a26_low_write;
    a26_ram_mask = a26_stack ? 0x1380 : a26_snoop ? 0x1a80 : 0x1280;
    if (a26_stack)
        for (int k = 3; k < 32; k += 8) a26_map[k] = NULL;
    if (a26_snoop)                                          // (UA, 0840, SB: $0800 on is the cart's to see)
        for (int k = 16; k < 32; k++) a26_map[k] = NULL;
}

const char *a26_load(const uint8_t *data, uint32_t size, uint8_t *work) {
    const char *const err = a26_identify(data, size, &a26_cart);
    if (err) return err;
    rom = data;
    rom_size = size;
    ram = work;
    next_game = 0;
    a26_power();
    return NULL;
}

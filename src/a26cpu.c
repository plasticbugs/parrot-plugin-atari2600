// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26cpu.c -- the 2600's 6507 and its bus, and the RIOT (6532): 128 bytes
// of RAM, the two ports and the timer. Every cycle of a 6502 is one read or
// write, so a26_cyc counts accesses, the dummy ones too, and the TIA sees
// each write at its true cycle.
#include "a26.h"

#include <string.h>

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define HOT __attribute__((section(".time_critical.a26cpu")))
#else
#define HOT
#endif
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)

uint8_t a26_ram[128];
uint32_t a26_cyc;
uint8_t a26_bus;
bool a26_jammed;
bool a26_hooks;                                 // one of a26_snoop, a26_stack, a26_low_write is set
uint32_t a26_ram_mask;                          // which writes are the RAM and nothing else: (address & this) == $80
uint32_t a26_until;                             // the instructions stop at this cycle
a26_in_t a26_in;

// ---- the RIOT ---------------------------------------------------------------------------
static struct {
    uint8_t swcha, swacnt, swchb, swbcnt;
    uint32_t t0;                // the cycle the timer was written
    uint16_t value;             // what was written (or, after a read past 0, where it goes on from)
    uint8_t shift;              // its divider's log2
    bool irq_clear;             // the interrupt flag was cleared since it ran out
} riot;
static struct { uint32_t pot, timed, by[4], swa_out, frames; } reads;    // how the game reads its ports
static bool swapped;                    // player 1 has the second paddle
static int8_t known = -1;               // what a game that's hard to tell uses, an a26_ctl_t

static uint8_t port_a(void) {
    uint8_t v = 0xff;
    for (int p = 0; p < 2; p++) {
        uint8_t n = 0x0f;
        const uint8_t j = a26_in.joy[p];
        switch (a26_in.ctl[p]) {
        case A26_STICK: n = (uint8_t)(~j & 0x0f); break;
        case A26_PADDLES:
            if (a26_in.paddle_fire[2 * p]) n &= (uint8_t)~8;
            if (a26_in.paddle_fire[2 * p + 1]) n &= (uint8_t)~4;
            break;
        case A26_DRIVING: {
            static const uint8_t grey[4] = {3, 1, 0, 2};
            n = (uint8_t)(0x0c | grey[a26_in.wheel[p] & 3]);
            break;
        }
        case A26_KEYPAD: break;
        }
        v = p ? (uint8_t)((v & 0xf0) | n) : (uint8_t)((v & 0x0f) | n << 4);
    }
    return v;
}

static uint8_t port_b(void) {
    const uint8_t c = a26_in.console;
    return (uint8_t)((c & A26_RESET ? 0 : 1) | (c & A26_SELECT ? 0 : 2) | 0x34 | (c & A26_COLOUR ? 8 : 0) | (c & 0xc0));
}

// cycles since the timer was written
static inline uint32_t timer_age(void) { return a26_cyc - 1 - riot.t0; }
#ifdef A26_LIKE_MAME
// MAME 0.288 keeps the timer as a time, and its rounding makes it go down a
// cycle or two sooner. The tests that compare with MAME do the same here.
// A real one is as below.
#define MAME_HZ 1193191ull
#define MAME_AS (1000000000000000000ull / MAME_HZ)
#ifndef MAME_OFF
#define MAME_OFF 1
#endif
static unsigned __int128 mame_time(uint32_t cyc) { return (unsigned __int128)(cyc - MAME_OFF) * MAME_AS; }
static uint64_t mame_ticks(unsigned __int128 t) {
    const uint64_t one = 1000000000000000000ull, secs = (uint64_t)(t / one);
    return secs * MAME_HZ + (uint64_t)((unsigned __int128)(uint64_t)(t % one) * MAME_HZ / one);
}
static uint32_t timer_e(void) {
    const uint64_t target = mame_ticks(mame_time(riot.t0)) + 1 + ((uint64_t)riot.value << riot.shift);
    const unsigned __int128 end = (unsigned __int128)(target / MAME_HZ) * 1000000000000000000ull + (unsigned __int128)(target % MAME_HZ) * MAME_AS;
    const unsigned __int128 now = mame_time(a26_cyc - 1);
    if (riot.t0 > a26_cyc || end <= now) return timer_age() + 1;
    return (uint32_t)(1 + ((uint32_t)riot.value << riot.shift) - mame_ticks(end - now));
}
#else
static inline uint32_t timer_e(void) { return timer_age(); }
#endif

static uint8_t timer_read(void) {
    const uint32_t e = timer_e();
    const uint32_t ticks = e ? ((e - 1) >> riot.shift) + 1 : 0;
    if (ticks <= riot.value) return (uint8_t)(riot.value - ticks);
    const uint32_t over = ((uint32_t)riot.value << riot.shift) + 1;     // the cycle it passed 0
    return (uint8_t)(0xff - (e - over));                    // then one a cycle
}

static uint8_t riot_read(uint16_t a) {
    if (a & 4) {
        if (a & 1) {                                        // TIMINT
            const uint32_t e = timer_e();
            const uint32_t over = ((uint32_t)riot.value << riot.shift) + 1;
            return e >= over && !riot.irq_clear ? 0xc0 : 0;
        }
        const uint8_t v = timer_read();
        const uint32_t e = timer_e(), over = ((uint32_t)riot.value << riot.shift) + 1;
        if (e >= over) {                                    // a read past 0 clears the flag, and the
            if (e > over) riot.irq_clear = true;            // timer goes on at its own rate from there
            riot.t0 += (e - 1) >> riot.shift << riot.shift;
            riot.value = (uint16_t)(v + 1);
        }
        return v;
    }
    switch (a & 3) {
    case 0: return (uint8_t)((riot.swcha | ~riot.swacnt) & port_a());
    case 1: return riot.swacnt;
    case 2: return (uint8_t)((riot.swchb & riot.swbcnt) | (port_b() & ~riot.swbcnt));
    default: return riot.swbcnt;
    }
}

static void riot_write(uint16_t a, uint8_t v) {
    if ((a & 0x14) == 0x14) {
        static const uint8_t shift[4] = {0, 3, 6, 10};
        riot.shift = shift[a & 3];
        riot.value = v;
        riot.t0 = a26_cyc - 1;
        riot.irq_clear = false;
        return;
    }
    if (a & 4) return;                                      // the edge detector's: not wired
    switch (a & 3) {
    case 0: riot.swcha = v; reads.swa_out++; break;
    case 1: riot.swacnt = v; break;
    case 2: riot.swchb = v; break;
    default: riot.swbcnt = v; break;
    }
}

// the keypad controllers: the rows are the port's outputs, the columns INPT0, 1 and 4
bool a26_keypad_down(int port, int col) {
    const uint8_t out = (uint8_t)(riot.swcha | ~riot.swacnt);
    const uint8_t rows = port ? out & 0x0f : out >> 4;
    for (int r = 0; r < 4; r++)
        if (!(rows >> r & 1) && (a26_in.keypad[port] >> (3 * r + col) & 1)) return true;
    return false;
}

void a26_count_pot(int n, bool charging) {
    reads.pot++;
    reads.by[n] += charging;
    reads.timed += charging;
}

// Games whose reads say something else than what they are played with: some
// ask for the paddle only a few times a frame, some read the paddles' ports
// for no reason. (The CRC-32 of the game's 2 or 4 KB.
// Found by running each with the paddle, and the stick, held both ways.)
void a26_known_ctl(uint32_t crc) {
    static const struct { uint32_t crc; uint8_t ctl; } games[] = {
        {0x420b8248, A26_PADDLES},                          // Casino
        {0x8c4d1587, A26_PADDLES},                          // Canyon Bomber
        {0x5f6c32c3, A26_PADDLES}, {0x775463a9, A26_PADDLES},   // Steeplechase
        {0xa2a42bec, A26_PADDLES},                          // Tac-Scan
        {0x35f80a22, A26_STICK}, {0x5cc5c3d1, A26_STICK}, {0x01fae566, A26_STICK},  // Skiing
        {0x9e38a7b9, A26_STICK}, {0x1ca034ca, A26_STICK},   // Dolphin, Tuby Bird
        {0xce7268b3, A26_STICK}, {0x3b0ffd89, A26_STICK},   // Space Canyon, Space Cavern
        {0x360cd741, A26_DRIVING},                          // Indy 500
    };
    static const uint32_t second[] = {0xe4bc89c4, 0xb37eec6c, 0x9e36d347, 0x3f666a73, 0x9b97c3da};    // Video Olympics, Jedi Arena, Street Racer, Demons to Diamonds
    swapped = false;
    for (unsigned i = 0; i < sizeof second / sizeof second[0]; i++) swapped |= second[i] == crc;
    known = -1;
    for (unsigned i = 0; i < sizeof games / sizeof games[0]; i++)
        if (games[i].crc == crc) known = (int8_t)games[i].ctl;
}

int a26_paddle_of(int player) {
    int one = 0;
    for (int n = 1; n < 4; n++)
        if (reads.by[n] > reads.by[one]) one = n;
    if (swapped) one = 1;
    else if (reads.by[one] < 8 * reads.by[0] + 64) one = 0;
    return player ? one == 1 ? 0 : 1 : one;
}

a26_ctl_t a26_guess_ctl(void) {
    if (known >= 0) return (a26_ctl_t)known;
    if (reads.frames < 8) return A26_STICK;
    if (riot.swacnt & 0xf0 && reads.swa_out && reads.pot) return A26_KEYPAD;
    // paddles are timed: the game empties the capacitors, lets go, and asks
    // again and again how far the pot has filled them
    if (reads.timed > 24 * reads.frames) return A26_PADDLES;
    return A26_STICK;
}

// ---- the bus ----------------------------------------------------------------------------
static HOT __attribute__((noinline)) uint8_t rd_other(uint16_t a) {
    if (a & 0x1000) return a26_cart_read(a & 0xfff);
    if (!(a & 0x80)) return a26_tia_read(a & 15);
    if (a & 0x200) return riot_read(a);
    return a26_ram[a & 127];
}
static HOT __attribute__((noinline)) void wr_other(uint16_t a, uint8_t v) {
    if (a & 0x1000) a26_cart_write(a & 0xfff, v);
    else if (!(a & 0x80)) a26_tia_write(a & 0x3f, v);
    else if (a & 0x200) riot_write(a, v);
    else a26_ram[a & 127] = v;
}
// the same with a cart that watches the bus (a26_hooks): each has one of these
static HOT __attribute__((noinline)) uint8_t rd_hooked(uint16_t a) {
    const uint8_t v = rd_other(a);
    if (a26_stack && (a & 0x1280) == 0x80) a26_stack(a, v);
    if (a26_snoop) a26_snoop(a & 0x1fff, v);
    return v;
}
static HOT __attribute__((noinline)) void wr_hooked(uint16_t a, uint8_t v) {
    wr_other(a, v);
    if (a26_low_write && !(a & 0x1fc0)) a26_low_write(a & 0x3f, v);         // (not the TIA's mirrors)
    if (a26_stack && (a & 0x1280) == 0x80) a26_stack(a, v);
    if (a26_snoop) a26_snoop(a & 0x1fff, v);
}

// ---- the 6507 ---------------------------------------------------------------------------
static struct { uint16_t pc; uint8_t a, x, y, s, p; } cpu;
uint16_t a26_pc(void) { return cpu.pc; }
enum { FC = 1, FZ = 2, FI = 4, FD = 8, FB = 16, FU = 32, FV = 64, FN = 128 };

void a26_cpu_reset(void) {
    memset(&riot, 0, sizeof riot);
    for (int k = 0; k < 32; k++) a26_map[k] = (k & 5) == 1 ? a26_ram : NULL;    // (its mirrors too)
    memset(&reads, 0, sizeof reads);
    riot.shift = 10;
    riot.value = 0x100;                                     // (a real one starts anywhere)
    memset(&cpu, 0, sizeof cpu);
    cpu.s = 0xfd;
    cpu.p = FU | FI;
    a26_jammed = false;
    a26_cyc = 4;
    a26_cyc++;
    const uint8_t lo = rd_other(0x1ffc);
    a26_cyc++;
    cpu.pc = (uint16_t)(lo | rd_other(0x1ffd) << 8);
}

#define NZ(v) (nz = (v))                    // N and Z kept as the value they came from
#define PACK() ((uint8_t)((p & ~(FN | FZ)) | FU | ((nz | nz >> 8) & 0x80) | ((nz & 0xff) ? 0 : FZ)))
#define UNPACK(b) do { p = (uint8_t)((b) & ~(FN | FZ)); nz = ((b) & FZ ? 0 : 1) | ((b) & FN) << 8; } while (0)
#define IMM() RD(pc++)
#define PUSH(v) WR(0x100 | s--, (v))
#define PULL() RD(0x100 | ++s)

// addresses; the X and Y ones that may cross a page read the wrong place first
#define ZP() ea = IMM()
#define ZPI(i) do { ea = IMM(); DUMMY(ea); ea = (uint8_t)(ea + (i)); } while (0)
#define ABS() do { ea = IMM(); ea |= (uint16_t)(IMM() << 8); } while (0)
#define ABSI(i, always) do { t = IMM(); t2 = IMM(); ea = (uint16_t)((t | t2 << 8) + (i)); \
        if (always) DUMMY(t2 << 8 | (ea & 255)); \
        else if (t + (i) > 255) (void)RD(t2 << 8 | (ea & 255)); } while (0)       // (its byte stays on the bus, for a TIA read)
#define INDX() do { t = IMM(); DUMMY(t); t = (uint8_t)(t + x); ea = RDZ(t); ea |= (uint16_t)(RDZ(t + 1) << 8); } while (0)
#define INDY(always) do { t = IMM(); t2 = RDZ(t); t = RDZ(t + 1); ea = (uint16_t)((t2 | t << 8) + y); \
        if (always) DUMMY(t << 8 | (ea & 255)); \
        else if (t2 + y > 255) (void)RD(t << 8 | (ea & 255)); \
        t2 = t; } while (0)

static HOT void adc_dec(uint8_t *a, uint8_t *pp, uint32_t *pnz, uint8_t v) {
    uint8_t p = *pp;
    const unsigned c = p & FC;
    unsigned lo = (*a & 15u) + (v & 15u) + c, hi = (*a & 0xf0u) + (v & 0xf0u);
    const uint8_t z = (uint8_t)(*a + v + c);
    p &= (uint8_t)~(FC | FV);
    if (lo > 9) { lo += 6; hi += 0x10; }
    if (~(*a ^ v) & (*a ^ hi) & 0x80) p |= FV;
    *pnz = (z ? 1 : 0) | (hi & 0x80) << 8;
    if (hi > 0x90) hi += 0x60;
    if (hi & 0xff00) p |= FC;
    *a = (uint8_t)((lo & 15) | (hi & 0xf0));
    *pp = p;
}
static HOT void sbc_dec(uint8_t *a, uint8_t *pp, uint32_t *pnz, uint8_t v) {
    uint8_t p = *pp;
    const unsigned b = p & FC ? 0 : 1, sum = *a - v - b;
    unsigned lo = (*a & 15u) - (v & 15u) - b, hi = (*a & 0xf0u) - (v & 0xf0u);
    if (lo & 0x10) { lo -= 6; hi -= 0x10; }
    p &= (uint8_t)~(FC | FV);
    if ((*a ^ v) & (*a ^ sum) & 0x80) p |= FV;
    if (hi & 0x100) hi -= 0x60;
    if (!(sum & 0xff00)) p |= FC;
    *pnz = sum & 0xff;
    *a = (uint8_t)((lo & 15) | (hi & 0xf0));
    *pp = p;
}

#define ADC(v) do { const uint8_t v_ = (v); if (UNLIKELY(p & FD)) adc_dec(&a, &p, &nz, v_); else { \
        const unsigned r_ = a + v_ + (p & FC); p = (uint8_t)((p & ~(FC | FV)) | (r_ >> 8) | ((~(a ^ v_) & (a ^ r_) & 0x80) >> 1)); \
        NZ(a = (uint8_t)r_); } } while (0)
#define SBC(v) do { const uint8_t w_ = (v); if (UNLIKELY(p & FD)) sbc_dec(&a, &p, &nz, w_); else { \
        const uint8_t v_ = (uint8_t)~w_; const unsigned r_ = a + v_ + (p & FC); \
        p = (uint8_t)((p & ~(FC | FV)) | (r_ >> 8) | ((~(a ^ v_) & (a ^ r_) & 0x80) >> 1)); NZ(a = (uint8_t)r_); } } while (0)
#define CMP(r, v) do { const unsigned d_ = (r) - (unsigned)(v); p = (uint8_t)((p & ~FC) | (d_ < 256)); NZ((uint8_t)d_); } while (0)
#define ORA(v) NZ(a |= (v))
#define AND(v) NZ(a &= (v))
#define EOR(v) NZ(a ^= (v))
#define ASL(v) do { p = (uint8_t)((p & ~FC) | (v) >> 7); NZ((v) = (uint8_t)((v) << 1)); } while (0)
#define LSR(v) do { p = (uint8_t)((p & ~FC) | ((v) & 1)); NZ((v) = (v) >> 1); } while (0)
#define ROL(v) do { const uint8_t c_ = p & FC; p = (uint8_t)((p & ~FC) | (v) >> 7); NZ((v) = (uint8_t)((v) << 1 | c_)); } while (0)
#define ROR(v) do { const uint8_t c_ = p & FC; p = (uint8_t)((p & ~FC) | ((v) & 1)); NZ((v) = (uint8_t)((v) >> 1 | c_ << 7)); } while (0)
#define INC(v) NZ((v) = (uint8_t)((v) + 1))
#define DEC(v) NZ((v) = (uint8_t)((v) - 1))
#define SLO(v) do { ASL(v); ORA(v); } while (0)
#define RLA(v) do { ROL(v); AND(v); } while (0)
#define SRE(v) do { LSR(v); EOR(v); } while (0)
#define RRA(v) do { ROR(v); ADC(v); } while (0)
#define DCP(v) do { DEC(v); CMP(a, v); } while (0)
#define ISB(v) do { INC(v); SBC(v); } while (0)
#define RMW(op) do { m = RD(ea); WR(ea, m); op(m); WR(ea, m); } while (0)
#define BRANCH(c) do { const int8_t d_ = (int8_t)IMM(); if (c) { DUMMY(pc); const uint16_t n_ = (uint16_t)(pc + d_); \
        if ((n_ ^ pc) & 0xff00) DUMMY((pc & 0xff00) | (n_ & 0xff)); \
        pc = n_; } } while (0)

// the eight addressing modes of the "01" and "11" groups
#define GROUP(base, OP) \
    case base + 0x01: INDX(); OP(RD(ea)); break; \
    case base + 0x05: ZP(); OP(RDZ(ea)); break; \
    case base + 0x09: OP(IMM()); break; \
    case base + 0x0d: ABS(); OP(RD(ea)); break; \
    case base + 0x11: INDY(0); OP(RD(ea)); break; \
    case base + 0x15: ZPI(x); OP(RDZ(ea)); break; \
    case base + 0x19: ABSI(y, 0); OP(RD(ea)); break; \
    case base + 0x1d: ABSI(x, 0); OP(RD(ea)); break;
#define SHIFTS(base, OP) \
    case base + 0x06: ZP(); RMW(OP); break; \
    case base + 0x0e: ABS(); RMW(OP); break; \
    case base + 0x16: ZPI(x); RMW(OP); break; \
    case base + 0x1e: ABSI(x, 1); RMW(OP); break;
// (games hardly use these: the seven of a group share one body, which saves 5 KB)
#define ILLEGAL(base, OP) \
    case base + 0x03: INDX(); goto OP##_; \
    case base + 0x07: ZP(); goto OP##_; \
    case base + 0x0f: ABS(); goto OP##_; \
    case base + 0x13: INDY(1); goto OP##_; \
    case base + 0x17: ZPI(x); goto OP##_; \
    case base + 0x1b: ABSI(y, 1); goto OP##_; \
    case base + 0x1f: ABSI(x, 1); \
    OP##_: RMW(OP); break;
// the stores whose value is ANDed with the address's high byte + 1
#define SH(v) do { const uint8_t h_ = (uint8_t)((v) & (t2 + 1)); if ((ea >> 8) != t2) ea = (uint16_t)(h_ << 8 | (ea & 255)); WR(ea, h_); } while (0)

// The 6507. Its registers, the cycle count and the last byte on the bus are the
// function's own variables. The TIA, the RIOT and the carts' switches find
// the last two in a26_cyc and a26_bus.
#define OUT() (a26_cyc = cyc, a26_bus = bus)
#define BACK() (cyc = a26_cyc)

// ROM and RAM by the map, the rest elsewhere: the cycle and the byte go in
// and come back in registers, which keeps each of the many places small
static HOT __attribute__((noinline)) uint64_t rd_slow(uint32_t ad, uint32_t cyc, uint32_t bus) {
    if (UNLIKELY(a26_latch_page != NULL) && (ad & 0x1f00) == 0x1000) {
        a26_latch = (uint8_t)ad;
        return (uint64_t)cyc << 32 | a26_latch_page[ad & 255];
    }
    a26_cyc = cyc;
    a26_bus = (uint8_t)bus;
    const uint32_t v = UNLIKELY(a26_hooks) ? rd_hooked((uint16_t)ad) : rd_other((uint16_t)ad);
    return (uint64_t)a26_cyc << 32 | v;
}
static HOT __attribute__((noinline)) uint32_t wr_slow(uint32_t ad, uint32_t v, uint32_t cyc) {
    a26_cyc = cyc;
    a26_bus = (uint8_t)v;
    if (UNLIKELY(a26_hooks)) wr_hooked((uint16_t)ad, (uint8_t)v);
    else if (LIKELY(!(ad & 0x1080))) a26_tia_write(ad & 0x3f, (uint8_t)v);
    else wr_other((uint16_t)ad, (uint8_t)v);
    return a26_cyc;
}
#define SLOW(ad) do { const uint64_t sl_ = rd_slow(ad, cyc, bus); bus = (uint8_t)sl_; cyc = (uint32_t)(sl_ >> 32); } while (0)
// a read whose value nobody uses: nothing, unless the address does something
#define DUMMY(ad) do { \
    const uint16_t ad_ = (uint16_t)(ad); \
    cyc++; \
    if (UNLIKELY(a26_map[(ad_ >> 7) & 63] == NULL)) SLOW(ad_); \
} while (0)
#ifdef _MSC_VER                                  // (the simulator on Windows: Visual C++ has no ({ }))
static uint8_t rd_vc(uint16_t ad, uint32_t *cycles, uint8_t *b) {
    const uint8_t *const pg = a26_map[(ad >> 7) & 63];
    uint32_t cyc = *cycles + 1;
    uint8_t bus = *b;
    if (pg != NULL) bus = pg[ad & 127];
    else SLOW(ad);
    *cycles = cyc;
    return *b = bus;
}
static uint8_t rdz_vc(uint8_t ad, uint32_t ram_mask, uint32_t *cycles, uint8_t *b) {
    uint32_t cyc = *cycles + 1;
    uint8_t bus = *b;
    if (ad & ram_mask) bus = a26_ram[ad & 127];
    else SLOW(ad);
    *cycles = cyc;
    return *b = bus;
}
#define RD(ad) rd_vc((uint16_t)(ad), &cyc, &bus)
#define RDZ(ad) rdz_vc((uint8_t)(ad), ram_mask, &cyc, &bus)
#else
#define RD(ad) ({ \
    const uint16_t ad_ = (uint16_t)(ad); \
    const uint8_t *const pg_ = a26_map[(ad_ >> 7) & 63]; \
    cyc++; \
    if (LIKELY(pg_ != NULL)) bus = pg_[ad_ & 127]; \
    else SLOW(ad_); \
    bus; })
// zero page
#define RDZ(ad) ({ \
    const uint8_t zd_ = (uint8_t)(ad); \
    cyc++; \
    if (LIKELY(zd_ & ram_mask)) bus = a26_ram[zd_ & 127]; \
    else SLOW(zd_); \
    bus; })
#endif
#define WR(ad, va) do { \
    const uint16_t wd_ = (uint16_t)(ad); \
    bus = (uint8_t)(va); \
    cyc++; \
    if ((wd_ & ram_mask) == 0x80) a26_ram[wd_ & 127] = bus; \
    else cyc = wr_slow(wd_, bus, cyc); \
} while (0)
#include "a26core.inc"
void a26_cpu_run(void) {
    reads.frames++;
    while (!a26_frame_done) {
        a26_until = a26_cyc + 76 * 64;                      // (a loop that never touches the TIA: its lines go by all the same)
        cpu_run();
        if (!a26_frame_done) a26_tia_line();
    }
}

void a26_cpu_rebase(uint32_t k) { riot.t0 -= k; }

void a26_cpu_state(uint8_t out[7]) {
    out[0] = (uint8_t)cpu.pc; out[1] = (uint8_t)(cpu.pc >> 8);
    out[2] = cpu.a; out[3] = cpu.x; out[4] = cpu.y; out[5] = cpu.s; out[6] = cpu.p;
}

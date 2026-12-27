// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// a26core.inc -- the 6507's instructions, until the frame is over. a26cpu.c
// includes it twice.

static CPU_OPT void CPU_RUN(void) {
    uint16_t pc = cpu.pc, ea;
    uint8_t a = cpu.a, x = cpu.x, y = cpu.y, s = cpu.s, p, m;
    uint32_t nz, t, t2, cyc = a26_cyc;
    uint8_t bus = a26_bus;
    const uint32_t ram_mask = a26_stack ? 0x1380 : 0x1280;  // which writes are RAM and nothing else (an FE cart watches the stack)
    (void)ram_mask;
    UNPACK(cpu.p);
    while (LIKELY(cyc < a26_until)) {
        switch (RD(pc++)) {
        GROUP(0x00, ORA) GROUP(0x20, AND) GROUP(0x40, EOR) GROUP(0x60, ADC) GROUP(0xe0, SBC)
#define CMPA(v) CMP(a, v)
        GROUP(0xc0, CMPA)
#define LDA(v) NZ(a = (v))
        GROUP(0xa0, LDA)
        SHIFTS(0x00, ASL) SHIFTS(0x20, ROL) SHIFTS(0x40, LSR) SHIFTS(0x60, ROR) SHIFTS(0xc0, DEC) SHIFTS(0xe0, INC)
        ILLEGAL(0x00, SLO) ILLEGAL(0x20, RLA) ILLEGAL(0x40, SRE) ILLEGAL(0x60, RRA) ILLEGAL(0xc0, DCP) ILLEGAL(0xe0, ISB)
        case 0x0a: DUMMY(pc); ASL(a); break;
        case 0x2a: DUMMY(pc); ROL(a); break;
        case 0x4a: DUMMY(pc); LSR(a); break;
        case 0x6a: DUMMY(pc); ROR(a); break;

        case 0x81: INDX(); WR(ea, a); break;
        case 0x85: ZP(); WR(ea, a); break;
        case 0x8d: ABS(); WR(ea, a); break;
        case 0x91: INDY(1); WR(ea, a); break;
        case 0x95: ZPI(x); WR(ea, a); break;
        case 0x99: ABSI(y, 1); WR(ea, a); break;
        case 0x9d: ABSI(x, 1); WR(ea, a); break;
        case 0x86: ZP(); WR(ea, x); break;
        case 0x8e: ABS(); WR(ea, x); break;
        case 0x96: ZPI(y); WR(ea, x); break;
        case 0x84: ZP(); WR(ea, y); break;
        case 0x8c: ABS(); WR(ea, y); break;
        case 0x94: ZPI(x); WR(ea, y); break;

        case 0xa2: NZ(x = IMM()); break;
        case 0xa6: ZP(); NZ(x = RDZ(ea)); break;
        case 0xae: ABS(); NZ(x = RD(ea)); break;
        case 0xb6: ZPI(y); NZ(x = RDZ(ea)); break;
        case 0xbe: ABSI(y, 0); NZ(x = RD(ea)); break;
        case 0xa0: NZ(y = IMM()); break;
        case 0xa4: ZP(); NZ(y = RDZ(ea)); break;
        case 0xac: ABS(); NZ(y = RD(ea)); break;
        case 0xb4: ZPI(x); NZ(y = RDZ(ea)); break;
        case 0xbc: ABSI(x, 0); NZ(y = RD(ea)); break;

        case 0xe0: m = IMM(); CMP(x, m); break;
        case 0xe4: ZP(); m = RDZ(ea); CMP(x, m); break;
        case 0xec: ABS(); m = RD(ea); CMP(x, m); break;
        case 0xc0: m = IMM(); CMP(y, m); break;
        case 0xc4: ZP(); m = RDZ(ea); CMP(y, m); break;
        case 0xcc: ABS(); m = RD(ea); CMP(y, m); break;
#define BIT(v) do { m = (v); p = (uint8_t)((p & ~FV) | (m & FV)); nz = ((m & a) ? 1 : 0) | (m & 0x80) << 8; } while (0)
        case 0x24: ZP(); BIT(RDZ(ea)); break;
        case 0x2c: ABS(); BIT(RD(ea)); break;

        case 0x10: BRANCH(!((nz | nz >> 8) & 0x80)); break;
        case 0x30: BRANCH((nz | nz >> 8) & 0x80); break;
        case 0x50: BRANCH(!(p & FV)); break;
        case 0x70: BRANCH(p & FV); break;
        case 0x90: BRANCH(!(p & FC)); break;
        case 0xb0: BRANCH(p & FC); break;
        case 0xd0: BRANCH(nz & 0xff); break;
        case 0xf0: BRANCH(!(nz & 0xff)); break;

        case 0x4c: ABS(); pc = ea; break;
        case 0x6c: ABS(); t = RD(ea); pc = (uint16_t)(t | RD((uint16_t)((ea & 0xff00) | ((ea + 1) & 0xff))) << 8); break;
        case 0x20: ea = IMM(); DUMMY(0x100 | s); PUSH((uint8_t)(pc >> 8)); PUSH((uint8_t)pc); pc = (uint16_t)(ea | RD(pc) << 8); break;
        case 0x60: DUMMY(pc); DUMMY(0x100 | s); t = PULL(); pc = (uint16_t)(t | PULL() << 8); DUMMY(pc); pc++; break;
        case 0x40: DUMMY(pc); DUMMY(0x100 | s); m = PULL(); UNPACK(m); t = PULL(); pc = (uint16_t)(t | PULL() << 8); break;
        case 0x00: IMM(); PUSH((uint8_t)(pc >> 8)); PUSH((uint8_t)pc); PUSH((uint8_t)(PACK() | FB)); p |= FI;
                   t = RD(0xfffe); pc = (uint16_t)(t | RD(0xffff) << 8); break;
        case 0x08: DUMMY(pc); PUSH((uint8_t)(PACK() | FB)); break;
        case 0x28: DUMMY(pc); DUMMY(0x100 | s); m = PULL(); UNPACK(m); break;
        case 0x48: DUMMY(pc); PUSH(a); break;
        case 0x68: DUMMY(pc); DUMMY(0x100 | s); NZ(a = PULL()); break;

        case 0x18: DUMMY(pc); p &= (uint8_t)~FC; break;
        case 0x38: DUMMY(pc); p |= FC; break;
        case 0x58: DUMMY(pc); p &= (uint8_t)~FI; break;
        case 0x78: DUMMY(pc); p |= FI; break;
        case 0xb8: DUMMY(pc); p &= (uint8_t)~FV; break;
        case 0xd8: DUMMY(pc); p &= (uint8_t)~FD; break;
        case 0xf8: DUMMY(pc); p |= FD; break;
        case 0xaa: DUMMY(pc); NZ(x = a); break;
        case 0x8a: DUMMY(pc); NZ(a = x); break;
        case 0xa8: DUMMY(pc); NZ(y = a); break;
        case 0x98: DUMMY(pc); NZ(a = y); break;
        case 0xba: DUMMY(pc); NZ(x = s); break;
        case 0x9a: DUMMY(pc); s = x; break;
        case 0xe8: DUMMY(pc); INC(x); break;
        case 0xca: DUMMY(pc); DEC(x); break;
        case 0xc8: DUMMY(pc); INC(y); break;
        case 0x88: DUMMY(pc); DEC(y); break;

        // the undocumented ones
        case 0xea: case 0x1a: case 0x3a: case 0x5a: case 0x7a: case 0xda: case 0xfa: DUMMY(pc); break;
        case 0x80: case 0x82: case 0x89: case 0xc2: case 0xe2: IMM(); break;
        case 0x04: case 0x44: case 0x64: ZP(); RDZ(ea); break;
        case 0x14: case 0x34: case 0x54: case 0x74: case 0xd4: case 0xf4: ZPI(x); RDZ(ea); break;
        case 0x0c: ABS(); RD(ea); break;
        case 0x1c: case 0x3c: case 0x5c: case 0x7c: case 0xdc: case 0xfc: ABSI(x, 0); RD(ea); break;
        case 0xa3: INDX(); NZ(a = x = RD(ea)); break;
        case 0xa7: ZP(); NZ(a = x = RDZ(ea)); break;
        case 0xaf: ABS(); NZ(a = x = RD(ea)); break;
        case 0xb3: INDY(0); NZ(a = x = RD(ea)); break;
        case 0xb7: ZPI(y); NZ(a = x = RDZ(ea)); break;
        case 0xbf: ABSI(y, 0); NZ(a = x = RD(ea)); break;
        case 0xab: m = IMM(); NZ(a = x = (uint8_t)((a | 0xee) & m)); break;
        case 0x83: INDX(); WR(ea, a & x); break;
        case 0x87: ZP(); WR(ea, a & x); break;
        case 0x8f: ABS(); WR(ea, a & x); break;
        case 0x97: ZPI(y); WR(ea, a & x); break;
        case 0x0b: case 0x2b: AND(IMM()); p = (uint8_t)((p & ~FC) | a >> 7); break;
        case 0x4b: AND(IMM()); LSR(a); break;
        case 0x6b: {
            m = IMM() & a;
            const uint8_t r = (uint8_t)(m >> 1 | (p & FC) << 7);
            NZ(r);
            if (p & FD) {
                p = (uint8_t)((p & ~(FC | FV)) | ((r ^ m) & 0x40));
                uint8_t q = r;
                if ((m & 15) + (m & 1) > 5) q = (uint8_t)((q & 0xf0) | ((q + 6) & 15));
                if ((m & 0xf0) + (m & 0x10) > 0x50) { q = (uint8_t)(q + 0x60); p |= FC; }
                a = q;
            } else {
                p = (uint8_t)((p & ~(FC | FV)) | (r >> 6 & 1) | (((r >> 6) ^ (r >> 5)) & 1) << 6);
                a = r;
            }
            break;
        }
        case 0x8b: m = IMM(); NZ(a = (uint8_t)((a | 0xee) & x & m)); break;
        case 0xcb: m = IMM(); t = (a & x); CMP(t, m); x = (uint8_t)(t - m); break;
        case 0xeb: SBC(IMM()); break;
        case 0xbb: ABSI(y, 0); NZ(a = x = s = (uint8_t)(RD(ea) & s)); break;
        case 0x93: INDY(1); SH(a & x); break;
        case 0x9f: ABSI(y, 1); SH(a & x); break;
        case 0x9b: ABSI(y, 1); s = a & x; SH(s); break;
        case 0x9c: ABSI(x, 1); SH(y); break;
        case 0x9e: ABSI(y, 1); SH(x); break;
        default:                                            // JAM: the 6507 stops, the TIA goes on
            a26_jammed = true;
            pc--;
            cyc += 76;
            OUT();
            a26_tia_line();
            break;
        }
    }
    OUT();
    cpu.pc = pc;
    cpu.a = a;
    cpu.x = x;
    cpu.y = y;
    cpu.s = s;
    cpu.p = PACK();
}


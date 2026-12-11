/* Fallback interpreter for PS2 EE code the recompiler missed. Off in normal play.
 *
 * With RECOMP_DISCOVER=1, a call to a missing function is logged to
 * missing_entries.txt and run here, so one run finds every missing function
 * instead of stopping at the first. It follows tools/recomp_ee.py instruction
 * by instruction: the same helpers, the same order around delay slots, the same
 * cycle counts. Change both together; tools/interptest.py compares them. */
#include "ee.h"
#include <stdlib.h>

ee_fn ee_lookup(u32 addr);

#define OP (w >> 26)
#define RS ((w >> 21) & 31)
#define RT ((w >> 16) & 31)
#define RD ((w >> 11) & 31)
#define SA ((w >> 6) & 31)
#define FN (w & 63)
#define IMM (w & 0xffffu)
#define SIMM ((s64)(s16)w)
#define SX(x) ((u64)(s64)(s32)(x))

int interp_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_DISCOVER"); on = e && *e && *e != '0'; }
    return on;
}

static int valid(u32 w) {
    static const u8 bad_special[64] = { [1] = 1, [5] = 1, [14] = 1, [21] = 1, [28] = 1, 1, 1, 1, [53] = 1, [55] = 1, [57] = 1, [61] = 1 };
    u32 op = OP, rs = RS;
    switch (op) {
    case 0: return !bad_special[FN];
    case 0x11: return rs == 0 || rs == 2 || rs == 4 || rs == 6 || rs == 8 || rs == 0x10 || rs == 0x14;
    case 0x13: case 0x1d: case 0x30: case 0x32: case 0x34: case 0x35: case 0x38: case 0x3a: case 0x3b: case 0x3c: case 0x3d: return 0;
    }
    return 1;
}

enum { PLAIN, B, BL, BAL, BALL, J, JAL, JR, JALR };
static int kind(u32 w) {
    u32 op = OP, rt = RT;
    if (op == 0) return FN == 8 ? JR : FN == 9 ? JALR : PLAIN;
    if (op == 1) return rt <= 1 ? B : rt <= 3 ? BL : rt == 0x10 || rt == 0x11 ? BAL : rt == 0x12 || rt == 0x13 ? BALL : PLAIN;
    if (op == 2) return J;
    if (op == 3) return JAL;
    if (op >= 4 && op <= 7) return B;
    if (op >= 0x14 && op <= 0x17) return BL;
    if (op >= 0x10 && op <= 0x12 && RS == 8) return rt & 2 ? BL : B;
    return PLAIN;
}

/* A bad pointer is not a missing function: it must lie among the known ones and hold valid
 * instructions up to a jump that ends the run. */
int interp_plausible(u32 a) {
    if (a & 3 || a < ee_table[0].addr || a >= ee_table[ee_table_count - 1].addr + 0x10000 || !ee_ptr(a) || mr32(a) == 0) return 0;
    for (int n = 0; n < 4096; n++, a += 4) {
        u32 w = ee_ptr(a) ? mr32(a) : 0xffffffffu;
        if (!valid(w)) return 0;
        if (kind(w) == JR || kind(w) == J || (w >> 16) == 0x1000) return ee_ptr(a + 4) && valid(mr32(a + 4));
    }
    return 0;
}

static void cop1(u32 pc, u32 w) {
    int ft = RT, fs = RD, fd = SA;
#define F(n) ee.fpr[n].f
#define U(n) ee.fpr[n].u
    switch (RS) {
    case 0: if (RT) GD(RT) = SX(U(fs)); return;
    case 2: if (RT) GD(RT) = SX(fpu_cfc1(fs)); return;
    case 4: U(fs) = GW(RT); return;
    case 6: fpu_ctc1(fs, GW(RT)); return;
    case 0x14: if (FN == 0x20) { F(fd) = (float)(s32)U(fs); return; } ee_bad(pc, w); return;
    case 0x10: break;
    default: ee_bad(pc, w); return;
    }
    switch (FN) {
    case 0: F(fd) = fpu_add(F(fs), F(ft)); break;
    case 1: F(fd) = fpu_sub(F(fs), F(ft)); break;
    case 2: F(fd) = fpu_mul(F(fs), F(ft)); break;
    case 3: F(fd) = fpu_div(F(fs), F(ft)); break;
    case 4: F(fd) = fpu_sqrt(F(ft)); break;
    case 5: U(fd) = U(fs) & 0x7fffffffu; break;
    case 6: U(fd) = U(fs); break;
    case 7: U(fd) = U(fs) ^ 0x80000000u; break;
    case 0x16: F(fd) = fpu_rsqrt(F(fs), F(ft)); break;
    case 0x18: ee.acc.f = fpu_add(F(fs), F(ft)); break;
    case 0x19: ee.acc.f = fpu_sub(F(fs), F(ft)); break;
    case 0x1a: ee.acc.f = fpu_mul(F(fs), F(ft)); break;
    case 0x1c: F(fd) = fpu_add(ee.acc.f, fpu_mul(F(fs), F(ft))); break;
    case 0x1d: F(fd) = fpu_sub(ee.acc.f, fpu_mul(F(fs), F(ft))); break;
    case 0x1e: ee.acc.f = fpu_add(ee.acc.f, fpu_mul(F(fs), F(ft))); break;
    case 0x1f: ee.acc.f = fpu_sub(ee.acc.f, fpu_mul(F(fs), F(ft))); break;
    case 0x24: U(fd) = fpu_cvtw(F(fs)); break;
    case 0x28: F(fd) = fpu_max(F(fs), F(ft)); break;
    case 0x29: F(fd) = fpu_min(F(fs), F(ft)); break;
    case 0x30: ee.fcr31 &= ~FPU_C; break;
    case 0x32: FPU_SETC(fpu_in(F(fs)) == fpu_in(F(ft))); break;
    case 0x34: FPU_SETC(fpu_in(F(fs)) < fpu_in(F(ft))); break;
    case 0x36: FPU_SETC(fpu_in(F(fs)) <= fpu_in(F(ft))); break;
    default: ee_bad(pc, w);
    }
}

#define SET(r, x) do { u64 v_ = (x); if (r) GD(r) = v_; } while (0)

/* One instruction that is not a branch. Returns 1 when the function ends here (eret). */
static int exec(u32 pc, u32 w) {
    int rs = RS, rt = RT, rd = RD, sa = SA;
    u64 s = GD(rs), t = GD(rt);
    u32 sw = (u32)s, tw = (u32)t, ea = sw + (u32)SIMM;
    switch (OP) {
    case 0:
        switch (FN) {
        case 0:  SET(rd, SX(tw << sa)); break;
        case 2:  SET(rd, SX(tw >> sa)); break;
        case 3:  SET(rd, SX((s32)tw >> sa)); break;
        case 4:  SET(rd, SX(tw << (sw & 31))); break;
        case 6:  SET(rd, SX(tw >> (sw & 31))); break;
        case 7:  SET(rd, SX((s32)tw >> (sw & 31))); break;
        case 10: if (t == 0) SET(rd, s); break;
        case 11: if (t != 0) SET(rd, s); break;
        case 12: ee_syscall(pc); break;
        case 13: ee_break(pc, (w >> 6) & 0xfffff); break;
        case 15: break;
        case 16: SET(rd, ee.hi.d[0]); break;
        case 17: ee.hi.d[0] = s; break;
        case 18: SET(rd, ee.lo.d[0]); break;
        case 19: ee.lo.d[0] = s; break;
        case 20: SET(rd, t << (sw & 63)); break;
        case 22: SET(rd, t >> (sw & 63)); break;
        case 23: SET(rd, (u64)((s64)t >> (sw & 63))); break;
        case 24: { s64 m = (s64)(s32)sw * (s32)tw; ee.lo.d[0] = SX(m); ee.hi.d[0] = SX(m >> 32); SET(rd, ee.lo.d[0]); break; }
        case 25: { u64 m = (u64)sw * tw; ee.lo.d[0] = SX(m); ee.hi.d[0] = SX(m >> 32); SET(rd, ee.lo.d[0]); break; }
        case 26: ee_div(sw, tw, 0); break;
        case 27: ee_divu(sw, tw, 0); break;
        case 32: case 33: SET(rd, SX(sw + tw)); break;
        case 34: case 35: SET(rd, SX(sw - tw)); break;
        case 36: SET(rd, s & t); break;
        case 37: SET(rd, s | t); break;
        case 38: SET(rd, s ^ t); break;
        case 39: SET(rd, ~(s | t)); break;
        case 40: SET(rd, ee.sa); break;
        case 41: ee.sa = sw & 15; break;
        case 42: SET(rd, (s64)s < (s64)t); break;
        case 43: SET(rd, s < t); break;
        case 44: case 45: SET(rd, s + t); break;
        case 46: case 47: SET(rd, s - t); break;
        case 48: case 49: case 50: case 51: case 52: case 54: break;   /* traps */
        case 56: SET(rd, t << sa); break;
        case 58: SET(rd, t >> sa); break;
        case 59: SET(rd, (u64)((s64)t >> sa)); break;
        case 60: SET(rd, t << (sa + 32)); break;
        case 62: SET(rd, t >> (sa + 32)); break;
        case 63: SET(rd, (u64)((s64)t >> (sa + 32))); break;
        default: ee_bad(pc, w);
        }
        break;
    case 1:
        if (rt == 0x18) ee.sa = (sw ^ IMM) & 15;
        else if (rt == 0x19) ee.sa = ((sw ^ IMM) & 7) << 1;
        else if (rt < 8 || rt > 14) ee_bad(pc, w);
        break;
    case 8: case 9: SET(rt, SX(ea)); break;
    case 0x18: case 0x19: SET(rt, s + (u64)SIMM); break;
    case 10: SET(rt, (s64)s < SIMM); break;
    case 11: SET(rt, s < (u64)SIMM); break;
    case 12: SET(rt, s & IMM); break;
    case 13: SET(rt, s | IMM); break;
    case 14: SET(rt, s ^ IMM); break;
    case 15: SET(rt, SX(IMM << 16)); break;
    case 0x10:
        if (rs == 0) { if (rt) GD(rt) = SX(cop0_read(rd)); }
        else if (rs == 4) cop0_write(rd, tw);
        else if (rs == 0x10) {
            if (FN == 0x18) { ee_eret(); return 1; }
            if (FN == 0x38) ee_ei();
            else if (FN == 0x39) ee_di();
        }
        break;
    case 0x11: cop1(pc, w); break;
    case 0x12:
        if (rs == 1) vu0_qmfc2(rt, rd);
        else if (rs == 2) vu0_cfc2(rt, rd);
        else if (rs == 5) vu0_qmtc2(rt, rd);
        else if (rs == 6) vu0_ctc2(rt, rd);
        else if (rs >= 0x10) vu0_macro(w);
        else ee_bad(pc, w);
        break;
    case 0x1c: mmi_exec(w); break;
    case 0x1e: if (rt) mrq(ea, rt); break;
    case 0x1f: mwq(ea, rt); break;
    case 0x1a: if (rt) GD(rt) = mldl(ea, t); break;
    case 0x1b: if (rt) GD(rt) = mldr(ea, t); break;
    case 32: SET(rt, (u64)(s64)(s8)mr8(ea)); break;
    case 33: SET(rt, (u64)(s64)(s16)mr16(ea)); break;
    case 34: if (rt) GD(rt) = SX(mlwl(ea, tw)); break;
    case 35: SET(rt, SX(mr32(ea))); break;
    case 36: SET(rt, mr8(ea)); break;
    case 37: SET(rt, mr16(ea)); break;
    case 38: if (rt) GD(rt) = SX(mlwr(ea, tw)); break;
    case 39: SET(rt, mr32(ea)); break;
    case 40: mw8(ea, (u8)tw); break;
    case 41: mw16(ea, (u16)tw); break;
    case 42: mswl(ea, tw); break;
    case 43: mw32(ea, tw); break;
    case 44: msdl(ea, t); break;
    case 45: msdr(ea, t); break;
    case 46: mswr(ea, tw); break;
    case 47: case 51: break;   /* cache, pref */
    case 49: ee.fpr[rt].u = mr32(ea); break;
    case 54: vu0_lqc2(ea, rt); break;
    case 55: SET(rt, mr64(ea)); break;
    case 57: mw32(ea, ee.fpr[rt].u); break;
    case 62: vu0_sqc2(ea, rt); break;
    case 63: mw64(ea, t); break;
    default: ee_bad(pc, w);
    }
    return 0;
}

static int cond(u32 w) {
    u32 op = OP; s64 s = (s64)GD(RS), t = (s64)GD(RT);
    if (op >= 0x10 && op <= 0x12) {
        int c = op == 0x10 ? ee_bc0() : op == 0x11 ? (ee.fcr31 & FPU_C) != 0 : vu0_bc2();
        return RT & 1 ? c : !c;
    }
    switch (op >= 0x14 ? op - 0x10 : op) {
    case 4: return s == t;
    case 5: return s != t;
    case 6: return s <= 0;
    case 7: return s > 0;
    default: return RT & 1 ? s >= 0 : s < 0;
    }
}

/* Runs from pc until the function returns. Calls go through ee_call, so known functions run as native code. */
void ee_interp(u32 pc) {
    unsigned n = 0;
    for (;;) {
        u32 w = mr32(pc);
        if (!valid(w)) { ee_bad(pc, w); return; }
        int k = kind(w);
        n++;
        if (k == PLAIN) {
            if (exec(pc, w)) return;
            pc += 4;
            if (n >= 64) { CYC(n); n = 0; }
            continue;
        }
        u32 dw = mr32(pc + 4), target = pc + 4 + ((u32)SIMM << 2);
#define DELAY() do { if (kind(dw) == PLAIN && exec(pc + 4, dw)) return; } while (0)
        n++; CYC(n); n = 0;
        switch (k) {
        case JR: case JALR: {
            u32 t = GW(RS);
            DELAY();
            if (k == JALR) { if (RD) GD(RD) = pc + 8; ee_call(t); pc += 8; break; }
            if (RS == 31) return;
            /* a switch jump stays in this function; a known function is a tail call */
            if (ee_lookup(t & 0x1fffffff)) { ee_call(t); return; }
            if (!interp_plausible(t & 0x1fffffff)) { ee_bad(t, 0); return; }
            pc = t & 0x1fffffff; break;
        }
        case J: case JAL: {
            u32 t = ((pc + 4) & 0xf0000000u) | ((w & 0x3ffffffu) << 2);
            DELAY();
            if (k == JAL) { GD(31) = pc + 8; ee_call(t); pc += 8; break; }
            if (ee_lookup(t & 0x1fffffff)) { ee_call(t); return; }
            pc = t; break;
        }
        case BAL: case BALL: {
            int c = cond(w);
            if (RS == 0 && (RT & 1)) { DELAY(); GD(31) = pc + 8; ee_call(target); pc += 8; break; }
            GD(31) = pc + 8;
            if (c) { DELAY(); ee_call(target); }
            else if (k == BAL) DELAY();
            pc += 8; break;
        }
        case B: {
            int c = cond(w);
            DELAY();
            pc = c ? target : pc + 8; break;
        }
        case BL:   /* likely: the delay slot runs only when the branch is taken */
            if (cond(w)) { DELAY(); pc = target; } else pc += 8;
            break;
        }
#undef DELAY
    }
}

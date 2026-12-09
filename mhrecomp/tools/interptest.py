"""Check runtime/interp.c against the recompiler: random code must give the same result both ways.

usage: python tools/interptest.py [seed]      (needs clang or gcc: CC=...; uses no game files)

Builds a made-up program of random instructions, branches and switch jumps,
translates it with the project's own recompiler, then runs every function twice
from the same random state, once as native code and once in the interpreter.
Registers, memory and cycle counts must match exactly.
"""
import os, random, struct, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); RT = os.path.join(HERE, '..', 'runtime')
PS2 = os.path.exists(os.path.join(HERE, 'recomp_ee.py'))
NF = 600
BASE = 0x00100000 if PS2 else 0x80010000
seed = int(sys.argv[1]) if len(sys.argv) > 1 else 1
rnd = random.Random(seed)
NODEST = {16, 29, 31, 28}     # 16: data pointer, 29: stack, 31: return address, 28: spare

def dst():
    while True:
        r = rnd.randrange(32)
        if r not in NODEST: return r
def src(): return rnd.randrange(32)
def I(op, rs, rt, imm): return op << 26 | rs << 21 | rt << 16 | (imm & 0xffff)
def S(rs, rt, rd, sa, fn): return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn

def plain():
    r = rnd.random()
    if r < .4:
        fn = rnd.choice([0,2,3,4,6,7,33,35,36,37,38,39,42,43] + ([10,11,20,22,23,45,47,56,58,59,60,62,63,40] if PS2 else []))
        return S(0 if fn in (0,2,3,56,58,59,60,62,63) else src(), src(), dst(), rnd.randrange(32) if fn in (0,2,3,56,58,59,60,62,63) else 0, fn)
    if r < .5:
        fn = rnd.choice([16,17,18,19,24,25,26,27])
        return S(src(), src(), dst() if fn in (16,18) or (PS2 and fn in (24,25)) else 0, 0, fn)
    if r < .7: return I(rnd.choice([9,10,11,12,13,14,15] + ([0x19] if PS2 else [])), src(), dst(), rnd.getrandbits(16))
    if r < .85 or not PS2:
        op = rnd.choice([32,33,34,35,36,37,38,40,41,42,43,46] + ([0x1e,0x1f,0x1a,0x1b,39,44,45,55,63,49,57,54,62] if PS2 else [50,58]))
        al = {33:2,37:2,41:2,35:4,43:4,39:4,49:4,57:4,55:8,63:8,50:4,58:4}.get(op, 16 if op in (0x1e,0x1f,54,62) else 1)
        off = rnd.randrange(0, 2048) // al * al
        return I(op, 16, dst() if op < 40 or op in (0x1a,0x1b,0x1e,55) else src(), off)
    if r < .93:    # FPU
        k = rnd.random()
        if k < .2: return 0x11 << 26 | rnd.choice([0, 4]) << 21 | dst() << 16 | rnd.randrange(32) << 11
        if k < .3: return 0x11 << 26 | 0x14 << 21 | rnd.randrange(32) << 11 | rnd.randrange(32) << 6 | 0x20
        fn = rnd.choice([0,1,2,3,4,5,6,7,0x16,0x18,0x19,0x1a,0x1c,0x1d,0x1e,0x1f,0x24,0x28,0x29,0x30,0x32,0x34,0x36])
        return 0x11 << 26 | 0x10 << 21 | S(0, rnd.randrange(32), rnd.randrange(32), rnd.randrange(32) if fn < 0x30 else 0, fn)
    if r < .97:    # MMI: multiply-add and logic
        fn = rnd.choice([0x00, 0x01, 0x18, 0x19, 0x10, 0x12])
        return 0x1c << 26 | S(src(), src(), dst(), 0, fn)
    return 0x12 << 26 | 1 << 25 | S(rnd.randrange(16), rnd.randrange(32), rnd.randrange(32), rnd.randrange(32), rnd.choice([0x28, 0x2a, 0x2c, 0x2f, 0x2b]))   # VU0

def function(addr, starts):
    body = []; n = rnd.randrange(20, 70)
    while len(body) < n:
        if rnd.random() < .15:
            off = rnd.randrange(1, 8)          # forward only, so every function ends
            c = rnd.randrange(6 + (6 if PS2 else 0) + (2 if PS2 else 0))
            if c < 2: w = I(4 + c, src(), src(), off)
            elif c < 4: w = I(4 + c, src(), 0, off)
            elif c < 6: w = I(1, src(), c - 4, off)
            elif c < 8: w = I(0x14 + c - 6, src(), src(), off)
            elif c < 10: w = I(0x16 + c - 8, src(), 0, off)
            elif c < 12: w = I(1, src(), 2 + c - 10, off)
            else: w = I(0x11, 8, rnd.randrange(4), off)
            body += [w, plain()]
        elif starts and rnd.random() < .05:    # call an earlier function, keeping ra on the stack
            t = rnd.choice(starts[-30:])
            link = (3 << 26 | (t >> 2) & 0x3ffffff) if rnd.random() < .6 else None
            body += [plain() for _ in range(9)]    # so no earlier branch lands inside the call
            body += [I(9, 29, 29, -16), I(43, 29, 31, 0)]
            if link: body += [link, plain()]
            else: body += [I(15, 0, 28, t >> 16), I(13, 28, 28, t), S(28, 0, 31, 0, 9), plain()]
            body += [I(35, 29, 31, 0), I(9, 29, 29, 16)]
        else: body.append(plain())
    body += [0] * 9                            # room for the last forward branches
    return body + [0x03e00008, plain()]

def switch_function(addr):
    # sltiu / beq / sll / lui / addu / lw / jr, then four cases
    tab = addr + 4 * 24
    hi = (tab + 0x8000) >> 16
    w = [I(12, 4, 8, 7), I(11, 8, 2, 4), I(4, 2, 0, 18), S(0, 8, 2, 2, 0), I(15, 0, 1, hi), S(1, 2, 1, 0, 33), I(35, 1, 2, tab), 0, S(2, 0, 0, 0, 8), 0]
    cases = []
    for _ in range(3): cases.append(addr + 4 * len(w)); w += [plain(), 0x03e00008, plain()]
    cases.append(cases[0])
    while len(w) < 21: w.append(0)
    w += [plain(), 0x03e00008, plain()]
    return w + cases, 24

words = []; starts = []
for k in range(NF):
    a = BASE + 4 * len(words)
    if k % 12 == 5: w, _ = switch_function(a)
    else: w = function(a, starts)
    starts.append(a); words += w
main = BASE + 4 * len(words); words += [0x03e00008, 0]
img = struct.pack(f'<{len(words)}I', *words); img += bytes(-len(img) % 2048)

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
@INC@
static unsigned rs = @SEED@u * 2654435761u + 1;
static u32 rn(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static const u32 starts[] = { @STARTS@ };
#define NS (sizeof starts / sizeof *starts)
static const u32 special[] = { 0, 1, 0xffffffffu, 0x80000000u, 0x7fffffffu, 0x3f800000u, 0x7f800000u, 0x00000001u };
@BODY@
int main(void) {
    init();
    unsigned bad = 0, runs = 0;
    static STATE s0, s1; static u8 m0[4096], m1[4096];
    for (int round = 0; round < 20; round++) for (unsigned k = 0; k < NS; k++) {
        for (unsigned i = 0; i < 4096; i++) m0[i] = (u8)rn();
        fill(); s0 = ST; memcpy(DATA, m0, 4096);
        CALL(starts[k]); s1 = ST; memcpy(m1, DATA, 4096);
        ST = s0; memcpy(DATA, m0, 4096);
        INTERP(starts[k]); runs++;
        if (memcmp(&s1, &ST, sizeof ST) || memcmp(m1, DATA, 4096)) { if (bad++ < 5) printf("differs: function %08x, round %d\n", starts[k], round); }
    }
    printf("%u runs, %u different\n", runs, bad);
    return bad != 0;
}
'''
PS1_BODY = r'''
CPU cpu; u8 psx_ram[0x200000]; u8 psx_scratch[0x400]; unsigned g_cpi = 2;
extern const psx_func_entry main_table[]; extern const unsigned main_table_count;
psx_fn psx_lookup(u32 a) { for (unsigned i = 0; i < main_table_count; i++) if (main_table[i].addr == a) return main_table[i].fn; return 0; }
void psx_call(u32 a) { psx_fn f = psx_lookup(a); if (!f) { printf("no function %08x\n", a); exit(2); } f(); }
void psx_sched(void) {} void psx_syscall(u32 p) {} void psx_break(u32 p, u32 c) {}
void psx_bad(u32 p, u32 w) { printf("bad instruction %08x at %08x\n", w, p); exit(2); }
void psx_fallthrough(u32 p) { printf("fell off at %08x\n", p); exit(2); }
u32 cop0_read(int r) { return 0; } void cop0_write(int r, u32 v) {} void cop0_rfe(void) {}
static u32 g[64]; u32 gte_read(int r) { return g[r]; } u32 gte_readc(int r) { return g[32 + r]; }
void gte_write(int r, u32 v) { g[r] = v; } void gte_writec(int r, u32 v) { g[32 + r] = v; } void gte_cmd(u32 o) {}
u32 mem_read_slow(u32 a, int s) { return 0; } void mem_write_slow(u32 a, u32 v, int s) {}
void psx_interp(u32 pc);
#define STATE CPU
#define ST cpu
#define DATA (psx_ram + 0x1c0000)
#define CALL(a) psx_call(a)
#define INTERP(a) (memset(g, 0, sizeof g), psx_interp(a))
static void init(void) { FILE *f = fopen("img", "rb"); if (!f || !fread(psx_ram + 0x10000, 1, 0x100000, f)) exit(2); fclose(f); }
static void fill(void) {
    memset(g, 0, sizeof g); memset(&cpu, 0, sizeof cpu); cpu.next_event = ~0ull; cpu.hi = rn(); cpu.lo = rn();
    for (int i = 1; i < 32; i++) R[i] = rn() & 3 ? rn() : special[rn() & 7];
    R[16] = 0x801c0000u; R[29] = 0x801e0000u; R[31] = 0xdead0000u;
}
'''
PS2_BODY = r'''
ee_state ee; u8 *ee_page[1 << 20]; _Alignas(16) u8 ee_ram[32 << 20];
ee_fn ee_lookup(u32 a) { for (unsigned i = 0; i < ee_table_count; i++) if (ee_table[i].addr == a) return ee_table[i].fn; return 0; }
void ee_call(u32 a) { ee_fn f = ee_lookup(a); if (!f) { printf("no function %08x\n", a); exit(2); } f(); }
void ee_bad(u32 p, u32 w) { printf("bad instruction %08x at %08x\n", w, p); exit(2); }
void ee_fallthrough(u32 p) { printf("fell off at %08x\n", p); exit(2); }
u32 io_read32(u32 a) { return 0; } void io_write32(u32 a, u32 v) {} u64 io_read64(u32 a) { return 0; } void io_write64(u32 a, u64 v) {}
void io_read128(u32 a, r128 *v) {} void io_write128(u32 a, const r128 *v) {} u16 io_read16(u32 a) { return 0; } void io_write16(u32 a, u16 v) {}
u8 io_read8(u32 a) { return 0; } void io_write8(u32 a, u8 v) {}
int ee_bc0(void) { return 0; } u32 cop0_read(int r) { return 0; } void cop0_write(int r, u32 v) {}
void ee_eret(void) {} void ee_ei(void) {} void ee_di(void) {} void ee_syscall(u32 p) {} void ee_break(u32 p, u32 c) {} void ee_event(void) {}
int ee_hook(u32 a) { return 0; } void ee_bb(u32 a) {} void vu_micro_run(int v, u32 p) {}
u8 vu0_mem[4096]; int g_gs_mt; void gst_vu1_start(u32 a) {} void vu1_start(u32 a) {}
void ee_interp(u32 pc);
#define STATE ee_state
#define ST ee
#define DATA (ee_ram + 0x1c00000)
#define CALL(a) ee_call(a)
#define INTERP(a) ee_interp(a)
static void init(void) {
    for (unsigned i = 0; i < (32u << 20) >> 12; i++) ee_page[i] = ee_ram + (i << 12);
    FILE *f = fopen("img", "rb"); if (!f || !fread(ee_ram + 0x100000, 1, 0x400000, f)) exit(2); fclose(f);
}
static void fill(void) {
    memset(&ee, 0, sizeof ee); ee.next_event = ~0ull;
    for (int i = 1; i < 32; i++) { for (int c = 0; c < 4; c++) ee.r[i].w[c] = rn() & 3 ? rn() : special[rn() & 7]; if (rn() & 1) ee.r[i].sd[0] = ee.r[i].sw[0]; }
    for (int i = 0; i < 32; i++) { ee.fpr[i].u = rn() & 3 ? rn() : special[rn() & 7]; for (int c = 0; c < 4; c++) ee.vf[i].u[c] = rn(); }
    ee.vf[0].u[0] = ee.vf[0].u[1] = ee.vf[0].u[2] = 0; ee.vf[0].f[3] = 1; ee.acc.u = 0x3f800000u; ee.hi.d[0] = rn(); ee.lo.d[0] = rn();
    GD(16) = 0x1c00000; GD(29) = 0x1e00000; GD(31) = 0xdead0000u;
}
'''
with tempfile.TemporaryDirectory() as T:
    j = lambda *p: os.path.join(T, *p)
    open(j('img'), 'wb').write(img); open(j('extra'), 'w').write(''.join(f'{a:08x}\n' for a in starts))
    if PS2:
        names = b'\0.text\0.shstrtab\0'; so = 0x100 + len(img); sh = (so + len(names) + 3) & ~3
        E = bytearray(0x100); E[:7] = b'\x7fELF\1\1\1'
        struct.pack_into('<HHIIIIIHHHHHH', E, 16, 2, 8, 1, main, 52, sh, 0, 52, 32, 1, 40, 3, 2)
        struct.pack_into('<8I', E, 52, 1, 0x100, BASE, BASE, len(img), len(img), 7, 16)
        open(j('in'), 'wb').write(bytes(E) + img + names + bytes(sh - so - len(names)) + bytes(40) +
            struct.pack('<10I', 1, 1, 6, BASE, 0x100, 4 * len(words), 0, 0, 16, 0) + struct.pack('<10I', 7, 3, 0, 0, so, len(names), 0, 0, 1, 0))
        cmd = ['recomp_ee.py', j('in'), j('gen')]
    else:
        H = bytearray(2048); H[:8] = b'PS-X EXE'; struct.pack_into('<I', H, 16, main); struct.pack_into('<II', H, 24, BASE, len(img))
        open(j('in'), 'wb').write(H + img); cmd = ['recomp.py', j('in'), 'main', j('gen')]
    subprocess.run([sys.executable, '-I', os.path.join(HERE, cmd[0])] + cmd[1:] + ['--extra', j('extra')], check=True, stdout=subprocess.DEVNULL)
    h = HARNESS.replace('@INC@', '#include "ee.h"' if PS2 else '#include "psx.h"').replace('@BODY@', PS2_BODY if PS2 else PS1_BODY)
    open(j('h.c'), 'w').write(h.replace('@SEED@', str(seed)).replace('@STARTS@', ','.join(f'0x{a:08x}u' for a in starts)))
    gen = [j('gen', n) for n in os.listdir(j('gen')) if n.endswith('.c')]
    rt = [os.path.join(RT, n) for n in (('interp.c', 'mmi.c', 'vu0.c') if PS2 else ('interp.c',))]
    cc = os.environ.get('CC', 'clang')
    subprocess.run([cc, '-O1', '-w', '-fno-strict-aliasing', '-fwrapv', '-I', RT, '-I', j('gen'), j('h.c')] + rt + gen + ['-o', j('t.exe'), '-lm'], check=True)
    print(f'{"PS2" if PS2 else "PS1"}, seed {seed}:', end=' ', flush=True)
    sys.exit(subprocess.run([j('t.exe')], cwd=T).returncode)

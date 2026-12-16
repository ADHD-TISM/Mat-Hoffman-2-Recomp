/* VU micro mode interpreter for VU0 and VU1.
 *
 * A microprogram runs to its E bit when MSCAL/MSCNT (VIF) or VCALLMS (EE)
 * starts it. Each 64-bit pair runs upper and lower together: the upper
 * result is computed first and committed after the lower op, so neither sees
 * the other's write and the upper wins if both write one register. Branches
 * have one delay slot, the E bit one more pair. FMAC values are available
 * immediately here. Q and P reads have no interlock. FDIV and EFU issue
 * and WAITQ/WAITP advance both scalar pipelines through their stalls.
 * Clip flags have a four-pair delay. XGKICK sends the GIF
 * packet at once on path 1. VU0 uses the EE's COP2 registers. */
#include "vu_core.h"

vf128 vu1_vf[32], vu1_acc;
u32 vu1_vi[32];
fr vu1_q, vu1_i;
vu_t VU[2];
static int vu_ready;
int vu_no_kick;          /* VU_CHECK: the reference run must not send GIF data */

static void vu_setup(void) {
    if (vu_ready) return;
    vu_ready = 1;
    VU[0].vf = ee.vf; VU[0].vi = ee.vi; VU[0].acc = &ee.vacc; VU[0].q = &ee.vq; VU[0].i = &ee.vi_reg;
    VU[0].mem = vu0_mem; VU[0].qmask = 0xff; VU[0].code = vu0_code; VU[0].cmask = 0xfff;
    VU[1].vf = vu1_vf; VU[1].vi = vu1_vi; VU[1].acc = &vu1_acc; VU[1].q = &vu1_q; VU[1].i = &vu1_i;
    VU[1].mem = vu1_mem; VU[1].qmask = 0x3ff; VU[1].code = vu1_code; VU[1].cmask = 0x3fff; VU[1].rf1 = 1;
    vu1_vf[0].f[3] = 1.0f;
}

/* ---- XGKICK: walk the GIF packet in VU1 memory up to EOP --------------------- */
static void vu_dump(void) {
    /* called on every XGKICK: read the environment once (getenv was 40% of level time) */
    static int done, init; static const char *d; static u64 at;
    if (done) return;
    if (!init) { init = 1; d = getenv("VU_DUMP"); const char *a = getenv("VU_DUMP_AT"); at = a ? strtoull(a, 0, 10) : 0; if (!d) done = 1; }
    if (done || g_frame < at) return;
    done = 1;
    char name[512]; FILE *f;
    snprintf(name, sizeof name, "%s/vu1_code.bin", d); if ((f = fopen(name, "wb"))) { fwrite(vu1_code, 1, sizeof vu1_code, f); fclose(f); }
    snprintf(name, sizeof name, "%s/vu1_mem.bin", d); if ((f = fopen(name, "wb"))) { fwrite(vu1_mem, 1, sizeof vu1_mem, f); fclose(f); }
    LOG("vu: dumped VU1 code and memory to %s\n", d);
}

#undef xgkick
void vu_xgkick(vu_t *v, u32 addr) {
    vu_dump();
    for (int guard = 0; guard < 1024; guard++) {
        u64 lo; memcpy(&lo, qptr(v, addr), 8);
        u32 nloop = lo & 0x7fff, eop = (lo >> 15) & 1, flg = (lo >> 58) & 3, nreg = (lo >> 60) & 15;
        if (!nreg) nreg = 16;
        u32 n = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
        for (u32 k = 0; k <= n; ) {   /* in runs that do not wrap at the end of VU memory */
            u32 a = (addr + k) & QMASK(v), run = QMASK(v) + 1 - a;
            if (run > n + 1 - k) run = n + 1 - k;
            gif_transfer((const u8 *)qptr(v, a), run, 1);
            k += run;
        }
        addr += n + 1;
        if (eop) return;
    }
}
#define xgkick vu_xgkick

/* ---- VU1 code snapshots ---------------------------------------------------------------
 * MPG writes that change VU1 micro memory bump vu1_code_gen (vif.c). The code
 * is then hashed again. VU_RECORD=<dir> writes a snapshot there when a run
 * from it had no compiled code: vu1_<hash>.bin plus the entries that missed
 * (vu1_<hash>.pcs), for the VU1 recompiler (tools/recomp_vu.py). The .pcs
 * holds this run's misses only: merge it into gen_vu, do not copy over. */
u32 vu1_code_gen = 1;
static u32 seen_gen;
u64 vu1_code_hash;
static const char *rec_dir;
static int rec_init;
typedef struct { u64 hash; u16 pcs[64]; int npcs, written; } snap_t;
static snap_t snaps[256]; static int nsnaps; static snap_t *cur_snap;

static u64 hash_code(void) {
    u64 h = 0xcbf29ce484222325ull;
    const u64 *p = (const u64 *)vu1_code;
    for (int i = 0; i < 0x4000 / 8; i++) { h ^= p[i]; h *= 0x100000001b3ull; }
    return h;
}

/* called before every VU1 run: keeps vu1_code_hash and cur_snap current */
static void vu1_code_check(void) {
    if (!rec_init) { rec_init = 1; rec_dir = getenv("VU_RECORD"); if (rec_dir && !*rec_dir) rec_dir = 0; }
    if (seen_gen == vu1_code_gen) return;
    seen_gen = vu1_code_gen;
    vu1_code_hash = hash_code();
    cur_snap = 0;   /* snaps[] holds recorded images only: rec_missed adds this one on its first miss */
    for (int i = 0; i < nsnaps; i++) if (snaps[i].hash == vu1_code_hash) cur_snap = &snaps[i];
}

/* VU_RECORD: a run from pc had no compiled code. Write the memory image (once)
 * and add pc to its entry list. Runs that compiled code served are not
 * recorded: the image would only repeat code the recompiler already has. */
static void rec_missed(u32 pc) {
    if (!rec_dir) return;
    if (!cur_snap) {
        if (nsnaps >= 256) {
            static int told;
            if (!told++) LOG("vu: VU_RECORD: 256 VU1 memory images recorded in this run, later ones are not\n");
            return;
        }
        cur_snap = &snaps[nsnaps++]; cur_snap->hash = vu1_code_hash; cur_snap->npcs = 0; cur_snap->written = 0;
    }
    char name[512];
    if (!cur_snap->written) {
        cur_snap->written = 1;
        snprintf(name, sizeof name, "%s/vu1_%016llx.bin", rec_dir, (unsigned long long)cur_snap->hash);
        FILE *f = fopen(name, "wb"); if (f) { fwrite(vu1_code, 1, 0x4000, f); fclose(f); }
    }
    for (int i = 0; i < cur_snap->npcs; i++) if (cur_snap->pcs[i] == pc) return;
    if (cur_snap->npcs >= 64) return;
    cur_snap->pcs[cur_snap->npcs++] = (u16)pc;
    snprintf(name, sizeof name, "%s/vu1_%016llx.pcs", rec_dir, (unsigned long long)cur_snap->hash);
    FILE *f = fopen(name, "w"); if (!f) return;
    for (int i = 0; i < cur_snap->npcs; i++) fprintf(f, "%04x\n", cur_snap->pcs[i]);
    fclose(f);
}

static void vu_interp_state(vu_t *v, u32 pc, int n, int end_after, int branch_pending, u32 branch_to);
static void vu_interp(vu_t *v, u32 pc, int n) { vu_interp_state(v, pc, n, -1, 0, 0); }
static u64 n_rec_fallback;
/* a recompiled program jumped to a pair the recompiler did not generate */
void vu_rec_fallback(vu_t *v, u32 next, int ea, int bp, u32 bt) {
    static u16 seen[64]; static int nseen;
    n_rec_fallback++;
    u16 p = (u16)(next & 0x3ff8); int k;
    for (k = 0; k < nseen && seen[k] != p; k++) {}
    if (k == nseen && nseen < 64) { seen[nseen++] = p; LOG("vu: recompiled VU1 code jumped to %04x, not generated (add it as an entry)\n", p); }
    vu_interp_state(v, next, 1, ea, bp, bt);
}
/* a run starts at a pc that was not recorded as an entry (VU_RECORD): the
 * clamp analysis did not start from it, so it is interpreted */
void vu_rec_new_entry(vu_t *v, u32 pc) {
    static u16 seen[64]; static int nseen;
    u16 p = (u16)(pc & 0x3ff8); int k;
    for (k = 0; k < nseen && seen[k] != p; k++) {}
    if (k == nseen && nseen < 64) { seen[nseen++] = p; LOG("vu: VU1 run starts at %04x, not a recorded entry: interpreted (record it with VU_RECORD)\n", p); }
    vu_interp(v, pc, 1);
}
#if __has_include("vu1_rec.h")
#include "vu1_rec.h"
#else
static const struct { u64 hash; void (*fn)(vu_t *, u32); const u8 *ok; } vu1_rec_table[] = { { 0, 0, 0 } };
#endif
#ifndef VU1_HAVE_CLOSURES
static const struct { u16 entry, nr; const u16 *r; u64 h1, h2; void (*fn)(vu_t *, u32); const u32 *ok; } vu1_clo_table[] = { { 0, 0, 0, 0, 0, 0, 0 } };
#endif
const u8 *vu1_rec_ok;

static void (*rec_fn)(vu_t *, u32);
static const u8 *rec_ok;
static u32 rec_gen;
static u64 n_clo_runs, n_miss_runs, n_clo_resets;

/* ---- closures: compiled code for a memory image that is no recorded snapshot ------
 * vu1_clo_table (tools/recomp_vu.py) lists, per entry, the pairs a run from it can
 * reach in some snapshot, two hashes of their bytes and that snapshot's function.
 * If the current memory has the same bytes there, the function is valid for a run
 * from that entry. The result is kept per (memory hash, entry). */
typedef struct { u64 hash; u16 entry; s16 clo; u8 used; } clo_slot;
static clo_slot clo_cache[4096];

/* the same sums as closure_hash() in tools/recomp_vu.py */
static void clo_hash(const u16 *r, int nr, u64 *o1, u64 *o2) {
    u64 h1 = 0xcbf29ce484222325ull, h2 = 0x9e3779b97f4a7c15ull;
#define CLO_MIX(X) do { u64 x_ = (X); h1 = (h1 ^ x_) * 0x100000001b3ull; h2 = (h2 ^ x_) * 0xff51afd7ed558ccdull; h2 ^= h2 >> 29; } while (0)
    for (int i = 0; i < nr; i++) {
        u32 a = r[2 * i], b = r[2 * i + 1];
        CLO_MIX((u64)a | ((u64)b << 16));
        for (u32 q = a; q < b && q < 0x4000; q += 8) { u64 w; memcpy(&w, vu1_code + q, 8); CLO_MIX(w); }
    }
#undef CLO_MIX
    *o1 = h1; *o2 = h2;
}

/* index into vu1_clo_table of a closure that matches the memory for a run from pc, or -1 */
static int clo_find(u32 pc) {
    u32 e = pc & 0x3ff8;
    u32 k = ((u32)(vu1_code_hash ^ (vu1_code_hash >> 32)) * 0x9e3779b1u + e) & 4095;
    static int clo_used;
    if (clo_used >= 3072) {     /* three quarters full: start over (the entries are only a cache) */
        n_clo_resets++;
        memset(clo_cache, 0, sizeof clo_cache); clo_used = 0;
    }
    for (int n = 0; n < 4096; n++, k = (k + 1) & 4095) {
        clo_slot *c = &clo_cache[k];
        if (c->used) {
            if (c->hash == vu1_code_hash && c->entry == e) return c->clo;
            continue;
        }
        int found = -1;
        for (int i = 0; vu1_clo_table[i].fn && found < 0 && i < 32767; i++) {
            if (vu1_clo_table[i].entry != e) continue;
            u64 h1, h2; clo_hash(vu1_clo_table[i].r, vu1_clo_table[i].nr, &h1, &h2);
            if (h1 == vu1_clo_table[i].h1 && h2 == vu1_clo_table[i].h2) found = i;
        }
        c->used = 1; c->hash = vu1_code_hash; c->entry = (u16)e; c->clo = (s16)found;
        clo_used++;
        return found;
    }
    return -1;      /* not reached: the cache is emptied before it fills */
}

/* the closure's entry table, one byte per pair as the generated code reads it */
static const u8 *clo_ok(int i) {
    static u8 *tab[4096];
    if (i < 0 || i >= 4096) return 0;
    if (!tab[i]) {
        tab[i] = calloc(1, 0x4000 / 8);
        if (!tab[i]) return 0;
        for (int q = 0; q < 0x4000 / 8; q++) tab[i][q] = (u8)((vu1_clo_table[i].ok[q >> 5] >> (q & 31)) & 1);
    }
    return tab[i];
}
static int rec_mode = -1;        /* 0 interpreter only (VU_INTERP), 1 compiled, 2 compiled + check every run (VU_CHECK) */
static u64 n_rec_runs, n_check_runs, n_check_bad;


/* VU_CHECK: run the interpreter on a copy first, then the compiled code, and compare */
typedef struct { vf128 vf[32], acc; u32 vi[32]; fr q, i; u32 p, status, mac, q_pend, p_pend, tpc; int q_wait, p_wait; u8 mem[0x4000]; } vu1_snap;
static void snap_take(vu1_snap *s, vu_t *v) {
    memcpy(s->vf, VFP(v), sizeof s->vf); s->acc = *ACCP(v); memcpy(s->vi, VIP(v), sizeof s->vi);
    s->q = *v->q; s->i = *v->i; s->p = v->p; s->status = v->status; s->mac = v->mac;
    s->q_pend = v->q_pend; s->p_pend = v->p_pend; s->q_wait = v->q_wait; s->p_wait = v->p_wait; s->tpc = v->tpc;
    memcpy(s->mem, MEMP(v), sizeof s->mem);
}
static void snap_put(const vu1_snap *s, vu_t *v) {
    memcpy(VFP(v), s->vf, sizeof s->vf); *ACCP(v) = s->acc; memcpy(VIP(v), s->vi, sizeof s->vi);
    *v->q = s->q; *v->i = s->i; v->p = s->p; v->status = s->status; v->mac = s->mac;
    v->q_pend = s->q_pend; v->p_pend = s->p_pend; v->q_wait = s->q_wait; v->p_wait = s->p_wait; v->tpc = s->tpc;
    memcpy(MEMP(v), s->mem, sizeof s->mem);
}
static int snap_diff(const vu1_snap *a, const vu1_snap *b, char *why, size_t n) {
    for (int r = 0; r < 32; r++) for (int c = 0; c < 4; c++)
        if (a->vf[r].u[c] != b->vf[r].u[c]) { snprintf(why, n, "vf%d.%c %08x vs %08x", r, "xyzw"[c], a->vf[r].u[c], b->vf[r].u[c]); return 1; }
    for (int c = 0; c < 4; c++) if (a->acc.u[c] != b->acc.u[c]) { snprintf(why, n, "acc.%c", "xyzw"[c]); return 1; }
    /* MAC/status (vi16/vi17) are not compared: the recompiled code drops flag updates nothing reads */
    for (int r = 0; r < 32; r++) if (r != 16 && r != 17 && a->vi[r] != b->vi[r]) { snprintf(why, n, "vi%d %x vs %x", r, a->vi[r], b->vi[r]); return 1; }
    if (a->q.u != b->q.u || a->i.u != b->i.u || a->p != b->p) { snprintf(why, n, "q/i/p"); return 1; }
    if (a->tpc != b->tpc) { snprintf(why, n, "tpc %x vs %x", a->tpc, b->tpc); return 1; }
    for (u32 k = 0; k < sizeof a->mem; k += 4) if (memcmp(a->mem + k, b->mem + k, 4)) { snprintf(why, n, "mem qw %x", k >> 4); return 1; }
    return 0;
}

static void vu1_run_compiled(vu_t *v, u32 pc) {
    if (rec_mode < 0) rec_mode = getenv("VU_INTERP") ? 0 : getenv("VU_CHECK") ? 2 : 1;
    if (rec_gen != vu1_code_gen) {
        rec_gen = vu1_code_gen; rec_fn = 0; rec_ok = 0;
        for (int k = 0; vu1_rec_table[k].fn; k++) if (vu1_rec_table[k].hash == vu1_code_hash) { rec_fn = vu1_rec_table[k].fn; rec_ok = vu1_rec_table[k].ok; }
    }
    /* compiled code for this run: the recorded snapshot if pc is one of its entries,
       else a closure of pc that matches the memory */
    void (*fn)(vu_t *, u32) = 0; const u8 *ok = 0;
    if (rec_mode) {
        if (rec_fn && rec_ok[(pc & 0x3ff8) >> 3]) { fn = rec_fn; ok = rec_ok; }
        else {
            int c = clo_find(pc);
            if (c >= 0 && (ok = clo_ok(c))) { fn = vu1_clo_table[c].fn; n_clo_runs++; }
        }
    }
    if (!fn) {
        if (rec_mode) {
            n_miss_runs++;
            /* The game swaps VU1 programs about 8 times a frame: report each case once. */
            static struct { u64 hash; u16 pc; } told[256]; static int ntold; int k;
            u16 e = (u16)(pc & 0x3ff8);
            for (k = 0; k < ntold && !(told[k].hash == vu1_code_hash && told[k].pc == e); k++) {}
            if (k == ntold && ntold < 256) {
                told[ntold].hash = vu1_code_hash; told[ntold++].pc = e;
                LOG("vu: VU1 code %016llx entry %04x not recompiled, interpreting (record it with VU_RECORD)\n", (unsigned long long)vu1_code_hash, e);
            }
        }
        rec_missed(pc & 0x3ff8);
        vu_interp(v, pc, 1);
        return;
    }
    vu1_rec_ok = ok;
    n_rec_runs++;
    if (rec_mode == 2) {
        static vu1_snap before, ref, got;
        snap_take(&before, v);
        vu_no_kick = 1; vu_interp(v, pc, 1); vu_no_kick = 0;
        snap_take(&ref, v);
        snap_put(&before, v);
        fn(v, pc);
        snap_take(&got, v);
        n_check_runs++;
        char why[96];
        if (snap_diff(&ref, &got, why, sizeof why)) {
            if (n_check_bad++ < 20) LOG("vu: VU_CHECK mismatch at entry %04x (frame %llu): %s\n", pc, (unsigned long long)g_frame, why);
        }
        return;
    }
    fn(v, pc);
}

/* ---- widescreen: clip the sky ------------------------------------------------------------
 * The sky box (EE fn 1d1ea0) is drawn by the VU1 program entered at 0x0890 / 0x04d8 (-> 0x0580, 0x0640). Its
 * triangle test (0x08c0) drops a triangle whose vertices straddle the guard band unless bit 0 of VU1 word 41.x is
 * set, which calls the game's own clipper (0x2b80); the other objects set it as needed (0x845, 0x847 ...), the sky
 * has 0x6 (bits 1-2 pick the path at 0x0580 / 0x0600), as no sky triangle reaches the guard band at 4:3. With Hor+
 * some do (San Francisco at 21:9: a strip at the top-left came out with ADC on every vertex and the clear colour
 * showed). With widescreen on, runs with flags 0x6 (the sky; any other object with these flags too) get clipping. Bit 0 is read
 * only by the clip sites (0x08c0, 0x1128, 0x17c8, 0x1e30, 0x2180). Only for microcode whose sky entry, dispatch and
 * path code and clipper (0x04d8-0x04f0, 0x0580-0x1530, 0x2b80-0x4000) hash as in the set this was traced in
 * (7079571abd2e2a9c; 8 of the recorded sets match). The ratio is the one the EE had when it queued the run (g_vu1_ws,
 * set by the VU stage (gsthread.c) from C_VIF1 / C_VU1), as the EE runs frames ahead; without the thread, g_ws_drawn.
 * Widescreen off: unchanged. */
int g_vu1_ws = -1;
static u64 fnv64(const u8 *p, u32 n) { u64 h = 0xcbf29ce484222325ull; while (n--) { h ^= *p++; h *= 0x100000001b3ull; } return h; }
static void sky_clip(u32 pc) {
    extern volatile int g_ws_drawn; extern int g_gs_mt;
    if ((g_gs_mt ? g_vu1_ws : g_ws_drawn) <= 0 || (pc != 0x0890 && pc != 0x04d8)) return;
    u32 w; memcpy(&w, vu1_mem + 41 * 16, 4);
    if ((w & 0xffff) != 6) return;   /* the VU reads the low 16 bits (ilw) */
    /* each microcode set checked once (a level can switch between sets every frame) */
    static struct { u64 hash; int known; } seen[256]; static int nseen;   /* more than the 125 recorded sets */
    int k = 0;
    while (k < nseen && seen[k].hash != vu1_code_hash) k++;
    if (k == nseen) {
        int known = fnv64(vu1_code + 0x04d8, 0x18) == 0xd0e29dd6edab90fdull && fnv64(vu1_code + 0x0580, 0x1530 - 0x0580) == 0x809902ba9fa99713ull &&
                    fnv64(vu1_code + 0x2b80, 0x4000 - 0x2b80) == 0xe1524de31fc0d0e6ull;
        if (nseen < 256) {
            if (!known) LOG("vu: sky clipping: microcode %016llx differs, left as it is\n", (unsigned long long)vu1_code_hash);
            seen[nseen].hash = vu1_code_hash; seen[nseen].known = known; nseen++;
        }   /* full: not stored, checked again next time, not logged again */
        if (!known) return;
    } else if (!seen[k].known) return;
    static int said; if (!said) { said = 1; LOG("vu: widescreen: runs with the sky's flags 0x6 are clipped (VU1 word 41 bit 0)\n"); }
    w |= 1; memcpy(vu1_mem + 41 * 16, &w, 4);
}

/* ---- run --------------------------------------------------------------------------- */
static void vu_run(int n, u32 pc) {
    vu_setup();
    vu_t *v = &VU[n];
    v->status = VIP(v)[16] & 0xfff; v->mac = VIP(v)[17] & 0xffff;
    if (pc == 0xffffffffu) pc = v->tpc;
    v->runs++;
    if (n == 1) { vu1_code_check(); sky_clip(pc); vu1_run_compiled(v, pc); }
    else vu_interp(v, pc, n);
    VIP(v)[16] = v->status; VIP(v)[17] = v->mac;
    clip_flush(v);
    if (v->q_wait) { QP(v)->u = v->q_pend; v->q_wait = 0; }
    if (v->p_wait) { v->p = v->p_pend; v->p_wait = 0; }
}

/* the interpreter loop; recompiled code also enters it mid-program (ea/bp/bt) */
static void vu_interp_state(vu_t *v, u32 pc, int n, int end_after, int branch_pending, u32 branch_to) {
    for (u64 guard = 0; guard < 50000000; guard++) {
        pc &= v->cmask & ~7u;
        u32 lo, hi;
        memcpy(&lo, v->code + pc, 4); memcpy(&hi, v->code + pc + 4, 4);
        v->pairs++;
        upres up;
        vu_scalar_interlock(v, lo, hi);
        upper(v, hi, &up, 0);
        u32 target = 0; int br = 0;
        if (hi & 0x80000000u) { IP(v)->u = lo; }               /* I bit: lower word is the I constant */
        else br = lower(v, lo, pc, &target, n);
        upper_commit(v, &up); clip_tick(v);
        VIP(v)[0] = 0;
        vu_scalar_tick(v, 1);
        u32 next = pc + 8;
        if (branch_pending) { next = branch_to; branch_pending = 0; }
        if (br) { branch_to = target; branch_pending = 1; }
        if (end_after == 0) { v->tpc = next; clip_flush(v); break; }
        if (end_after > 0) end_after--;
        if (hi & 0x40000000u) end_after = 0;                   /* E bit: one more pair */
        pc = next;
    }
}

void vu1_start(u32 pc) { vu_run(1, pc); }
void vu_init(void) { vu_setup(); }
void vu_micro_run(int vu, u32 pc) { vu_run(vu ? 1 : 0, pc); }

void vu_stats(void) {
    LOG("vu: vu0 %llu runs %llu pairs, vu1 %llu runs %llu interpreted pairs\n", (unsigned long long)VU[0].runs,
        (unsigned long long)VU[0].pairs, (unsigned long long)VU[1].runs, (unsigned long long)VU[1].pairs);
    LOG("vu: vu1 %llu recompiled runs, %llu checked, %llu mismatches\n", (unsigned long long)n_rec_runs,
        (unsigned long long)n_check_runs, (unsigned long long)n_check_bad);
    LOG("vu: vu1 %llu of the recompiled runs matched by closure (image or entry not recorded), %llu runs interpreted\n",
        (unsigned long long)n_clo_runs, (unsigned long long)n_miss_runs);
    if (n_clo_resets) LOG("vu: closure cache emptied %llu times (3072 memory image and entry cases each)\n", (unsigned long long)n_clo_resets);
    if (n_rec_fallback) LOG("vu: vu1 %llu jumps to pairs that were not recompiled (interpreted)\n", (unsigned long long)n_rec_fallback);
}

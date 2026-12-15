/* Entry point: load the ELF image into EE RAM and run the recompiled code. */
#include "rt.h"
#include "config.h"
#include <stdlib.h>
#include <math.h>
#include <stdarg.h>
#include <windows.h>
#include <io.h>

ee_state ee;
int g_log_sys, g_log_io, g_turbo;
static u64 max_frames;

static const char *elf_name = "SLUS_203.35";

static int show_window = 1;

/* The game reached EE code the recompiler did not generate. In a windowed run
 * say so on screen instead of just vanishing. */
static void missing_code(u32 addr, const char *what) {
    FILE *m = fopen("missing_entries.txt", "a");
    if (m) { fprintf(m, "%08x\n", addr); fclose(m); }
    if (show_window) {
        char msg[2048], cwd[4 * MAX_PATH] = "";   /* UTF-8 paths (utf8.manifest): up to 3 bytes a letter */
        GetCurrentDirectoryA(sizeof cwd, cwd);
        snprintf(msg, sizeof msg, "The game %s %08x, which was not recompiled, and has to stop.\n\n"
                 "The address was added to %s\\missing_entries.txt. Please report it. (Developers: add it "
                 "to mhrecomp\\extra_ee.txt and build again; the game then gets past this point.)", what, addr, cwd);
        MessageBoxA(NULL, msg, "Mat Hoffman's Pro BMX 2: missing code", MB_OK | MB_ICONERROR);
    }
    exit(3);
}

/* ---- crashes --------------------------------------------------------------------------
 * An unhandled exception (any thread) writes a crash report on this PC only (nothing is ever sent anywhere), next
 * to the run's log (log.c: <stem>-crash.txt, <stem>-crash.dmp, <stem>-mh2.ini; the newest 10 runs are kept), or
 * mh2_crash.txt / mh2_crash.dmp in the game folder without a log folder:
 *   the text report first (version, error, address, frame, EE ra; then the faulting module), also in the log;
 *   a small minidump (MiniDumpNormal: thread stacks and the module list, no heap) and the module
 *   lookup on a helper thread, waited 10 s at most (a loader or heap lock the crash left held cannot hang it);
 *   a copy of mh2.ini; then, in a window run, a dialog that names the files, says they hold folder paths and
 *   pieces of memory, and that reporting is the player's choice (BMX 2's crash reports, 81377ee).
 * CRASH_TEST=<frame> raises an access violation at that frame (to check this path). */
typedef BOOL (WINAPI *minidump_fn)(HANDLE, DWORD, HANDLE, int, void *, void *, void *);
/* set by crash_install: the filter takes no CRT stream lock (another thread may have crashed
   holding it) and loads no DLL on the crashed thread (the loader lock) */
static HANDLE crash_log_h = INVALID_HANDLE_VALUE, crash_sess_h = INVALID_HANDLE_VALUE;
static char crash_txt[3 * MAX_PATH + 128], crash_dump[3 * MAX_PATH + 128], crash_part[3 * MAX_PATH + 140], crash_ini[3 * MAX_PATH + 128];   /* set by crash_install */
static minidump_fn crash_md;
static char crash_dir[4 * MAX_PATH];   /* UTF-8 (utf8.manifest): up to 3 bytes a letter */
volatile LONG g_crashing;              /* gs_gl.c: closing the window does not end the game while a report is made */
extern char g_version[33];
/* to the log (stderr and the run's file) and to t; returns 1 when t got the whole line (or there is no t) */
static int crash_out(HANDLE t, const char *fmt, ...) {
    char b[512]; va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (n < 0) return 0;
    if (n >= (int)sizeof b) n = (int)sizeof b - 1;
    DWORD w; if (crash_log_h != INVALID_HANDLE_VALUE) WriteFile(crash_log_h, b, (DWORD)n, &w, NULL);
    if (crash_sess_h != INVALID_HANDLE_VALUE) WriteFile(crash_sess_h, b, (DWORD)n, &w, NULL);
    if (t == INVALID_HANDLE_VALUE) return 1;
    return WriteFile(t, b, (DWORD)n, &w, NULL) && w == (DWORD)n;
}
#define crash_log(...) crash_out(INVALID_HANDLE_VALUE, __VA_ARGS__)
/* the module lookup and the minidump, on a thread of their own (crash_filter waits for it, 10 s at most) */
static struct { EXCEPTION_POINTERS *ep; DWORD tid; void *addr; char mod[MAX_PATH]; u64 off; volatile LONG ok, mod_done; } dump_job;
static DWORD WINAPI dump_thread(void *arg) {
    (void)arg;
    HMODULE hm = NULL;   /* the faulting module (takes the loader lock: here, inside the time limit) */
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)dump_job.addr, &hm) && hm) {
        char m[MAX_PATH] = "?";
        GetModuleFileNameA(hm, m, sizeof m); dump_job.off = (u64)((uintptr_t)dump_job.addr - (uintptr_t)hm);
        const char *s = strrchr(m, '\\'); snprintf(dump_job.mod, sizeof dump_job.mod, "%s", s ? s + 1 : m);   /* the file name only */
    }
    InterlockedExchange(&dump_job.mod_done, 1);
    if (!crash_md) return 0;
    /* written as <dump>.part and given its name only when complete: a dump cut off by the 10 s limit (the box
       closed, the process ended) never looks like a finished one (Codex) */
    HANDLE f = CreateFileA(crash_part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    /* MINIDUMP_EXCEPTION_INFORMATION is packed to 4 (dbghelp.h) */
#pragma pack(push, 4)
    struct { DWORD tid; EXCEPTION_POINTERS *ep; BOOL client; } mei = { dump_job.tid, dump_job.ep, FALSE };
#pragma pack(pop)
    BOOL ok = crash_md(GetCurrentProcess(), GetCurrentProcessId(), f, 0 /* MiniDumpNormal */, &mei, NULL, NULL);
    CloseHandle(f);
    if (ok) ok = MoveFileExA(crash_part, crash_dump, MOVEFILE_REPLACE_EXISTING);
    if (!ok) DeleteFileA(crash_part);
    InterlockedExchange(&dump_job.ok, ok ? 1 : 0);
    return 0;
}
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep) {
    static volatile DWORD crash_tid;
    if (InterlockedExchange(&g_crashing, 1)) {
        /* the same thread faulting again inside its own report (the box's message loop, a broken heap): end now
           rather than hang; another thread crashing meanwhile waits for the first report (Claude review) */
        if (GetCurrentThreadId() == crash_tid) TerminateProcess(GetCurrentProcess(), ep->ExceptionRecord->ExceptionCode);
        Sleep(INFINITE);
    }
    crash_tid = GetCurrentThreadId();
    const EXCEPTION_RECORD *er = ep->ExceptionRecord;
    u64 off = (u64)(uintptr_t)er->ExceptionAddress - (u64)(uintptr_t)GetModuleHandleA(NULL);
    /* the text report first: the essentials, even if the dump step later hangs */
    HANDLE t = CreateFileA(crash_txt, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    SYSTEMTIME st; GetLocalTime(&st);
    int texted = crash_out(t, "Mat Hoffman's Pro BMX 2 crash report (made on this PC; nothing was sent)\r\n"
                              "version: %s\r\ntime: %04u-%02u-%02u %02u:%02u:%02u\r\n",
                           g_version[0] ? g_version : "developer build", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    texted &= crash_out(t, "CRASH: exception %08lx at %p (exe+%llx) on thread %lu, frame %llu, EE ra %08x\r\n",
              er->ExceptionCode, er->ExceptionAddress, (unsigned long long)off, GetCurrentThreadId(), (unsigned long long)g_frame, GW(31));
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        ULONG_PTR kind = er->ExceptionInformation[0];
        texted &= crash_out(t, "CRASH: %s address %p\r\n", kind == 0 ? "reading" : kind == 1 ? "writing" : "executing", (void *)er->ExceptionInformation[1]);
    }
    /* the module lookup and the small dump on a helper thread (as Microsoft advises: not from the crashed
       thread), at most 10 s. dbghelp was loaded from System32 at start-up (never one from the game folder). */
    dump_job.ep = ep; dump_job.tid = GetCurrentThreadId(); dump_job.addr = er->ExceptionAddress;
    snprintf(dump_job.mod, sizeof dump_job.mod, "?"); dump_job.off = 0;
    HANDLE th = CreateThread(NULL, 0, dump_thread, NULL, 0, NULL);
    DWORD wr = th ? WaitForSingleObject(th, 10000) : WAIT_FAILED;
    if (th) CloseHandle(th);
    if (dump_job.mod_done) texted &= crash_out(t, "CRASH: module %s+%llx\r\n", dump_job.mod, (unsigned long long)dump_job.off);
    int dumped = wr == WAIT_OBJECT_0 && dump_job.ok;
    texted &= crash_out(t, "CRASH: %s\r\n", dumped ? "minidump written" : wr == WAIT_TIMEOUT ? "minidump not finished within 10 s"
                                                                 : "no minidump could be written");
    texted = texted && t != INVALID_HANDLE_VALUE;   /* the essentials written whole: else no report (a full disk) */
    if (t != INVALID_HANDLE_VALUE) { CloseHandle(t); if (!texted) DeleteFileA(crash_txt); }
    /* the settings of the run, next to its log: plain file calls through a static buffer (no heap, no DLL) */
    int ini = 0;
    if (crash_ini[0]) {
        static char buf[64 << 10]; DWORD got = 0, w;
        HANDLE in = CreateFileA("mh2.ini", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (in != INVALID_HANDLE_VALUE) {
            HANDLE out = CreateFileA(crash_ini, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (out != INVALID_HANDLE_VALUE) {   /* to the end of the file, every read and write checked */
                ini = 1;
                for (;;) {
                    if (!ReadFile(in, buf, sizeof buf, &got, NULL)) { ini = 0; break; }
                    if (!got) break;
                    if (!WriteFile(out, buf, got, &w, NULL) || w != got) { ini = 0; break; }
                }
                CloseHandle(out);
                if (!ini) DeleteFileA(crash_ini);   /* no partial copy under the final name */
            }
            CloseHandle(in);
        }
        crash_log("CRASH: %s\r\n", ini ? "mh2.ini copied" : "mh2.ini not copied");
    }
    if (show_window) {
        static char msg[2400], files[1024];   /* static: the filter runs once; little stack after an overflow */
        const char *where = log_dir() ? log_dir_shown() : crash_dir;
        snprintf(files, sizeof files, "%s%s%s%s",
                 texted ? "  " : "", texted ? (strrchr(crash_txt, '\\') ? strrchr(crash_txt, '\\') + 1 : crash_txt) : "",
                 texted ? "\n" : "", "");
        int n = (int)strlen(files);
        if (dumped) n += snprintf(files + n, sizeof files - (size_t)n, "  %s\n", strrchr(crash_dump, '\\') ? strrchr(crash_dump, '\\') + 1 : crash_dump);
        if (log_dir()) n += snprintf(files + n, sizeof files - (size_t)n, "  %s.log\n", log_stem());
        else n += snprintf(files + n, sizeof files - (size_t)n, "  mh2.log\n");
        if (ini) snprintf(files + n, sizeof files - (size_t)n, "  %s-mh2.ini\n", log_stem());
        char at[MAX_PATH + 32];   /* where: the faulting module when known (a DLL), else the exe */
        if (dump_job.mod_done && strcmp(dump_job.mod, "?")) snprintf(at, sizeof at, "%s+%llx", dump_job.mod, (unsigned long long)dump_job.off);
        else snprintf(at, sizeof at, "exe+%llx", (unsigned long long)off);
        snprintf(msg, sizeof msg, "The game stopped because of an error (exception %08lx at %s).\n\n"
                 "A crash report was saved on this PC (nothing is sent anywhere), in\n%s\n\n%s\n"
                 "The files contain folder paths (your Windows user folder is written as %%USERPROFILE%% in the log)"
                 "%s. If you want to report the problem, open an issue on the project's GitHub page and attach "
                 "them; it is your choice.\n\n(Ctrl+C copies this message.)",
                 er->ExceptionCode, at, where, files,
                 dumped ? "; the .dmp file also holds pieces of the game's memory (its thread stacks)" : "");
        /* MB_TASKMODAL with no owner: this thread's windows (the game window, if it crashed there) are disabled;
           g_crashing keeps the EE thread from ending the game on a window close meanwhile */
        MessageBoxA(NULL, msg, "Mat Hoffman's Pro BMX 2: crash", MB_OK | MB_ICONERROR | MB_TASKMODAL | MB_SETFOREGROUND | MB_TOPMOST);
    }
    return EXCEPTION_EXECUTE_HANDLER;   /* end the process; the exit code is the exception code */
}
static void crash_install(void) {       /* in the game folder */
    crash_log_h = (HANDLE)(intptr_t)_get_osfhandle(_fileno(stderr));
    { HANDLE log_handle(void); crash_sess_h = log_handle(); }
    GetCurrentDirectoryA(sizeof crash_dir, crash_dir);
    if (log_dir()) {
        snprintf(crash_txt, sizeof crash_txt, "%s\\%s-crash.txt", log_dir(), log_stem());
        snprintf(crash_dump, sizeof crash_dump, "%s\\%s-crash.dmp", log_dir(), log_stem());
        snprintf(crash_ini, sizeof crash_ini, "%s\\%s-mh2.ini", log_dir(), log_stem());
    } else {
        snprintf(crash_txt, sizeof crash_txt, "%s\\mh2_crash.txt", crash_dir);
        snprintf(crash_dump, sizeof crash_dump, "%s\\mh2_crash.dmp", crash_dir);
    }
    snprintf(crash_part, sizeof crash_part, "%s.part", crash_dump);
    HMODULE dh = LoadLibraryExA("dbghelp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    crash_md = dh ? (minidump_fn)(void *)GetProcAddress(dh, "MiniDumpWriteDump") : NULL;
    ULONG room = 128 << 10; SetThreadStackGuarantee(&room);   /* so a stack overflow on this thread (the EE) can be reported */
    SetUnhandledExceptionFilter(crash_filter);
}
static long long crash_test = -1;       /* CRASH_TEST, read once at start-up */

ee_fn ee_lookup(u32 addr) {
    unsigned lo = 0, hi = ee_table_count;
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        if (ee_table[m].addr == addr) return ee_table[m].fn;
        if (ee_table[m].addr < addr) lo = m + 1; else hi = m;
    }
    return 0;
}

/* interp.c: with RECOMP_DISCOVER=1 a missing function is logged once and interpreted, so one run finds them all */
int interp_on(void);
int interp_plausible(u32 a);
void ee_interp(u32 pc);
static int discover(u32 addr) {
    static u32 seen[4096]; static unsigned nseen;
    addr &= 0x1fffffff;
    if (!interp_on() || !interp_plausible(addr)) return 0;
    unsigned k = 0;
    while (k < nseen && seen[k] != addr) k++;
    if (k == nseen) {
        if (nseen < sizeof seen / sizeof *seen) seen[nseen++] = addr;
        LOG("ee: interpreting missing function %08x (ra %08x)\n", addr, GW(31));
        FILE *m = fopen("missing_entries.txt", "a");
        if (m) { fprintf(m, "%08x\n", addr); fclose(m); }
    }
    ee_interp(addr);
    return 1;
}

void ee_call(u32 addr) {
    ee_fn f = ee_lookup(addr & 0x1fffffff);
    if (!f) {
        if (discover(addr)) return;
        LOG("ee: call to unknown address %08x (ra %08x)\n", addr, GW(31));
        missing_code(addr, "called");
    }
    f();
}

void call_guest(u32 addr) { ee_call(addr); }

void ee_bad(u32 pc, u32 w) { LOG("ee: bad instruction %08x at %08x\n", w, pc); exit(4); }
void ee_fallthrough(u32 pc) {
    if (discover(pc)) return;
    LOG("ee: fell off function into %08x\n", pc);
    missing_code(pc, "ran into");
}
void ee_break(u32 pc, u32 code) { LOG("ee: break %u at %08x\n", code, pc); }

static void load_elf(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { LOG("cannot open %s\n", path); exit(1); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) exit(1); fclose(f);
    u32 phoff; u16 phnum; memcpy(&phoff, d + 0x1c, 4); memcpy(&phnum, d + 0x2c, 2);
    for (int k = 0; k < phnum; k++) {
        u32 ph[8]; memcpy(ph, d + phoff + 32 * k, 32);
        if (ph[0] != 1) continue;
        memcpy(ee_ram + (ph[2] & 0x1ffffff), d + ph[1], ph[4]);
        memset(ee_ram + (ph[2] & 0x1ffffff) + ph[4], 0, ph[5] - ph[4]);
    }
    free(d);
}

#ifdef EE_WATCH
u32 ee_watch_lo = 0xffffffffu, ee_watch_hi;
static int watch_init;
void ee_watch_hit(u32 a, int n, u64 v) {
    static int hits;
    if (hits++ > 400) return;
#ifdef EE_TRACE
    extern u32 ee_trace_buf[1 << 22]; extern u32 ee_trace_pos;
    LOG("watch: frame %llu write%d %08x = %llx  (fn", (unsigned long long)g_frame, n * 8, a, (unsigned long long)v);
    for (int k = 1; k <= 10; k++) LOG(" %08x", ee_trace_buf[(ee_trace_pos - k) & 0x3fffff]);   /* most recent first */
    LOG(") a0 %08x a1 %08x a2 %08x s4 %08x ra %08x\n", GW(4), GW(5), GW(6), GW(20), GW(31));
#else
    LOG("watch: frame %llu write%d %08x = %llx  ra %08x\n", (unsigned long long)g_frame, n * 8, a, (unsigned long long)v, GW(31));
#endif
}
static void watch_setup(void) {
    const char *e = getenv("EE_WATCH");
    if (watch_init++ || !e) return;
    char *c; u32 lo = (u32)strtoul(e, &c, 16), len = *c == ':' ? (u32)strtoul(c + 1, 0, 16) : 8;
    ee_watch_lo = lo & 0x1ffffff; ee_watch_hi = ee_watch_lo + len;
    LOG("watch: EE stores to %08x..%08x\n", ee_watch_lo, ee_watch_hi);
}
#else
static void watch_setup(void) {}
#endif

#ifdef EE_TRACE
u32 ee_trace_buf[1 << 22]; u32 ee_trace_pos;
u32 ee_count_addr[8], ee_count_hits[8]; int ee_count_n;
static void count_init(void) __attribute__((constructor));
static void count_init(void) {
    const char *e = getenv("EE_COUNT");
    while (e && *e && ee_count_n < 8) { char *x; ee_count_addr[ee_count_n++] = (u32)strtoul(e, &x, 16); e = *x == ',' ? x + 1 : x; if (x == e && *e) break; }
}
static void trace_dump(void) {
    for (int i = 0; i < ee_count_n; i++) LOG("count: fn %08x entered %u times\n", ee_count_addr[i], ee_count_hits[i]);
    if (getenv("EE_COUNT")) return;     /* counting only: skip the 4M-line trace file */
    FILE *f = fopen("trace.txt", "w");
    if (!f) return;
    u32 n = ee_trace_pos < (1u << 22) ? ee_trace_pos : (1u << 22);
    for (u32 k = ee_trace_pos - n; k != ee_trace_pos; k++) fprintf(f, "%08x\n", ee_trace_buf[k & 0x3fffff]);
    fclose(f);
    LOG("trace: %u entries written to trace.txt\n", n);
}
#else
static void trace_dump(void) {}
#endif

/* entry hooks: tools/recomp_ee.py emits ee_hook(addr) at the start of the
 * functions in its HOOKS set, so the runtime can look at or adjust arguments.
 * A hooked function without a case below logs its arguments, which is the debug use: add the address to HOOKS
 * and regenerate. */
volatile int g_ws_active = -1;
int ws_active(void) { return g_ws_active < 0 ? g_cfg.widescreen : g_ws_active; }

/* Widescreen, Hor+ (docs/widescreen-plan.md). fn 1c5700, a camera's update, builds its projection each game frame
 * (fn 1ec5f0 -> the library perspective fn 36c230) into a stack matrix and copies it to cam+0x80 with the matrix
 * copy fn 109700(dst = cam+0x80, src), returning to 1c5780; the VU1 programs take the projection from there (VU1
 * quadwords 8-11: x 1.0, y 4/3 for the 640x448 screen). The hook scales the source's x (row 0, column 0) by 3/4
 * for 16:9 or 9/16 for 21:9 (64:27, the shape gs_gl.c view_size presents) before that copy, for cameras of the full 640x448 screen (fn 20d400 stores the screen's
 * edges at cam+0x328/0x32c: 2048 -+ 320, and cam+0x330/0x334: 2048 -+ 224, read back from memory):
 * the vertical view stays and the sides widen, and the picture is presented at that ratio (gs_gl.c view_size).
 * Other cameras (256x256 render targets) are left alone. The HUD and menus keep their shape (gs_gl.c hud_k), full-
 * screen movies are shown at 4:3 (gs.c, cdvd.c). With widescreen on, VU1 runs with the sky's flags are clipped (vu.c sky_clip). */
static int ws_cam_full(u32 cam) {
    fr x0, x1, y0, y1; x0.u = mr32(cam + 0x328); x1.u = mr32(cam + 0x32c); y0.u = mr32(cam + 0x330); y1.u = mr32(cam + 0x334);
    return x1.f - x0.f == 640.0f && y1.f - y0.f == 448.0f;
}
volatile int g_ws_drawn = -1;   /* the ratio the last full-screen projection was made with (gs_gl.c present) */

/* debug: tools/recomp_ee.py --bbtrace ADDR logs every basic block of a function */
void ee_bb(u32 a) {
    static long long from = -1, to; if (from < 0) { from = getenv("BB_FROM") ? atoll(getenv("BB_FROM")) : 0; to = getenv("BB_TO") ? atoll(getenv("BB_TO")) : (1ll << 62); }
    if ((long long)g_frame < from || (long long)g_frame > to) return;   /* BB_FROM / BB_TO=<frame>: trace only that range */
    LOG("bb %08x v0 %08x v1 %08x a0 %08x a1 %08x s0 %08x s1 %08x sp %08x\n", a, GW(2), GW(3), GW(4), GW(5), GW(16), GW(17), GW(29));
}

/* MH2_UNLOCK=1 (testing): fn 125040 reads global\famePoints.txt, the fame each
 * road trip city needs, into its object at +732..+760 (8 words). The hook
 * remembers the object (again at every call); check_frame_limit zeroes those
 * words while they still hold fame values (0/100/200/400, famePoints.txt), so
 * a freed and reused object is left alone. MH2_UNLOCK unset or 0: off. */
static u32 fame_obj;
static int unlock_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("MH2_UNLOCK"); on = e && *e && *e != '0'; } return on; }
/* Track IDs from the folder resolver at 0x1251f0. The stock Session
 * map has eight city slots. The test picker can select all disc tracks. */
static const struct { u8 id; const char *name; } test_tracks[] = {
    { 0, "Oklahoma City" }, { 1, "Chicago" }, { 2, "Los Angeles" },
    { 3, "Las Vegas" }, { 4, "New Orleans" }, { 5, "Portland" },
    { 6, "Boston" }, { 7, "Hawaii" }, { 8, "Daytona" },
    { 9, "San Francisco" }, { 10, "Austin" }, { 14, "Halfpipe" },
};

enum { TEST_TRACK_COUNT = sizeof(test_tracks) / sizeof(test_tracks[0]) };
static u32 test_level_page;
static int test_level_index;

int test_level_count(void) { return TEST_TRACK_COUNT; }
const char *test_level_name(int index) { return (unsigned)index < TEST_TRACK_COUNT ? test_tracks[index].name : ""; }
void menu_show_test_levels(int index);

static int guest_ram_object(u32 addr, u32 size) {
    return addr >= 0x00400000u && addr <= (32u << 20) - size && !(addr & 3);
}

static u32 session_game(void) {
    u32 root = mr32(0x003fa838);
    if (!guest_ram_object(root, 0x2d4)) return 0;
    u32 game = mr32(root + 0x2d0);
    if (!guest_ram_object(game, 0x2c0) || mr32(game + 4) != 2) return 0;
    u32 options = mr32(game + 0x2bc);
    /* Initialized options always enable Oklahoma City. */
    if (!guest_ram_object(options, 0xb2c) || mr32(options + 0xb0c) != 1)
        return 0;
    return game;
}

static void close_test_levels(void) {
    test_level_page = 0;
    menu_show_test_levels(-1);
}

static int test_level_input(u32 page) {
    if (page != test_level_page || !page || GW(5) || !session_game() ||
        mr32(page + 8) != 0x0043a230u || mr32(page + 0x3c8) != 1 || mr32(page + 0x1fd8) != 0)
        return 0;

    /* Controller action IDs are mapped by the game (fn 0x1cea80). */
    u32 root = mr32(0x003fa838);
    u32 pad = mr32(root + 4);
    if (!guest_ram_object(pad, 0xcc0)) return 0;
    u32 actions = mr32(pad + 0xcbc);
    if (!guest_ram_object(actions, 0x144)) return 0;
    u32 event = GW(6);
    if (event == (u32)-1) return 0;
    int step = 0;
    if (event == mr32(actions + 0x124)) step = -1;          /* left */
    else if (event == mr32(actions + 0x128)) step = 1;      /* right */
    else if (event == mr32(actions + 0x12c)) step = -2;     /* up */
    else if (event == mr32(actions + 0x130)) step = 2;      /* down */
    if (step) {
        test_level_index = (test_level_index + TEST_TRACK_COUNT + step) % TEST_TRACK_COUNT;
        menu_show_test_levels(test_level_index);
        GD(2) = 1;
        return 1;
    }
    if (event == mr32(actions + 0x124 + 5 * 4) ||
        event == mr32(actions + 0x124 + 6 * 4))
        close_test_levels();
    return 0;
}

static void select_test_level(u32 game) {
    /* Session map confirmation: the page's input handler (fn 0x2a6e90, ends
     * before 0x2a9bc0) writes a city ID and calls the game's folder resolver
     * here, from 11 places (two paths for some cities). Commit the picker ID
     * before the resolver derives any paths. Any resolver call while the picker
     * is up closes it, so a path this does not handle cannot leave it drawn
     * over the ride. */
    if (!test_level_page) return;
    u32 ra = GW(31);
    if (ra >= 0x002a6e90u && ra < 0x002a9bc0u && GW(17) == test_level_page &&
        game && game == session_game() && mr32(game + 0x48) < 8) {
        mw32(game + 0x48, test_tracks[test_level_index].id);
        LOG("test level: %s (ID %u)\n", test_tracks[test_level_index].name,
            (unsigned)test_tracks[test_level_index].id);
        /* IDs past the eight Session slots index the game's 8-entry result, fame and
           unlock tables out of range: nothing from this run may reach a save file */
        if (test_tracks[test_level_index].id >= 8) mc_lock("test level outside the game's eight Session slots");
    } else
        LOG("test level: picker closed, call from %08x not handled\n", ra);
    close_test_levels();
}

int ee_hook(u32 a) {
    if (a == 0x00109700u) {   /* matrix copy (dst, src); from a camera update (ra 1c5780, s0 = the camera): Hor+ */
        if (GW(31) == 0x001c5780u && ws_cam_full(GW(16))) {
            int w = ws_active();
            if (w) { fr x; x.u = mr32(GW(5)); x.f *= w == 2 ? 9.0f / 16.0f : 0.75f; mw32(GW(5), x.u); }
            g_ws_drawn = w;   /* the present shows this frame at its own ratio, also when paused */
            { void gs_hud_update(void); gs_hud_update(); }   /* and its HUD is squeezed to match (hud = center) */
        }
        return 0;
    }
    if (a == 0x002a4760u) {
        u32 page = GW(4);
        if (unlock_on() && session_game() && guest_ram_object(page, 0x2030) &&
            mr32(page + 8) == 0x0043a230u) {
            if (test_level_page != page) test_level_index = 0;
            test_level_page = page;
            menu_show_test_levels(test_level_index);
        }
        return 0;
    }
    if (a == 0x002a6e90u) return test_level_input(GW(4));
    if (a == 0x001251f0u) {
        select_test_level(GW(4));
        return 0;
    }
    if (a == 0x00125040u) {
        if (unlock_on()) { fame_obj = GW(4); LOG("unlock: fame table at %08x\n", fame_obj); }
        return 0;
    }
    LOG("hook %08x: a0 %08x a1 %08x a2 %08x a3 %08x ra %08x\n", a, GW(4), GW(5), GW(6), GW(7), GW(31));
    return 0;
}

static void on_exit_report(void) { trace_dump(); fflush(stdout); fflush(stderr); }

void check_frame_limit(void) {
    if (crash_test >= 0 && (long long)g_frame == crash_test) { LOG("CRASH_TEST: raising an access violation\n"); *(volatile int *)(uintptr_t)8 = 1; }
    if (fame_obj) {
        int fame = 1;
        for (int k = 0; k < 8; k++) { u32 w = mr32(fame_obj + 732 + 4 * k); if (w != 0 && w != 100 && w != 200 && w != 400) fame = 0; }
        /* not fame values (still loading, or the memory was reused): leave it */
        if (fame) for (int k = 0; k < 8; k++) mw32(fame_obj + 732 + 4 * k, 0);
    }
    if (max_frames && g_frame >= max_frames) {
        extern void kernel_dump(void);
        LOG("frame limit reached\n"); kernel_dump(); ipu_stats();
        if (getenv("EE_DUMP")) { FILE *f = fopen(getenv("EE_DUMP"), "wb"); if (f) { fwrite(ee_ram, 1, 32 << 20, f); fclose(f); } }
        gst_sync(); gst_stats();
        { void gsgl_stats(void), vif_stats(void), vu_stats(void); gsgl_stats(); vif_stats(); vu_stats(); spu2_stats(); { void sif_stats(void); sif_stats(); } }
        { extern u64 n_poll_skips, n_poll_skipped_cycles;
          LOG("hw: %llu poll loops skipped ahead, %.1f s of emulated time\n", (unsigned long long)n_poll_skips, n_poll_skipped_cycles / 294912000.0); }
        exit(0);
    }
}

char g_version[33];                     /* MH2_VERSION, or "" (gs_gl.c puts it in the window title) */
int main(int argc, char **argv) {
    setvbuf(stderr, NULL, _IONBF, 0);
    log_open();                             /* before anything is logged */
    {   /* MH2_VERSION (start-up only): the project version the exe was built from (the launchers), for bug reports. Printable
           ASCII only, 32 characters at most; without it the build is a developer's own */
        const char *v = getenv("MH2_VERSION"); int n = 0;
        for (; v && v[n] && n < (int)sizeof g_version - 1; n++) {
            if (v[n] < 0x20 || v[n] > 0x7e) { n = 0; break; }
            g_version[n] = v[n];
        }
        if (v && v[n]) n = 0;               /* longer than 32: ignored, not cut (Claude review) */
        g_version[n] = 0;
        LOG("Mat Hoffman's Pro BMX 2 recomp, %s\n", g_version[0] ? g_version : "developer build (no usable MH2_VERSION)");
    }
    const char *disc = ".";
    int gs_scale = 2, scale_given = 0;
    int log_level_cli = -1;   /* --log-level normal|verbose */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--log-sys") && i + 1 < argc) g_log_sys = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--log-io")) g_log_io = 1;
        else if (!strcmp(argv[i], "--log-ipu")) { extern int g_log_ipu; g_log_ipu = 1; }
        else if (!strcmp(argv[i], "--no-movies")) { extern int g_no_movies; g_no_movies = 1; }
        else if (!strcmp(argv[i], "--log-iop")) { extern int g_log_iop; g_log_iop = 1; }
        else if (!strcmp(argv[i], "--turbo")) { g_turbo = 1; extern int g_turbo_cli; g_turbo_cli = 1; }
        else if (!strcmp(argv[i], "--no-audio")) g_no_audio = 1;
        else if (!strcmp(argv[i], "--log-mc")) { extern int g_log_mc; g_log_mc = 1; }
        else if (!strcmp(argv[i], "--log-frames")) { extern int g_log_frames; g_log_frames = 2; }   /* 2: every present too */
        else if (!strcmp(argv[i], "--log-level")) {   /* normal | verbose: wins over mh2.ini log_level */
            if (i + 1 < argc && (!strcmp(argv[i + 1], "normal") || !strcmp(argv[i + 1], "verbose"))) log_level_cli = !strcmp(argv[++i], "verbose");
            else { LOG("--log-level needs normal or verbose\n"); return 2; }
        }
        else if (!strcmp(argv[i], "--log-spu") && i + 1 < argc) g_log_spu = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--log-pad")) { extern int g_log_pad; g_log_pad = 1; }
        else if (!strcmp(argv[i], "--no-window")) show_window = 0;
        else if (!strcmp(argv[i], "--scale") && i + 1 < argc) {   /* 1..8 or match */
            i++; gs_scale = !strcmp(argv[i], "match") ? SCALE_MATCH : atoi(argv[i]); scale_given = 1;
        }
        else if (!strcmp(argv[i], "--image") && i + 1 < argc) {
            /* made absolute now: the disc folder below becomes the current directory */
            /* UTF-8 (utf8.manifest) takes up to 3 bytes a letter: room for that; a name still too long fails here,
               not later with a cut path */
            static char full[4 * MAX_PATH]; extern const char *g_disc_image;
            DWORD n = GetFullPathNameA(argv[++i], sizeof full, full, NULL);
            if (n == 0 || n >= sizeof full) { LOG("disc image path too long: %s\n", argv[i]); return 1; }
            g_disc_image = full;
        }
        else if (!strcmp(argv[i], "--log-vif") && i + 1 < argc) { extern int g_log_vif; g_log_vif = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--log-gs") && i + 1 < argc) { extern int g_log_gs; g_log_gs = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = strtoull(argv[++i], 0, 10);
        else disc = argv[i];
    }
    atexit(on_exit_report);
    { const char *ro = getenv("MC_READONLY"); if (ro && *ro && *ro != '0') mc_lock("MC_READONLY is set"); }   /* start-up only: test switch for the card write protection */
    { void prof_init(void); prof_init(); }
    watch_setup();
    if (!SetCurrentDirectoryA(disc)) { LOG("cannot enter disc folder %s\n", disc); return 1; }
    crash_install();
    { void gsgl_watch_program(void); gsgl_watch_program(); }   /* MH2_WATCH_PID: close when the launcher's program ends */
    { const char *ct = getenv("CRASH_TEST"); if (ct && *ct) crash_test = atoll(ct); }
    if (!mc_claim()) {
        LOG("another copy of the game is running from this folder\n");
        if (show_window) MessageBoxA(NULL, "The game is already running from this folder. Close that one first.", "Mat Hoffman's Pro BMX 2", MB_OK | MB_ICONINFORMATION);
        return 8;
    }
    config_load("mh2.ini");
    {   /* log level (BMX 2's): verbose adds the memory-card calls, pad changes and the frame-timing lines over their
         * thresholds (slow frames, pace and present gaps) a bug report needs; --log-frames (2) also logs every
         * present. Normal leaves the --log-* switches as given. */
        int verbose = log_level_cli >= 0 ? log_level_cli : g_cfg.log_verbose;
        if (verbose) {
            extern int g_log_mc, g_log_pad, g_log_frames;
            g_log_mc = g_log_pad = 1;
            if (g_log_frames < 1) g_log_frames = 1;
        }
        LOG("log: level %s\n", verbose ? "verbose" : "normal");
    }
    if (g_cfg.scale && !scale_given) gs_scale = g_cfg.scale;
    if (!g_cfg.frame_limit) g_turbo = 1;
    hw_init();
    { void ipu_init(void); ipu_init(); }
    { void gs_init(int, int); gs_init(show_window, gs_scale); }
    gst_init();
    spu2_init();
    load_elf(elf_name);
    sif_init();
    kernel_init();
    ee.fcr31 = 0x01000001;
    GD(29) = 0x01f00000;
    LOG("boot: entry %08x, %u functions\n", ee_entry, ee_table_count);
    ee_call(ee_entry);
    LOG("boot: entry returned\n");
    return 0;
}

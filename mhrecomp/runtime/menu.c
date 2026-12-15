/* In-game menu: Esc (keyboard) or Select+Start (gamepad; Back+Start on an Xbox pad) pauses the game and
 * shows settings and Exit over the picture.
 *
 * The menu runs on the EE thread at a vblank (menu_vsync, from kernel.c): the
 * game does not run while it is open. Each pass presents the last frame again
 * with the overlay (gs_present_again); the GS stage (or the EE thread without
 * the graphics thread) draws it from menu_render(), a bitmap drawn with GDI.
 * Settings apply at once; the ones changed here are written to mh2.ini when
 * the menu closes (config_save). Keys come from the window (menu_on_key, in
 * the window procedure on this thread), pad buttons are polled. Pad buttons are named as on a PlayStation
 * pad (Cross, Circle, Select) whatever pad is attached; keys keep their key names. */
#include "rt.h"
#include "config.h"
#include <windows.h>
#include <stdlib.h>

/* other files */
void gsgl_pump(void);
int gsgl_has_focus(void);
int gsgl_window_shown(void);
int gsgl_is_fullscreen(void);
void gsgl_set_fullscreen(int on);
void gsgl_recheck_vsync(void);
void gsgl_request_scale(int s);
int gsgl_scale(void);
int gsgl_scale_match(void);
int gsgl_scale_max(void);
void gs_present_again(void);
int pad_menu_buttons(void);
int pad_menu_buttons4(int b4[4]);    /* per controller slot, for chords */
unsigned plat_sdlpad_gen(DWORD idx);   /* sdlpad_win.c: changes when another pad is opened in the slot */
void pad_rumble_stop(void);
int config_save(const char *const *keys, const char *const *vals, int n);
int ws_active(void);
extern int g_pace_restart;
extern int g_spu_volume;
int g_turbo_cli;                   /* --turbo (scripted runs): no menu; frame_limit = 0 keeps it */

volatile int g_menu_open;          /* spu2.c: no underrun counting while paused */
volatile int g_menu_visible;       /* gs_gl.c: draw the overlay */
static volatile int open_request;

/* ---- items ---------------------------------------------------------------------- */
enum { IT_RESUME, IT_HDR_DISPLAY, IT_WIDE, IT_HUD, IT_ASPECT, IT_FILTER, IT_FULL, IT_VSYNC, IT_SCALE, IT_MONITOR,
       IT_HDR_SOUND, IT_VOLUME, IT_HDR_CONTROLS, IT_PAD, IT_RUMBLE, IT_DEADZONE, IT_PAD2, IT_HDR_GAME, IT_INTRO, IT_UNDO, IT_RESET, IT_LOGS, IT_COPYLOG, IT_ABOUT, IT_EXIT, IT_N };
static const char *const label[IT_N] = {
    "Resume", "Display", "Widescreen", "HUD and menus", "Picture shape", "Filter", "Fullscreen", "Vsync", "3D resolution", "Monitor",
    "Sound", "Volume", "Controls", "Gamepad", "Vibration", "Stick dead zone", "Player 2 pad", "Game", "Intro movies", "Undo changes", "Reset to defaults", "Open log folder", "Copy log", "About", "Exit game",
};
static int is_header(int i) { return i == IT_HDR_DISPLAY || i == IT_HDR_SOUND || i == IT_HDR_CONTROLS || i == IT_HDR_GAME; }
static const char *const ini_key[IT_N] = {
    [IT_WIDE] = "widescreen", [IT_HUD] = "hud", [IT_ASPECT] = "aspect", [IT_FILTER] = "filter", [IT_FULL] = "fullscreen",
    [IT_VSYNC] = "vsync", [IT_SCALE] = "scale", [IT_VOLUME] = "volume", [IT_PAD] = "gamepad",
    [IT_RUMBLE] = "rumble", [IT_DEADZONE] = "deadzone", [IT_PAD2] = "pad2", [IT_INTRO] = "skip_intro",
    [IT_MONITOR] = "monitor",
};
/* Monitor row (gs_gl.c: the monitors found at start-up; config.c monitor_choose; BMX 2's): Auto, Primary, then
   each monitor by its own name; the window moves there at the next start */
int gsgl_monitor_count(void); const char *gsgl_monitor_name(int i);
static char monitor_start[64]; static int monitor_start_set;   /* mh2.ini monitor when the game started */
static char monitor_opened[64];                                /* the same when the menu opened (Undo changes) */
static const char *row_label(int i) {
    if (i == IT_MONITOR && monitor_start_set && strcmp(monitor_start, g_cfg.monitor)) return "Monitor (next start)";
    return label[i];
}
static int monitor_index(void) {   /* 0 Auto, 1 Primary, 2 + n a monitor by its full name; -1 other text */
    if (!g_cfg.monitor[0]) return 0;
    if (!_stricmp(g_cfg.monitor, "primary")) return 1;
    for (int k = 0; k < gsgl_monitor_count(); k++) if (!strcmp(g_cfg.monitor, gsgl_monitor_name(k))) return 2 + k;
    return -1;
}

static int sel = IT_RESUME, exit_armed, reset_armed, logs_opened, dirty[IT_N];
static int about_open;         /* the About page is shown instead of the rows (Enter/Cross or Esc/Circle closes it) */
/* the About page: the version, this program's licence and the third-party parts (mhrecomp/THIRD_PARTY_LICENSES.md) */
static const char *const about[] = {
    "Mat Hoffman's Pro BMX 2, static recompilation",
    NULL,                                  /* the version line (menu_render) */
    "",
    "This program's own code: MIT licence, (c) 2026 ADHD-TISM.",
    "No game data is shipped; the game's code is built from your disc.",
    "",
    "Third-party code:",
    "SDL 3 (SDL3.dll, gamepads): zlib licence, (c) Sam Lantinga",
    "AMD FidelityFX Super Resolution 1 (filter): MIT, (c) 2021 AMD",
    "mingw-w64 runtime: ZPL 2.1 (parts public domain)",
    "LLVM compiler-rt: Apache 2.0 with LLVM Exceptions",
    "",
    "Licences and their texts: mhrecomp\\THIRD_PARTY_LICENSES.md",
    "in the game's install folder (next to the game folder).",
};
static int copylog_state;      /* Copy log row: 0 not used yet, 1 copied, -1 no log file, -2 could not copy, -3 empty */
int gsgl_clipboard_set(const char *utf8);
/* Copy log: the end of this run's own log (log.c: <log folder>\<stem>.log, which no other run writes), 1 MB at most
   from a line start, onto the clipboard for a bug report (BMX 2's rule). The user's profile folder is already
   written as %USERPROFILE% there; other folders (the game's, the disc image's) stay as they are. */
static int copy_log(void) {
    if (!log_dir()) return -1;
    char p[3 * MAX_PATH + 128]; snprintf(p, sizeof p, "%s\\%s.log", log_dir(), log_stem());
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER sz; const LONGLONG cap = 1LL << 20;
    if (!GetFileSizeEx(h, &sz)) { CloseHandle(h); return -2; }
    int cut = sz.QuadPart > cap;
    LONGLONG from = cut ? sz.QuadPart - cap - 1 : 0;   /* one byte more: is the cut at a line start? */
    DWORD want = (DWORD)(sz.QuadPart - from), got = 0;
    char *buf = malloc((size_t)want + 1);
    LARGE_INTEGER at; at.QuadPart = from;
    int ok = buf && SetFilePointerEx(h, at, NULL, FILE_BEGIN) && ReadFile(h, buf, want, &got, NULL);
    CloseHandle(h);
    if (!ok || (cut && got == 0)) { free(buf); return -2; }   /* nothing put on the clipboard */
    for (DWORD k = 0; k < got; k++) if (!buf[k]) buf[k] = ' ';   /* a NUL would end the text early */
    buf[got] = 0;
    char *s = buf;
    if (cut) {   /* start at a whole line: right after the cut if it is a line start, else after the next newline */
        s = buf + 1;
        if (got && buf[0] != '\n') {
            char *nl = strchr(s, '\n');
            if (nl) s = nl + 1;
            else while (*s && ((unsigned char)*s & 0xc0) == 0x80) s++;   /* one long line: not mid-character */
        }
    }
    if (!*s) { free(buf); return -3; }                 /* nothing to copy: the clipboard is left as it is (Codex) */
    ok = gsgl_clipboard_set(s);
    LOG("menu: log %s (%u bytes)\n", ok ? "copied to the clipboard" : "could not be copied", (unsigned)strlen(s));
    free(buf);
    return ok ? 1 : -2;
}

/* Undo changes / Reset to defaults: each setting as one number, read and set the way change() does */
static int get_val(int i) {
    switch (i) {
    case IT_WIDE: return g_cfg.widescreen;
    case IT_HUD: return g_cfg.hud_stretch;
    case IT_ASPECT: return g_cfg.stretch;
    case IT_FILTER: return g_cfg.filter;
    case IT_FULL: return gsgl_is_fullscreen();
    case IT_VSYNC: return g_cfg.vsync;
    case IT_SCALE: { int gsgl_scale_requested(void); return gsgl_scale_match() ? SCALE_MATCH : gsgl_scale_requested(); }   /* the request, as saved */
    case IT_MONITOR: return monitor_index();   /* -1: other text, restored from monitor_opened by set_val */
    case IT_VOLUME: return g_spu_volume;
    case IT_PAD: return g_cfg.gamepad;
    case IT_RUMBLE: return g_cfg.rumble;
    case IT_DEADZONE: return g_cfg.deadzone;
    case IT_PAD2: return g_cfg.pad2;
    case IT_INTRO: return g_cfg.skip_intro;
    }
    return 0;
}
static void set_val(int i, int v) {
    switch (i) {
    case IT_WIDE: g_cfg.widescreen = v; break;
    case IT_HUD: g_cfg.hud_stretch = v; break;
    case IT_ASPECT: g_cfg.stretch = v; break;
    case IT_FILTER: g_cfg.filter = v; break;
    case IT_FULL: gsgl_set_fullscreen(v); break;
    case IT_VSYNC: g_cfg.vsync = v; gsgl_recheck_vsync(); break;
    case IT_SCALE: gsgl_request_scale(v); break;
    case IT_MONITOR:
        if (v == 0) g_cfg.monitor[0] = 0;
        else if (v == 1) snprintf(g_cfg.monitor, sizeof g_cfg.monitor, "primary");
        else if (v >= 2) snprintf(g_cfg.monitor, sizeof g_cfg.monitor, "%s", gsgl_monitor_name(v - 2));
        else snprintf(g_cfg.monitor, sizeof g_cfg.monitor, "%s", monitor_opened);   /* Undo of a hand-written name */
        break;
    case IT_VOLUME: g_spu_volume = v; break;
    case IT_PAD: g_cfg.gamepad = v; break;
    case IT_RUMBLE: g_cfg.rumble = v; break;
    case IT_DEADZONE: g_cfg.deadzone = v; break;
    case IT_PAD2: g_cfg.pad2 = v; break;
    case IT_INTRO: g_cfg.skip_intro = v; break;
    }
}
static int settable(int i) { return ini_key[i] != 0; }
/* the defaults a new mh2.ini has (launcher/game.json ini_defaults); 3D resolution 2x */
static int default_val(int i) {
    switch (i) {
    case IT_FILTER: return FILTER_SMOOTH;
    case IT_SCALE: return 2;
    case IT_MONITOR: return 0;   /* auto */
    case IT_VSYNC: case IT_PAD: case IT_RUMBLE: case IT_PAD2: return 1;
    case IT_VOLUME: return 100;
    case IT_INTRO: return SKIP_AFTER_FIRST;
    case IT_DEADZONE: return -1;   /* default */
    }
    return 0;   /* widescreen off, HUD centred, picture shape 4:3, fullscreen off */
}
static int opened_val[IT_N];   /* each setting when the menu opened (Undo changes) */

static void value_text(int i, char *out, size_t n) {
    out[0] = 0;
    switch (i) {
    case IT_WIDE: snprintf(out, n, "%s", g_cfg.widescreen == 2 ? "21:9" : g_cfg.widescreen ? "16:9" : "Off (4:3)"); break;
    case IT_HUD: snprintf(out, n, "%s", g_cfg.hud_stretch ? "Stretch" : "Keep shape"); break;
    case IT_ASPECT: snprintf(out, n, "%s", g_cfg.stretch ? "Stretch to window" : "Keep shape"); break;
    case IT_FILTER: { static const char *const t[FILTER_N] = { "Sharp pixels", "Smooth", "Bilinear", "Sharp bilinear", "FSR 1" };
                      snprintf(out, n, "%s", t[g_cfg.filter]); break; }
    case IT_FULL: snprintf(out, n, "%s", gsgl_is_fullscreen() ? "On" : "Off"); break;
    case IT_MONITOR: { int m = monitor_index();
        const char *s = m == 0 ? "Auto" : m == 1 ? "Primary" : g_cfg.monitor;   /* -1: the text in mh2.ini */
        size_t len = strlen(s);
        if (len <= 17) { snprintf(out, n, "%s", s); break; }               /* the value column holds about 17 */
        const char *hash = m >= 2 ? strrchr(s, '#') : NULL;                /* "Name#2": the #2 stays visible */
        size_t keep = hash && strlen(hash) <= 3 ? 14 - strlen(hash) : 14;
        while (keep > 0 && ((unsigned char)s[keep] & 0xc0) == 0x80) keep--;   /* not inside a UTF-8 character */
        snprintf(out, n, "%.*s...%s", (int)keep, s, hash && strlen(hash) <= 3 ? hash : ""); break; }
    case IT_VSYNC: snprintf(out, n, "%s", g_cfg.vsync ? "On" : "Off"); break;
    case IT_SCALE:
        if (gsgl_scale_match()) snprintf(out, n, "Match window (%dx)", gsgl_scale());
        else snprintf(out, n, "%dx%s", gsgl_scale(), gsgl_scale() == 1 ? " (PS2)" : "");
        break;
    case IT_VOLUME: snprintf(out, n, "%d%%", g_spu_volume); break;
    case IT_PAD: snprintf(out, n, "%s", g_cfg.gamepad ? "On" : "Off"); break;
    case IT_RUMBLE: snprintf(out, n, "%s", g_cfg.rumble ? "On" : "Off"); break;
    case IT_DEADZONE: if (g_cfg.deadzone < 0) snprintf(out, n, "Default (about 25%%)"); else snprintf(out, n, "%d%%", g_cfg.deadzone); break;
    case IT_PAD2: snprintf(out, n, "%s", g_cfg.pad2 == 0 ? "Off" : g_cfg.pad2 == 2 ? "First gamepad" : "Second gamepad"); break;
    case IT_INTRO: snprintf(out, n, "%s", g_cfg.skip_intro == SKIP_ALWAYS ? "Always skip" :
                            g_cfg.skip_intro == SKIP_NEVER ? "Always play" : "Skip after first start"); break;
    case IT_RESET: snprintf(out, n, "%s", reset_armed ? "Press again to reset" : ""); break;
    case IT_LOGS: snprintf(out, n, "%s", !log_dir() ? "No log folder" : logs_opened ? "Opened (Alt+Tab to it)" : ""); break;
    case IT_COPYLOG: snprintf(out, n, "%s", copylog_state == 1 ? "Copied (Ctrl+V)" : copylog_state == -1 ? "No log file found" :
                              copylog_state == -2 ? "Could not copy" : copylog_state == -3 ? "The log is empty" : ""); break;
    case IT_EXIT: snprintf(out, n, "%s", exit_armed ? "Press again to exit" : ""); break;
    }
}

/* the ini value of a setting, as the launcher writes it */
static void ini_value(int i, char *out, size_t n) {
    switch (i) {
    case IT_HUD: snprintf(out, n, "%s", g_cfg.hud_stretch ? "stretch" : "center"); break;
    case IT_ASPECT: snprintf(out, n, "%s", g_cfg.stretch ? "stretch" : "4:3"); break;
    case IT_FILTER: snprintf(out, n, "%s", cfg_filter_name[g_cfg.filter]); break;
    case IT_FULL: snprintf(out, n, "%d", gsgl_is_fullscreen()); break;
    case IT_MONITOR: snprintf(out, n, "%s", g_cfg.monitor[0] ? g_cfg.monitor : "auto"); break;
    case IT_SCALE: { int gsgl_scale_requested(void);   /* the request, not the GPU-limited scale */
        if (gsgl_scale_match()) snprintf(out, n, "match"); else snprintf(out, n, "%d", gsgl_scale_requested()); break; }
    case IT_VOLUME: snprintf(out, n, "%d", g_spu_volume); break;
    case IT_PAD2: snprintf(out, n, "%s", g_cfg.pad2 == 0 ? "off" : g_cfg.pad2 == 2 ? "gamepad1" : "gamepad2"); break;
    case IT_DEADZONE: if (g_cfg.deadzone < 0) snprintf(out, n, "default"); else snprintf(out, n, "%d", g_cfg.deadzone); break;
    case IT_INTRO: snprintf(out, n, "%s", g_cfg.skip_intro == SKIP_ALWAYS ? "always" : g_cfg.skip_intro == SKIP_NEVER ? "never" : "after_first"); break;
    case IT_WIDE: snprintf(out, n, "%s", g_cfg.widescreen == 2 ? "21:9" : g_cfg.widescreen ? "1" : "0"); break;
    default: snprintf(out, n, "%d", i == IT_WIDE ? g_cfg.widescreen : i == IT_VSYNC ? g_cfg.vsync :
                      i == IT_PAD ? g_cfg.gamepad : g_cfg.rumble); break;
    }
}

/* left / right on item i (dir -1 / +1) */
static void change(int i, int dir) {
    switch (i) {
    case IT_WIDE: g_cfg.widescreen = (g_cfg.widescreen + (dir > 0 ? 1 : 2)) % 3; break;   /* off, 16:9, 21:9 */
    case IT_HUD: g_cfg.hud_stretch = !g_cfg.hud_stretch; break;
    case IT_ASPECT: g_cfg.stretch = !g_cfg.stretch; break;
    case IT_FILTER: {   /* Smooth, Bilinear, Sharp bilinear, FSR 1, Sharp pixels, and round again */
        static const int order[FILTER_N] = { FILTER_SMOOTH, FILTER_BILINEAR, FILTER_SHARP, FILTER_FSR, FILTER_NEAREST };
        int k = 0; while (k < FILTER_N - 1 && order[k] != g_cfg.filter) k++;
        g_cfg.filter = order[(k + (dir > 0 ? 1 : FILTER_N - 1)) % FILTER_N];
        break;
    }
    case IT_FULL: gsgl_set_fullscreen(!gsgl_is_fullscreen()); break;
    case IT_VSYNC: g_cfg.vsync = !g_cfg.vsync; gsgl_recheck_vsync(); break;
    case IT_MONITOR: {   /* Auto, Primary, each monitor; text mh2.ini had that names none of them starts at Auto */
        int count = 2 + gsgl_monitor_count(), m = monitor_index();
        m = m < 0 ? (dir > 0 ? 0 : count - 1) : (m + dir + count) % count;
        set_val(IT_MONITOR, m);
        break;
    }
    case IT_SCALE: {   /* 1x .. the GPU's largest, then "match window", then round again */
        int m = gsgl_scale_max(), s = (gsgl_scale_match() ? m + 1 : gsgl_scale()) + dir;
        if (s < 1) s = m + 1;
        if (s > m + 1) s = 1;
        gsgl_request_scale(s > m ? SCALE_MATCH : s);
        break;
    }
    case IT_VOLUME: { int v = g_spu_volume + dir * 10; if (v < 0) v = 0; if (v > 100) v = 100;
                      if (v == g_spu_volume) return; g_spu_volume = v; break; }
    case IT_PAD: g_cfg.gamepad = !g_cfg.gamepad; break;
    case IT_RUMBLE: g_cfg.rumble = !g_cfg.rumble; break;
    case IT_DEADZONE: {   /* Default, then 5 to 40 in steps of 5, and round again (WRC's steps) */
        /* a hand-set value between stops (7, 45): the next stop in the direction pressed, none skipped */
        int d = g_cfg.deadzone, k = d < 0 ? 0 : dir > 0 ? d / 5 : (d + 4) / 5;
        if (k > 8) k = dir > 0 ? 8 : 9;   /* above 40: right wraps to Default, left gives 40 */
        k = (k + (dir > 0 ? 1 : 8)) % 9;
        g_cfg.deadzone = k ? k * 5 : -1; break; }
    case IT_PAD2: g_cfg.pad2 = (g_cfg.pad2 + (dir > 0 ? 1 : 2)) % 3; break;
    case IT_INTRO: {   /* Skip after first start, Always skip, Always play */
        static const int order[3] = { SKIP_AFTER_FIRST, SKIP_ALWAYS, SKIP_NEVER };
        int k = 0; while (k < 2 && order[k] != g_cfg.skip_intro) k++;
        g_cfg.skip_intro = order[(k + (dir > 0 ? 1 : 2)) % 3];
        break;
    }
    default: return;
    }
    dirty[i] = 1;
}

/* ---- the picture: GDI into a 32-bit bitmap ------------------------------------------- */
static SRWLOCK lock = SRWLOCK_INIT;
static volatile LONG version = 1;
static void touched(void) { InterlockedIncrement(&version); }
/* The EE publishes the selection. Only the presenting thread draws it. */
static volatile LONG test_level_index = -1;
extern int test_level_count(void);
extern const char *test_level_name(int index);

void menu_show_test_levels(int index) {
    if (InterlockedExchange(&test_level_index, index) != index) touched();
}

int menu_test_levels_visible(void) {
    return InterlockedCompareExchange(&test_level_index, 0, 0) >= 0;
}

int menu_version(void) {
    return g_menu_visible ? (int)version : -(int)version;
}

#define MW 720
#define ROW 44
static int menu_h(void) { return 96 + IT_N * ROW + 64; }
void menu_size(int *w, int *h) { *w = MW; *h = menu_h(); }

/* rows / values copied under the lock: the renderer may run on the GS stage */
static struct { int sel, about; char val[IT_N][48]; char lab[IT_N][32]; } snap;
static void snapshot(void) {
    char val[IT_N][48] = { { 0 } }, lab[IT_N][32] = { { 0 } };   /* zeroed past each string: compared whole below */
    for (int i = 0; i < IT_N; i++) { value_text(i, val[i], sizeof val[i]); snprintf(lab[i], sizeof lab[i], "%s", row_label(i)); }
    AcquireSRWLockExclusive(&lock);
    int same = snap.sel == sel && snap.about == about_open && !memcmp(snap.val, val, sizeof val) && !memcmp(snap.lab, lab, sizeof lab);
    snap.sel = sel; snap.about = about_open; memcpy(snap.val, val, sizeof val); memcpy(snap.lab, lab, sizeof lab);
    ReleaseSRWLockExclusive(&lock);
    if (!same) touched();   /* the presenting thread draws and uploads it again */
}

/* pix: MW x menu_h() pixels, top row first, RGBA in memory order (alpha set) */
void menu_render(u32 *pix) {
    static HDC mdc; static HBITMAP bmp; static u32 *bits; static HFONT f_big, f_norm, f_bold, f_small;
    int w = MW, h = menu_h();
    if (!mdc) {
        mdc = CreateCompatibleDC(NULL);
        BITMAPINFO bi = { 0 };
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        bmp = CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        SelectObject(mdc, bmp);
        f_big = CreateFontA(-40, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        f_norm = CreateFontA(-26, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        f_bold = CreateFontA(-22, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        f_small = CreateFontA(-20, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    }
    if (!bits) { memset(pix, 0, (size_t)w * h * 4); return; }
    AcquireSRWLockShared(&lock);
    int s = snap.sel, about_page = snap.about; char val[IT_N][48], lab[IT_N][32];
    memcpy(val, snap.val, sizeof val); memcpy(lab, snap.lab, sizeof lab);
    ReleaseSRWLockShared(&lock);

    int test_level = g_menu_visible ? -1 : InterlockedCompareExchange(&test_level_index, 0, 0);
    RECT all = { 0, 0, w, h };
    if (test_level >= 0) {
        int panel_h = 104 + ((test_level_count() + 1) / 2) * ROW + 64;
        all.top = (h - panel_h) / 2;
        all.bottom = all.top + panel_h;
    }
    HBRUSH bg = CreateSolidBrush(RGB(18, 20, 26)), hi = CreateSolidBrush(RGB(40, 92, 170));
    FillRect(mdc, &all, bg);
    SetBkMode(mdc, TRANSPARENT);
    SelectObject(mdc, f_big); SetTextColor(mdc, RGB(255, 255, 255));
    RECT t = { 32, all.top + 24, w - 32, all.top + 80 };
    if (test_level >= 0) {
        DrawTextA(mdc, "Session test levels", -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mdc, f_norm);
        for (int i = 0; i < test_level_count(); i++) {
            int x = 24 + (i % 2) * (w / 2);
            int y = all.top + 104 + (i / 2) * ROW;
            RECT r = { x, y, x + w / 2 - 48, y + ROW - 4 };
            if (i == test_level) FillRect(mdc, &r, hi);
            r.left += 16;
            DrawTextA(mdc, test_level_name(i), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(mdc, f_small);
        RECT fr = { 32, all.bottom - 56, w - 32, all.bottom - 16 };
        DrawTextA(mdc, "D-pad: choose    Cross: ride    Triangle: back", -1, &fr,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else if (about_page) {
        DrawTextA(mdc, "About", -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        extern char g_version[33];
        char ver[80]; snprintf(ver, sizeof ver, "Version: %s", g_version[0] ? g_version : "developer build");
        SelectObject(mdc, f_small);
        for (int i = 0; i < (int)(sizeof about / sizeof about[0]); i++) {
            int y = 104 + i * 36;
            RECT r = { 32, y, w - 32, y + 32 };
            const char *line = about[i] ? about[i] : ver;
            SetTextColor(mdc, !strcmp(line, "Third-party code:") ? RGB(120, 170, 235) : RGB(235, 235, 235));
            DrawTextA(mdc, line, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);   /* an & in a version stays */
        }
        SetTextColor(mdc, RGB(150, 155, 165));
        RECT fr = { 16, h - 56, w - 16, h - 16 };
        DrawTextA(mdc, "Enter/Cross or Esc/Circle: back", -1, &fr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        DrawTextA(mdc, "Paused", -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        for (int i = 0; i < IT_N; i++) {
            int y = 96 + i * ROW;
            RECT r = { 20, y, w - 20, y + ROW - 4 };
            if (is_header(i)) {
                SelectObject(mdc, f_bold); SetTextColor(mdc, RGB(120, 170, 235));
                RECT hr = { 32, y + 10, w - 32, y + ROW };
                DrawTextA(mdc, label[i], -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                continue;
            }
            if (i == s) FillRect(mdc, &r, hi);
            SelectObject(mdc, f_norm);
            SetTextColor(mdc, i == IT_EXIT ? RGB(255, 140, 130) : RGB(235, 235, 235));
            RECT lr = { 48, y, w / 2 + 40, y + ROW - 4 };
            DrawTextA(mdc, lab[i], -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SetTextColor(mdc, RGB(255, 255, 255));
            RECT vr = { w / 2 - 20, y, w - 48, y + ROW - 4 };
            if (val[i][0]) {
                char v[64];
                if (i != s || i == IT_EXIT || i == IT_LOGS || i == IT_COPYLOG) snprintf(v, sizeof v, "%s", val[i]);   /* actions: no <  > */ else snprintf(v, sizeof v, "<  %s  >", val[i]);
                DrawTextA(mdc, v, -1, &vr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);   /* a name with & */
            }
        }
        SelectObject(mdc, f_small); SetTextColor(mdc, RGB(150, 155, 165));
        RECT fr = { 16, h - 56, w - 16, h - 16 };   /* the hint is 673 px wide in Segoe UI 20 */
        DrawTextA(mdc, "Up/Down: choose   Left/Right: change   Enter/Cross: select   Esc/Circle: resume", -1, &fr,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    DeleteObject(bg); DeleteObject(hi);
    GdiFlush();
    /* BGRX -> RGBA with the panel slightly see-through */
    if (test_level >= 0) memset(pix, 0, (size_t)w * h * 4);
    for (int k = all.top * w; k < all.bottom * w; k++) {
        u32 c = bits[k];
        pix[k] = ((c >> 16) & 0xff) | (c & 0xff00) | ((c & 0xff) << 16) | (232u << 24);
    }
}

/* ---- input --------------------------------------------------------------------------- */
enum { A_NONE, A_UP, A_DOWN, A_LEFT, A_RIGHT, A_OK, A_BACK };
static int keyq[16], nkeys;

/* from the window procedure: 1 = the menu took the key */
int menu_on_key(WPARAM vk, LPARAM l) {
    int repeat = (l >> 30) & 1;           /* auto-repeat of a held key */
    if (!g_menu_open) {
        if (vk == VK_ESCAPE) { if (!repeat) open_request = 1; return 1; }
        return 0;
    }
    if (repeat && (vk == VK_ESCAPE || vk == VK_RETURN || vk == VK_SPACE || vk == VK_BACK)) return 1;   /* arrows repeat */
    int a = vk == VK_UP ? A_UP : vk == VK_DOWN ? A_DOWN : vk == VK_LEFT ? A_LEFT : vk == VK_RIGHT ? A_RIGHT :
            vk == VK_RETURN || vk == VK_SPACE ? A_OK : vk == VK_ESCAPE || vk == VK_BACK ? A_BACK : A_NONE;
    if (a != A_NONE && nkeys < 16) keyq[nkeys++] = a;
    return 1;
}

/* pad: newly pressed buttons, held d-pad repeats */
#define XB_UP 0x0001
#define XB_DOWN 0x0002
#define XB_LEFT 0x0004
#define XB_RIGHT 0x0008
#define XB_START 0x0010
#define XB_BACK 0x0020
#define XB_A 0x1000
#define XB_B 0x2000
static int pad_prev;
static DWORD repeat_at;
/* Select+Start (Back+Start on an Xbox pad) held on one pad */
#define CHORD(x) (((x) & (XB_BACK | XB_START)) == (XB_BACK | XB_START))
/* a chord completed on one pad since the last call (prev[s]: each controller slot's chord then, -1 not read). A
   slot read for the first time (it just became one of the menu's pads, or its pad came back) is only noted: a
   chord already held there is not a new press, and neither is one on another pad that SDL opened in the same slot
   between two reads (its generation changed: Codex) */
typedef struct { int prev[4]; unsigned gen[4]; } chord_state;
static int chord_edge(const int b4[4], chord_state *st) {
    int e = 0;
    for (int s = 0; s < 4; s++) {
        int c = b4[s] < 0 ? -1 : CHORD(b4[s]);
        unsigned g = plat_sdlpad_gen((DWORD)s);
        if (c == 1 && st->prev[s] == 0 && g == st->gen[s]) e = 1;
        st->prev[s] = c; st->gen[s] = g;
    }
    return e;
}
static void chord_seed(const int b4[4], chord_state *st) {
    for (int s = 0; s < 4; s++) { st->prev[s] = b4[s] < 0 ? -1 : CHORD(b4[s]); st->gen[s] = plat_sdlpad_gen((DWORD)s); }
}
static chord_state chord_prev; /* the menu's own: a chord closes it when one pad completes it */
static int pad_actions(int *out, int max) {
    int b4[4], b = pad_menu_buttons4(b4), n = 0, now = b & ~pad_prev;
    DWORD t = GetTickCount();
    int dirs = b & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT);
    if (now & dirs) repeat_at = t + 350;
    else if (dirs && (int)(t - repeat_at) >= 0) { now |= dirs; repeat_at = t + 110; }
    pad_prev = b;
    if (now & XB_UP && n < max) out[n++] = A_UP;
    if (now & XB_DOWN && n < max) out[n++] = A_DOWN;
    if (now & XB_LEFT && n < max) out[n++] = A_LEFT;
    if (now & XB_RIGHT && n < max) out[n++] = A_RIGHT;
    if (now & XB_A && n < max) out[n++] = A_OK;
    /* per pad edge: player 1's Start completes player 1's chord even while player 2 holds Start (Codex) */
    int chord = chord_edge(b4, &chord_prev);
    if ((now & XB_B || chord) && n < max) out[n++] = A_BACK;
    return n;
}

static int held_any(void) {
    int b = pad_menu_buttons() & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT | XB_START | XB_BACK | XB_A | XB_B);
    if (b) return 1;
    if (!gsgl_has_focus()) return 0;
    static const int vk[] = { VK_ESCAPE, VK_RETURN, VK_SPACE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_BACK };
    for (unsigned k = 0; k < sizeof vk / sizeof vk[0]; k++) if (GetAsyncKeyState(vk[k]) & 0x8000) return 1;
    return 0;
}

static void move(int d) {
    exit_armed = reset_armed = 0;
    do { sel = (sel + d + IT_N) % IT_N; } while (is_header(sel));
}

/* write the settings changed since the menu opened into mh2.ini (on close,
   on Exit game and when the window is closed with the menu open) */
int menu_save_pending(void) {
    const char *keys[IT_N], *vals[IT_N]; char buf[IT_N][72]; int nk = 0;   /* a monitor name: 63 + "#n" */
    for (int i = 0; i < IT_N; i++) {
        if (!dirty[i] || !ini_key[i]) continue;
        ini_value(i, buf[nk], sizeof buf[nk]);
        keys[nk] = ini_key[i]; vals[nk] = buf[nk]; nk++;
        dirty[i] = 0;
    }
    return nk ? config_save(keys, vals, nk) : 0;
}

static int ntest;              /* MENU_TEST, below */
static int test_next(void);

/* ---- the pause loop ---------------------------------------------------------------- */
static void run_menu(void) {
    g_menu_open = 1;
    pad_rumble_stop();
    sel = IT_RESUME; exit_armed = reset_armed = logs_opened = copylog_state = about_open = 0; nkeys = 0;
    memset(dirty, 0, sizeof dirty);
    if (!monitor_start_set) {      /* the monitor setting the window was placed by (only the menu changes it) */
        snprintf(monitor_start, sizeof monitor_start, "%s", g_cfg.monitor); monitor_start_set = 1;
    }
    snprintf(monitor_opened, sizeof monitor_opened, "%s", g_cfg.monitor);
    for (int i = 0; i < IT_N; i++) if (settable(i)) opened_val[i] = get_val(i);
    snapshot();                             /* the panel is ready before it shows */
    g_menu_visible = 1;
    { int b4[4]; pad_prev = pad_menu_buttons4(b4);   /* the buttons (and chord) that opened it are not presses */
      chord_seed(b4, &chord_prev); }
    LOG("menu: opened at frame %llu\n", (unsigned long long)g_frame);
    int done = 0;
    while (!done) {
        gsgl_pump();
        int act[24], n = 0;
        for (int k = 0; k < nkeys && n < 24; k++) act[n++] = keyq[k];
        nkeys = 0;
        n += pad_actions(act + n, 24 - n);
        if (ntest > 0) { int t = test_next(); if (t != A_NONE && n < 24) act[n++] = t; }
        for (int k = 0; k < n && !done; k++) {
            if (about_open) {                      /* About: OK or Back returns to the rows; nothing else counts */
                if (act[k] == A_OK || act[k] == A_BACK) { about_open = 0; LOG("menu: about closed\n"); break; }
                continue;
            }
            switch (act[k]) {
            case A_UP: move(-1); break;
            case A_DOWN: move(1); break;
            case A_LEFT: case A_RIGHT: change(sel, act[k] == A_LEFT ? -1 : 1); break;
            case A_BACK: done = 1; break;
            case A_OK:
                if (sel == IT_RESUME) done = 1;
                else if (sel == IT_EXIT) {
                    extern volatile LONG g_crashing;   /* main.c: another thread's crash report ends the game itself */
                    if (exit_armed && !g_crashing) { LOG("menu: exit\n"); menu_save_pending(); pad_rumble_stop(); exit(0); }
                    exit_armed = 1;
                } else if (sel == IT_ABOUT) {
                    about_open = 1; k = n; LOG("menu: about\n");             /* the rest of this pass's input does not reach the page */
                } else if (sel == IT_COPYLOG) {
                    copylog_state = copy_log();
                } else if (sel == IT_LOGS) {   /* the run's log folder in Explorer (log.c) */
                    if (log_dir()) {
                        /* Windows' own explorer.exe by full path (not one in the game or disc folder) */
                        char exe[MAX_PATH + 16], cmd[3 * MAX_PATH + 32]; UINT wl = GetWindowsDirectoryA(exe, MAX_PATH);
                        snprintf(exe + (wl && wl < MAX_PATH ? wl : 0), 16, "\\explorer.exe");
                        snprintf(cmd, sizeof cmd, "explorer.exe \"%s\"", log_dir());
                        STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi;
                        if (wl && wl < MAX_PATH && CreateProcessA(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                            CloseHandle(pi.hThread); CloseHandle(pi.hProcess); logs_opened = 1;
                        }
                        LOG("menu: open log folder%s\n", logs_opened ? "" : " failed");
                    }
                } else if (sel == IT_UNDO) {   /* every setting back to its value when the menu opened; nothing to save */
                    int k = 0;
                    for (int i = 0; i < IT_N; i++) if (settable(i)) { if (get_val(i) != opened_val[i]) { set_val(i, opened_val[i]); k++; } dirty[i] = 0; }
                    LOG("menu: undo, %d settings restored\n", k);
                } else if (sel == IT_RESET) {  /* press twice: every setting to its default, saved on close */
                    if (reset_armed) {
                        int k = 0;
                        /* every setting is written, not only the changed ones: the live value can differ from the file
                           (F11, --scale, SPU_VOLUME), and the file must hold the defaults afterwards */
                        for (int i = 0; i < IT_N; i++) if (settable(i)) { if (get_val(i) != default_val(i)) { set_val(i, default_val(i)); k++; } dirty[i] = 1; }
                        LOG("menu: reset to defaults, %d settings changed\n", k);
                        reset_armed = 0;
                    } else reset_armed = 1;
                } else change(sel, 1);
                break;
            }
        }
        snapshot();
        gs_present_again();
        Sleep(16);
    }
    g_menu_visible = 0;
    int saved = menu_save_pending();
    /* keys or buttons still held would reach the game: wait for them to go (1.5 s at most) */
    DWORD t0 = GetTickCount();
    while (held_any() && GetTickCount() - t0 < 1500) { gsgl_pump(); gs_present_again(); Sleep(16); }
    nkeys = 0;
    g_pace_restart = 1;                     /* the pause is not a slow frame */
    g_menu_open = 0;
    LOG("menu: closed%s\n", saved ? ", settings saved" : "");
}

/* MENU_TEST=<frame>:<key>,<key>,... (debug): open the menu at that frame and
   feed it one key every 4 passes: up down left right ok back */
static int test_keys[64], ntest = -1, test_pos; static u64 test_at;
static void test_load(void) {
    ntest = 0;
    const char *e = getenv("MENU_TEST");
    if (!e) return;
    test_at = strtoull(e, 0, 10);
    const char *p = strchr(e, ':');
    while (p && *p && ntest < 64) {
        p++;
        int a = !strncmp(p, "up", 2) ? A_UP : !strncmp(p, "down", 4) ? A_DOWN : !strncmp(p, "left", 4) ? A_LEFT :
                !strncmp(p, "right", 5) ? A_RIGHT : !strncmp(p, "ok", 2) ? A_OK : !strncmp(p, "back", 4) ? A_BACK : A_NONE;
        if (a != A_NONE) test_keys[ntest++] = a;
        p = strchr(p, ',');
    }
    LOG("menu: test at frame %llu with %d keys\n", (unsigned long long)test_at, ntest);
}
/* run_menu asks for the next scripted key (A_NONE: none this pass) */
static int test_next(void) {
    static int pass;
    if (test_pos >= ntest || ++pass % 4) return A_NONE;
    return test_keys[test_pos++];
}

/* every vblank, on the EE thread (kernel.c) */
void menu_vsync(void) {
    if (ntest < 0) test_load();
    if (ntest > 0 && g_frame == test_at) open_request = 1;
    if (g_turbo_cli || !gsgl_window_shown()) return;
    /* one pad's Select+Start, never two pads' merged; per controller slot, so a chord still held on one pad
       does not stop the other pad's new chord (Codex) */
    int b4[4]; pad_menu_buttons4(b4);
    static chord_state combo_prev;
    if (chord_edge(b4, &combo_prev)) open_request = 1;
    { int mc_saving(void); if (!open_request || mc_saving()) return; }   /* the pause would hold up a save (and Exit cut it off): the menu opens when it is done */
    open_request = 0;
    run_menu();
    pad_menu_buttons4(b4); chord_seed(b4, &combo_prev);
}

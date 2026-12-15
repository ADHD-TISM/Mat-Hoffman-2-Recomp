/* mh2.ini reader (see config.h). Format: `name = value` lines, # or ; comments. */
#include "rt.h"
#include "config.h"
int g_gs_thread_cfg = 1;   /* gsthread.c: 0 = graphics on the EE thread */
#include <ctype.h>
#include <stdlib.h>
#include <windows.h>
#include <io.h>

const char *const cfg_filter_name[FILTER_N] = { "nearest", "smooth", "bilinear", "sharp", "fsr" };

bmx2_cfg g_cfg = {
    .scale = 0, .window_w = 0, .window_h = 0, .fullscreen = 0, .stretch = 0, .filter = FILTER_SMOOTH, .hud_snap = 1,
    .frame_limit = 1, .vsync = 1, .skip_intro = SKIP_AFTER_FIRST, .gamepad = 1, .pad2 = 1, .rumble = 1, .deadzone = -1,
    .keys = {
        [CFG_UP] = { VK_UP }, [CFG_DOWN] = { VK_DOWN }, [CFG_LEFT] = { VK_LEFT }, [CFG_RIGHT] = { VK_RIGHT },
        [CFG_START] = { VK_RETURN }, [CFG_SELECT] = { VK_BACK, VK_RSHIFT },
        [CFG_CROSS] = { 'K', VK_SPACE }, [CFG_CIRCLE] = { 'L' }, [CFG_SQUARE] = { 'J' }, [CFG_TRIANGLE] = { 'I' },
        [CFG_L1] = { 'Q' }, [CFG_R1] = { 'E' }, [CFG_L2] = { '1' }, [CFG_R2] = { '3' },
        [CFG_L3] = { 'Z' }, [CFG_R3] = { 'C' },
        [CFG_LS_UP] = { 'W' }, [CFG_LS_DOWN] = { 'S' }, [CFG_LS_LEFT] = { 'A' }, [CFG_LS_RIGHT] = { 'D' },
        [CFG_RS_UP] = { VK_NUMPAD8 }, [CFG_RS_DOWN] = { VK_NUMPAD2 }, [CFG_RS_LEFT] = { VK_NUMPAD4 }, [CFG_RS_RIGHT] = { VK_NUMPAD6 },
    },
};

static const char *const key_setting[CFG_NKEYS] = {
    "key_up", "key_down", "key_left", "key_right", "key_start", "key_select", "key_cross", "key_circle",
    "key_square", "key_triangle", "key_l1", "key_r1", "key_l2", "key_r2", "key_l3", "key_r3",
    "key_lstick_up", "key_lstick_down", "key_lstick_left", "key_lstick_right",
    "key_rstick_up", "key_rstick_down", "key_rstick_left", "key_rstick_right",
};

static const struct { const char *name; int vk; } key_names[] = {
    { "up", VK_UP }, { "down", VK_DOWN }, { "left", VK_LEFT }, { "right", VK_RIGHT },
    { "enter", VK_RETURN }, { "backspace", VK_BACK }, { "tab", VK_TAB }, { "space", VK_SPACE },
    { "lshift", VK_LSHIFT }, { "rshift", VK_RSHIFT }, { "lctrl", VK_LCONTROL }, { "rctrl", VK_RCONTROL },
    { "lalt", VK_LMENU }, { "ralt", VK_RMENU }, { "comma", VK_OEM_COMMA }, { "period", VK_OEM_PERIOD },
    { "slash", VK_OEM_2 }, { "semicolon", VK_OEM_1 }, { "none", 0 },
};

/* one key name -> virtual-key code; -1 if unknown */
static int parse_key(const char *s) {
    if (s[0] && !s[1] && isalnum((unsigned char)s[0])) return toupper((unsigned char)s[0]);
    if (!_strnicmp(s, "num", 3) && s[3] >= '0' && s[3] <= '9' && !s[4]) return VK_NUMPAD0 + s[3] - '0';
    for (unsigned k = 0; k < sizeof key_names / sizeof key_names[0]; k++)
        if (!_stricmp(s, key_names[k].name)) return key_names[k].vk;
    return -1;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

/* a whole number, or 0 with *ok = 0; a unit after it is allowed (50%, 2x), as atoi did before */
static int as_int(const char *v, int *ok) {
    char *e; long n = strtol(v, &e, 10);
    if (e == v) { *ok = 0; return 0; }   /* no digits: "%" alone is not 0 */
    while (*e == ' ' || *e == '\t') e++;
    if (*e == '%' || *e == 'x' || *e == 'X') e++;
    *ok = !*e;
    if (n > 1000000) n = 1000000;
    if (n < -1000000) n = -1000000;
    return *ok ? (int)n : 0;
}
static int clampi(int n, int lo, int hi) { return n < lo ? lo : n > hi ? hi : n; }
static void bad(int line, const char *k, const char *v) { LOG("mh2.ini line %d: \"%s\" is not a value for %s, the default is kept\n", line, v, k); }
static void clamped(int line, const char *k, const char *v, int n) { LOG("mh2.ini line %d: %s = %s is out of range, %d is used\n", line, k, v, n); }

/* on/off: 1 on true yes / 0 off false no; another number counts as on if not 0 (the nearest valid value).
   Anything else keeps *dst (the default) */
static void set_bool(int *dst, const char *k, const char *v, int line) {
    int ok, n = as_int(v, &ok);
    if (!_stricmp(v, "on") || !_stricmp(v, "true") || !_stricmp(v, "yes")) *dst = 1;
    else if (!_stricmp(v, "off") || !_stricmp(v, "false") || !_stricmp(v, "no")) *dst = 0;
    else if (ok) { *dst = n > 0; if (n != 0 && n != 1) clamped(line, k, v, n > 0); }   /* nearest of 0 and 1 */
    else bad(line, k, v);
}

/* mh2.ini's format version: config_version = N. A file without it is version 0 (v0.1.2 and before). Each
   migration step takes a file one version forward and keeps its settings (config_migrate). */
#define CFG_VERSION 2
static int file_version;
static int skip_was_zero;   /* the file said skip_intro = 0 (to_v2) */

/* gs_gl.c: which of n monitors the window opens on, for mh2.ini monitor (want: "" auto, "primary", or part of a
   monitor's own name, case ignored). *how: 0 auto rule, 1 primary asked, 2 name matched, 3 name not connected
   (primary used). -1 = none (n == 0). From BMX 2 (f69c8b3). */
static int ci_contains(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    if (!nl) return 0;
    for (; *hay; hay++) if (!_strnicmp(hay, needle, nl)) return 1;
    return 0;
}
int monitor_choose(int n, const char *const *names, const int *primary, const int *wide3440, const char *want, int *how) {
    int prim = -1, i;
    for (i = 0; i < n; i++) if (primary[i]) { prim = i; break; }
    if (prim < 0 && n > 0) prim = 0;
    if (want && want[0] && _stricmp(want, "primary")) {
        /* "Name#k" (the menu writes it when monitors share a name): the k-th monitor named exactly so; else the
           first exact name, then the first one containing the text (case ignored) */
        for (i = 0; i < n; i++) if (!_stricmp(names[i], want)) { *how = 2; return i; }   /* a name that itself ends in #k */
        char base[64]; int k = 1;
        snprintf(base, sizeof base, "%s", want);
        char *h = strrchr(base, '#');
        if (h && h[1] >= '1' && h[1] <= '9' && (!h[2] || (h[2] >= '0' && h[2] <= '9' && !h[3]))) {   /* #2 .. #99 */
            int v = atoi(h + 1);
            if (v >= 2) { k = v; *h = 0; }
        }
        int kth = k > 1;
        for (i = 0; i < n; i++) if (!_stricmp(names[i], base) && --k == 0) { *how = 2; return i; }
        if (kth) { *how = 3; return prim; }   /* "Name#2" and that second one is not connected: the primary one */
        for (i = 0; i < n; i++) if (ci_contains(names[i], base)) { *how = 2; return i; }
        *how = 3; return prim;
    }
    if (want && !_stricmp(want, "primary")) { *how = 1; return prim; }
    *how = 0;   /* auto, the old rule: the last 3440x1440 monitor, else a non-primary one, else the primary one */
    for (i = n - 1; i >= 0; i--) if (wide3440[i]) return i;
    for (i = 0; i < n; i++) if (!primary[i]) return i;
    return prim;
}
/* a monitor's name cut to 56 bytes at a UTF-8 character boundary, so "Name#k" fits mh2.ini's 63 */
void monitor_cut_name(char *s) {
    size_t i = strlen(s);
    if (i <= 56) return;
    i = 56;
    while (i > 0 && ((unsigned char)s[i] & 0xc0) == 0x80) i--;   /* not inside a character */
    s[i] = 0;
}
/* the menu's name for monitor i of n: its own name, or "Name#k" when an earlier one has the same name */
void monitor_key(int n, const char *const *names, int i, char *out, size_t sz) {
    int k = 1;
    for (int j = 0; j < i && j < n; j++) if (!_stricmp(names[j], names[i])) k++;
    if (k == 1) snprintf(out, sz, "%s", names[i]); else snprintf(out, sz, "%s#%d", names[i], k);
}

static void set(const char *k, char *v, int line) {
    int ok, n = as_int(v, &ok);
    if (!_stricmp(k, "config_version")) { file_version = ok && n > 0 ? n : 0; if (!ok) bad(line, k, v); }
    else if (!_stricmp(k, "scale")) {   /* 1..8 or match; the GPU's limit is applied in gs_gl.c */
        if (!_stricmp(v, "match")) g_cfg.scale = SCALE_MATCH;
        else if (ok && n == 0) {}   /* 0: leave the command line's (as before) */
        else if (ok) { g_cfg.scale = clampi(n, 1, 8); if (g_cfg.scale != n) clamped(line, k, v, g_cfg.scale); }
        else bad(line, k, v);
    }
    else if (!_stricmp(k, "window_size")) {   /* auto, or WxH from 320x240 to 16384x16384 */
        long lw = 0, lh = 0; char *e1, *e2;
        lw = strtol(v, &e1, 10);
        int okw = e1 != v && (*e1 == 'x' || *e1 == 'X');
        if (okw) lh = strtol(e1 + 1, &e2, 10);
        okw = okw && e2 != e1 + 1 && !*e2;
        int w = (int)(lw < 0 ? 0 : lw > 100000 ? 100000 : lw), h = (int)(lh < 0 ? 0 : lh > 100000 ? 100000 : lh);   /* no wrap */
        if (!_stricmp(v, "auto") || !strcmp(v, "0x0")) g_cfg.window_w = g_cfg.window_h = 0;
        else if (okw) {
            g_cfg.window_w = clampi(w, 320, 16384); g_cfg.window_h = clampi(h, 240, 16384);
            if (g_cfg.window_w != w || g_cfg.window_h != h)
                LOG("mh2.ini line %d: window_size = %s is out of range, %dx%d is used\n", line, v, g_cfg.window_w, g_cfg.window_h);
        }
        else bad(line, k, v);
    }
    else if (!_stricmp(k, "fullscreen")) set_bool(&g_cfg.fullscreen, k, v, line);
    else if (!_stricmp(k, "log_level")) {   /* normal | verbose (main.c turns on the card, pad and frame logs) */
        if (!_stricmp(v, "verbose")) g_cfg.log_verbose = 1;
        else {
            g_cfg.log_verbose = 0;
            if (_stricmp(v, "normal")) LOG("mh2.ini line %d: log_level \"%s\" read as normal (normal or verbose)\n", line, v);
        }
    }
    else if (!_stricmp(k, "monitor")) {   /* auto (or empty) | primary | part of a monitor's name (gs_gl.c) */
        if (!_stricmp(v, "auto")) g_cfg.monitor[0] = 0;
        else snprintf(g_cfg.monitor, sizeof g_cfg.monitor, "%s", v);
    }
    else if (!_stricmp(k, "aspect")) {
        if (!_stricmp(v, "stretch")) g_cfg.stretch = 1;
        else if (!_stricmp(v, "4:3")) g_cfg.stretch = 0;
        else bad(line, k, v);
    }
    else if (!_stricmp(k, "filter")) {
        int f = -1;
        for (int i = 0; i < FILTER_N; i++) if (!_stricmp(v, cfg_filter_name[i])) f = i;
        if (f >= 0) g_cfg.filter = f; else { g_cfg.filter = FILTER_SMOOTH; bad(line, k, v); }   /* a later bad line wins, as before */
    }
    else if (!_stricmp(k, "frame_limit")) set_bool(&g_cfg.frame_limit, k, v, line);
    else if (!_stricmp(k, "vsync")) set_bool(&g_cfg.vsync, k, v, line);
    else if (!_stricmp(k, "volume")) {   /* 0..100; spu2.c reads SPU_VOLUME */
        if (!ok) { bad(line, k, v); return; }
        char e[32]; int c = clampi(n, 0, 100);
        if (c != n) clamped(line, k, v, c);
        if (!getenv("SPU_VOLUME")) { snprintf(e, sizeof e, "SPU_VOLUME=%d", c); _putenv(e); }
    }
    else if (!_stricmp(k, "gs_thread")) set_bool(&g_gs_thread_cfg, k, v, line);
    else if (!_stricmp(k, "gamepad")) set_bool(&g_cfg.gamepad, k, v, line);
    else if (!_stricmp(k, "deadzone")) {   /* default | 1..50 (percent); 0 is read as default */
        if (!_stricmp(v, "default")) g_cfg.deadzone = -1;
        else if (!ok) bad(line, k, v);
        else if (n == 0) g_cfg.deadzone = -1;
        else { int c = clampi(n, 1, 50); if (c != n) clamped(line, k, v, c); g_cfg.deadzone = c; }
    }
    else if (!_stricmp(k, "widescreen")) {   /* off (0) | 16:9 (1, on) | 21:9 */
        if (!_stricmp(v, "21:9")) g_cfg.widescreen = 2;
        else if (!_stricmp(v, "16:9")) g_cfg.widescreen = 1;
        else set_bool(&g_cfg.widescreen, k, v, line);
    }
    else if (!_stricmp(k, "skip_intro")) {
        if (!_stricmp(v, "after_first")) { g_cfg.skip_intro = SKIP_AFTER_FIRST; skip_was_zero = 0; }
        else if (!_stricmp(v, "always")) { g_cfg.skip_intro = SKIP_ALWAYS; skip_was_zero = 0; }
        else if (!_stricmp(v, "never")) { g_cfg.skip_intro = SKIP_NEVER; skip_was_zero = 0; }
        else { int b = -1; set_bool(&b, k, v, line); if (b >= 0) { g_cfg.skip_intro = b ? SKIP_ALWAYS : SKIP_NEVER; skip_was_zero = !strcmp(v, "0"); } }   /* only the old default 0 migrates */
    }
    else if (!_stricmp(k, "hud_snap")) set_bool(&g_cfg.hud_snap, k, v, line);
    else if (!_stricmp(k, "hud")) {   /* center (default) | stretch: the HUD and menus with widescreen */
        if (!_stricmp(v, "center")) g_cfg.hud_stretch = 0;
        else if (!_stricmp(v, "stretch")) g_cfg.hud_stretch = 1;
        else bad(line, k, v);
    }
    else if (!_stricmp(k, "intro_seen")) set_bool(&g_cfg.intro_seen, k, v, line);
    else if (!_stricmp(k, "rumble")) set_bool(&g_cfg.rumble, k, v, line);
    else if (!_stricmp(k, "pad2")) {   /* off, gamepad2 (the second pad), gamepad1 (the first pad) */
        if (!_stricmp(v, "off") || !_stricmp(v, "0")) g_cfg.pad2 = 0;
        else if (!_stricmp(v, "gamepad1")) g_cfg.pad2 = 2;
        else if (!_stricmp(v, "gamepad2") || !_stricmp(v, "on") || !_stricmp(v, "1")) g_cfg.pad2 = 1;
        else bad(line, k, v);
    }
    /* debug switches the runtime reads from the environment (once, lazily) */
    else if (!_stricmp(k, "async_tex_sync")) { int b = 0; set_bool(&b, k, v, line); if (b) _putenv("GS_ASYNC_TEX_SYNC=1"); }
    else if (!_stricmp(k, "exact_gs_sync")) {}   /* old key: exact is the default now */
    else if (!_stricmp(k, "vu_mode")) {
        if (!_stricmp(v, "interpreter")) _putenv("VU_INTERP=1");
        else if (!_stricmp(v, "check")) _putenv("VU_CHECK=1");
        else if (_stricmp(v, "recompiled")) bad(line, k, v);
    }
    else {
        for (int b = 0; b < CFG_NKEYS; b++) {
            if (_stricmp(k, key_setting[b])) continue;
            int vk[2] = { 0, 0 }, n = 0;
            for (char *p = strtok(v, ","); p && n < 2; p = strtok(NULL, ",")) {
                int c = parse_key(trim(p));
                if (c < 0) { LOG("mh2.ini line %d: unknown key \"%s\" for %s\n", line, trim(p), k); return; }
                vk[n++] = c;
            }
            g_cfg.keys[b][0] = vk[0]; g_cfg.keys[b][1] = vk[1];
            return;
        }
        LOG("mh2.ini line %d: unknown setting \"%s\", ignored\n", line, k);
    }
}

static char loaded_path[MAX_PATH];   /* config_save writes back here; empty = no file was read */
int config_save(const char *const *keys, const char *const *vals, int nkeys);

/* Migration steps: step[k] takes a version-k file to version k+1 and writes the new version number, all
   through config_save (in place: comments, order and the other settings stay). Keep every step. */
static int to_v1(void) {   /* v0 (v0.1.2 and before) -> v1: same keys; only the version line is added */
    const char *k[] = { "config_version" }, *v[] = { "1" };
    return config_save(k, v, 1);
}
static int to_v2(void) {   /* v1 -> v2: skip_intro gains after_first, the new default; the old default 0 becomes it */
    const char *k[] = { "config_version", "skip_intro" }, *v[] = { "2", "after_first" };
    int n = skip_was_zero ? 2 : 1;
    if (!config_save(k, v, n)) return 0;
    if (skip_was_zero) g_cfg.skip_intro = SKIP_AFTER_FIRST;
    return 1;
}
static int (*const step[CFG_VERSION])(void) = { to_v1, to_v2 };

/* after the file is read: an older version is copied to <file>.v<N>.bak (once), then migrated step by step.
   A newer version (from a newer build) is read as it is and left alone. */
static void config_migrate(void) {
    if (file_version > CFG_VERSION) { LOG("config: %s is version %d, newer than this build's %d: read as it is\n", loaded_path, file_version, CFG_VERSION); return; }
    if (file_version == CFG_VERSION) return;
    char bak[MAX_PATH + 16]; snprintf(bak, sizeof bak, "%s.v%d.bak", loaded_path, file_version);
    if (!CopyFileA(loaded_path, bak, TRUE) && GetLastError() != ERROR_FILE_EXISTS) {
        LOG("config: cannot back up %s to %s, it is not migrated\n", loaded_path, bak); return;
    }
    for (int v = file_version; v < CFG_VERSION; v++) {
        if (!step[v]()) { LOG("config: migration from version %d failed, %s stays at version %d\n", v, loaded_path, v); return; }
        LOG("config: %s migrated from version %d to %d (backup %s)\n", loaded_path, v, v + 1, bak);
    }
    file_version = CFG_VERSION;
}

void config_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    snprintf(loaded_path, sizeof loaded_path, "%s", path);
    char buf[512];
    int line = 0;
    while (fgets(buf, sizeof buf, f)) {
        line++;
        char *s = trim(buf);
        if (!*s || *s == '#' || *s == ';') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        for (char *c = eq + 1; *c; c++)   /* a comment after the value: "volume = 50 # quiet" */
            if ((*c == '#' || *c == ';') && (c[-1] == ' ' || c[-1] == '\t')) { *c = 0; break; }
        set(trim(s), trim(eq + 1), line);
    }
    fclose(f);
    LOG("config: read %s (version %d)\n", path, file_version);
    config_migrate();
}

/* The in-game menu (menu.c) changed these settings: write them into mh2.ini.
 * The whole file is read; each `key = value` line of a changed key is replaced
 * in place (comments, order, line endings and the other settings stay), a key
 * the file lacks is added at the end. The new text goes to mh2.ini.new, which
 * then replaces the file; on any error the file is left as it was. Only if a
 * mh2.ini was read at start-up: development runs without one keep it so. */
int config_save(const char *const *keys, const char *const *vals, int nkeys) {
    if (nkeys <= 0) return 0;
    if (file_version > CFG_VERSION) { LOG("config: %s is from a newer build (version %d): changes stay in memory\n", loaded_path, file_version); return 0; }
    if (!loaded_path[0]) { LOG("config: no mh2.ini was read, settings are not saved\n"); return 0; }
    FILE *f = fopen(loaded_path, "rb");
    if (!f) { LOG("config: cannot read %s, settings are not saved\n", loaded_path); return 0; }
    fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
    char *text = size >= 0 && size < (16 << 20) ? malloc((size_t)size + 1) : NULL;
    size_t got = text ? fread(text, 1, (size_t)size, f) : 0;
    fclose(f);
    if (!text || got != (size_t)size) { free(text); LOG("config: cannot read %s, settings are not saved\n", loaded_path); return 0; }
    text[size] = 0;
    {   /* the file may have been replaced by a newer build meanwhile: leave such a file alone */
        const char *cv = strstr(text, "config_version");
        while (cv) {   /* at the start of a line, after blanks, as the loader reads it */
            const char *b = cv; while (b > text && (b[-1] == ' ' || b[-1] == '\t')) b--;
            if (b == text || b[-1] == '\n') break;
            cv = strstr(cv + 1, "config_version");
        }
        if (cv) { const char *q = strchr(cv, '='); if (q && atoi(q + 1) > CFG_VERSION) {
            free(text); LOG("config: %s is from a newer build: changes stay in memory\n", loaded_path); return 0; } }
    }
    if (memchr(text, 0, (size_t)size)) {    /* UTF-16 or binary: the line walk below would cut it short */
        free(text); LOG("config: %s is not plain text, settings are not saved\n", loaded_path); return 0;
    }
    char tmp[MAX_PATH + 8]; snprintf(tmp, sizeof tmp, "%s.new", loaded_path);
    FILE *o = fopen(tmp, "wb");
    if (!o) { free(text); LOG("config: cannot write %s\n", tmp); return 0; }
    int done[64] = { 0 };
    const char *eol = strstr(text, "\r\n") ? "\r\n" : "\n";
    for (char *line = text; *line; ) {
        char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) + 1 : strlen(line);
        /* the key of this line: text before '=' with blanks trimmed, if not a comment */
        const char *p = line; while (*p == ' ' || *p == '\t') p++;
        int hit = -1;
        if (*p != '#' && *p != ';') {
            const char *eq = memchr(p, '=', len - (size_t)(p - line));
            if (eq) {
                const char *ke = eq; while (ke > p && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
                for (int i = 0; i < nkeys && i < 64; i++)
                    if (strlen(keys[i]) == (size_t)(ke - p) && !_strnicmp(p, keys[i], (size_t)(ke - p))) hit = i;
            }
        }
        if (hit >= 0) { fprintf(o, "%s = %s%s", keys[hit], vals[hit], end ? eol : ""); done[hit] = 1; }
        else fwrite(line, 1, len, o);
        line += len;
    }
    int last_nl = size == 0 || text[size - 1] == '\n';
    for (int i = 0; i < nkeys && i < 64; i++)
        if (!done[i]) { fprintf(o, "%s%s = %s%s", last_nl ? "" : eol, keys[i], vals[i], eol); last_nl = 1; }
    free(text);
    int ok = fflush(o) == 0 && !ferror(o);
    if (ok) ok = FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(o))) != 0;   /* on disk before it replaces the old file */
    ok = fclose(o) == 0 && ok;
    if (ok) ok = MoveFileExA(tmp, loaded_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileA(tmp);
    LOG(ok ? "config: settings written to %s\n" : "config: could not write %s, it is unchanged\n", loaded_path);
    return ok;
}

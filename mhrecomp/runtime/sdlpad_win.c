/* Gamepads through SDL3.dll, read in XInput's layout, so PlayStation 4/5, Switch Pro and DirectInput
 * pads work as well as Xbox ones. Taken from the BMX 2 recomp (runtime/sdlpad_win.c) by way of WRC.
 * SDL3.dll (the official 3.4.20 release, zlib licence, kept in third_party/sdl3) is loaded at run time
 * from the exe's folder; build.sh and both launchers put it there. Without it pad.c uses XInput itself. Only SDL's gamepad part is used: no SDL window and no
 * event loop (the pads are read on the EE thread). SDL_UpdateGamepads reads them and finds new ones,
 * SDL_PeepEvents takes the connect/disconnect events, and the rest of the queue is flushed. The SDL3
 * ABI used here (functions, enums, the gamepad device event) is stable within SDL 3.x. */
#include "rt.h"
#include "sdlpad.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* SDL_Event is exactly 128 bytes (its padding member): SDL_PeepEvents fills an array of them, so the
   size must match, not just be large enough. SDL_GamepadDeviceEvent: type, reserved, a 64-bit
   timestamp, then the joystick instance ID. */
typedef union {
    unsigned int type;
    struct { unsigned int type, reserved; unsigned long long timestamp; unsigned int which; } gdevice;
    unsigned char pad[128];
} sdl_event;
_Static_assert(sizeof(sdl_event) == 128 && sizeof(void *) == 8, "SDL3's SDL_Event on 64-bit Windows");
_Static_assert(offsetof(sdl_event, gdevice.which) == 16, "SDL3's SDL_GamepadDeviceEvent.which");
enum { SDL_INIT_GAMEPAD = 0x2000, SDL_GETEVENT = 2,
       SDL_EVENT_GAMEPAD_ADDED = 0x653, SDL_EVENT_GAMEPAD_REMOVED = 0x654 };
enum { B_SOUTH, B_EAST, B_WEST, B_NORTH, B_BACK, B_GUIDE, B_START, B_LSTICK, B_RSTICK, B_LSHOULDER, B_RSHOULDER,
       B_DUP, B_DDOWN, B_DLEFT, B_DRIGHT, B_TOUCHPAD = 20 };
enum { AX_LX, AX_LY, AX_RX, AX_RY, AX_LT, AX_RT };

/* SDL3 returns C bool (one byte) where SDL2 returned int: the prototypes must say bool */
static struct {
    int (*GetVersion)(void);
    bool (*SetHint)(const char *, const char *);
    bool (*Init)(unsigned);
    const char *(*GetError)(void);
    void (*UpdateGamepads)(void);
    int (*PeepEvents)(sdl_event *, int, int, unsigned, unsigned);
    void (*FlushEvents)(unsigned, unsigned);
    unsigned *(*GetGamepads)(int *);
    void (*free)(void *);
    void *(*OpenGamepad)(unsigned);
    void (*CloseGamepad)(void *);
    bool (*GamepadConnected)(void *);
    bool (*GetGamepadButton)(void *, int);
    short (*GetGamepadAxis)(void *, int);
    bool (*RumbleGamepad)(void *, unsigned short, unsigned short, unsigned);
    const char *(*GetGamepadName)(void *);
    void (*QuitSubSystem)(unsigned);
} S;
static int sdl_on;
static void *slot[4];
static unsigned slot_id[4];
static unsigned slot_gen[4];       /* +1 each time a pad is opened in the slot: pad.c drops its rumble cache */
static DWORD owner;                /* the thread that opened SDL (the EE thread): the only one that calls it */
static int on_owner(void) { return GetCurrentThreadId() == owner; }

static void add_pad(unsigned id) {
    for (int i = 0; i < 4; i++) if (slot[i] && slot_id[i] == id) return;   /* already open */
    int k = 0; while (k < 4 && slot[k]) k++;
    if (k == 4) return;
    void *c = S.OpenGamepad(id);
    if (!c) return;
    slot[k] = c; slot_id[k] = id; slot_gen[k]++;
    const char *n = S.GetGamepadName(c);
    LOG("pad: SDL: %s is gamepad %d\n", n ? n : "a controller", k + 1);
}

static void sdl_close_all(void) {
    /* exit() on another thread (a fatal error in the graphics worker): SDL is left alone, the EE thread may be
       inside it; the process ends anyway (Codex) */
    if (!sdl_on || !on_owner()) return;
    sdl_on = 0;
    for (int k = 0; k < 4; k++) slot[k] = NULL;
    S.QuitSubSystem(SDL_INIT_GAMEPAD);
}

int plat_sdlpad_open(char *why, int n) {
    /* wide characters: a game folder with letters outside the ANSI code page must work too */
    wchar_t path[MAX_PATH + 16];
    DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
    wchar_t *sl = len && len < MAX_PATH ? wcsrchr(path, L'\\') : NULL;
    if (!sl) { snprintf(why, n, "exe path unknown"); return 0; }
    wcscpy(sl + 1, L"SDL3.dll");     /* room: MAX_PATH + 16 */
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) { snprintf(why, n, "no SDL3.dll next to the game"); return 0; }
    /* the full path: never a SDL3.dll found on the search path */
    HMODULE m = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) { snprintf(why, n, "SDL3.dll did not load (error %lu)", (unsigned long)GetLastError()); return 0; }
#define F(name) if (!(*(FARPROC *)&S.name = GetProcAddress(m, "SDL_" #name))) { snprintf(why, n, "SDL3.dll has no SDL_" #name); return 0; }
    F(GetVersion) F(SetHint) F(Init) F(GetError) F(UpdateGamepads) F(PeepEvents) F(FlushEvents) F(GetGamepads) F(free)
    F(OpenGamepad) F(CloseGamepad) F(GamepadConnected) F(GetGamepadButton) F(GetGamepadAxis) F(RumbleGamepad)
    F(GetGamepadName) F(QuitSubSystem)
#undef F
    int v = S.GetVersion();     /* major * 1000000 + minor * 1000 + micro */
    if (v / 1000000 != 3) { snprintf(why, n, "SDL3.dll is version %d.%d.%d, not 3.x", v / 1000000, v / 1000 % 1000, v % 1000); return 0; }
    S.SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");   /* the window is not SDL's: read pads always, as XInput does */
    S.SetHint("SDL_JOYSTICK_THREAD", "1");                    /* device-change notifications on SDL's own thread (SDL3's default; set for older 3.x) */
    if (!S.Init(SDL_INIT_GAMEPAD)) { snprintf(why, n, "SDL_Init failed: %s", S.GetError()); return 0; }
    sdl_on = 1; owner = GetCurrentThreadId();
    /* at exit, after pad.c's motor stop (registered later, so it runs first): close the pads, which
       lets SDL send a queued stop to PlayStation/Switch pads before the process ends */
    atexit(sdl_close_all);
    int cnt = 0;
    unsigned *ids = S.GetGamepads(&cnt);
    for (int i = 0; ids && i < cnt; i++) add_pad(ids[i]);
    S.free(ids);
    /* their connect events stay queued: plat_sdlpad_pump sees the IDs already open and skips them */
    snprintf(why, n, "SDL %d.%d.%d", v / 1000000, v / 1000 % 1000, v % 1000);
    return 1;
}

static void drop_pad(int k) {
    LOG("pad: SDL: gamepad %d disconnected\n", k + 1);
    S.CloseGamepad(slot[k]); slot[k] = NULL;
}

void plat_sdlpad_pump(void) {
    if (!sdl_on || !on_owner()) return;
    S.UpdateGamepads();
    /* all removals first, then all additions: a replacement reported before the old pad's removal must still
       get the old pad's slot (Codex). More than 64 events in one vblank: the rest wait for the next pump. */
    sdl_event e[64]; int got = S.PeepEvents(e, 64, SDL_GETEVENT, SDL_EVENT_GAMEPAD_ADDED, SDL_EVENT_GAMEPAD_REMOVED), freed = 0;
    for (int i = 0; i < got; i++)
        if (e[i].type == SDL_EVENT_GAMEPAD_REMOVED)
            for (int k = 0; k < 4; k++) if (slot[k] && slot_id[k] == e[i].gdevice.which) { drop_pad(k); freed = 1; }
    /* a pad that is gone without its event (or with it still on the way) frees its slot too */
    for (int k = 0; k < 4; k++) if (slot[k] && !S.GamepadConnected(slot[k])) { drop_pad(k); freed = 1; }
    for (int i = 0; i < got; i++) if (e[i].type == SDL_EVENT_GAMEPAD_ADDED) add_pad(e[i].gdevice.which);
    /* a freed slot: open any connected pad not open yet (one that came while all 4 slots were full) */
    if (freed) {
        int cnt = 0;
        unsigned *ids = S.GetGamepads(&cnt);
        for (int i = 0; ids && i < cnt; i++) add_pad(ids[i]);
        S.free(ids);
    }
    /* button/axis events and the rest (the pads are read directly), but never the connect and disconnect
       events: one queued by SDL's thread after the PeepEvents above waits for the next pump (Codex) */
    S.FlushEvents(0, SDL_EVENT_GAMEPAD_ADDED - 1);
    S.FlushEvents(SDL_EVENT_GAMEPAD_REMOVED + 1, 0xffffffffu);
}

unsigned plat_sdlpad_gen(DWORD idx) { return sdl_on && idx < 4 ? slot_gen[idx] : 0; }
int plat_sdlpad_on(void) { return sdl_on; }

/* SDL's y grows downwards. A centred stick stays 0 (a dead zone of 0 must see it as centred: Codex) */
static SHORT up(short v) { return v <= -32767 ? 32767 : (SHORT)-v; }

DWORD plat_xinput_get(DWORD idx, xi_state *s) {
    if (idx > 3 || !on_owner() || !slot[idx] || !S.GamepadConnected(slot[idx])) return 1167;   /* ERROR_DEVICE_NOT_CONNECTED */
    void *c = slot[idx];
    /* SDL3 names the face buttons by position: south is Xbox A (PS2 Cross), east B, west X, north Y */
    static const struct { int b; WORD xb; } map[] = {
        { B_DUP, 0x0001 }, { B_DDOWN, 0x0002 }, { B_DLEFT, 0x0004 }, { B_DRIGHT, 0x0008 },
        { B_START, 0x0010 }, { B_BACK, 0x0020 }, { B_LSTICK, 0x0040 }, { B_RSTICK, 0x0080 },
        { B_LSHOULDER, 0x0100 }, { B_RSHOULDER, 0x0200 },
        { B_SOUTH, 0x1000 }, { B_EAST, 0x2000 }, { B_WEST, 0x4000 }, { B_NORTH, 0x8000 },
        { B_TOUCHPAD, 0x0020 },     /* PS4/PS5 touchpad click: Select, as on the PS2's own pad (Back's bit) */
    };
    memset(s, 0, sizeof *s);
    for (unsigned k = 0; k < sizeof map / sizeof map[0]; k++)
        if (S.GetGamepadButton(c, map[k].b)) s->g.buttons |= map[k].xb;
    /* triggers 0..32767 -> 0..255; sticks as XInput: y up is positive */
    s->g.lt = (BYTE)(S.GetGamepadAxis(c, AX_LT) >> 7);
    s->g.rt = (BYTE)(S.GetGamepadAxis(c, AX_RT) >> 7);
    s->g.lx = S.GetGamepadAxis(c, AX_LX);
    s->g.ly = up(S.GetGamepadAxis(c, AX_LY));
    s->g.rx = S.GetGamepadAxis(c, AX_RX);
    s->g.ry = up(S.GetGamepadAxis(c, AX_RY));
    return 0;
}

DWORD plat_xinput_set(DWORD idx, xi_vibration *v) {
    if (idx > 3 || !on_owner() || !slot[idx]) return 1167;
    /* XInput motors run until the next value; SDL caps a rumble at about 65 s, so pad.c sends a held value
       again every 30 s (plat_sdlpad_on) */
    return S.RumbleGamepad(slot[idx], v->left, v->right, v->left || v->right ? 0xffffffffu : 0) ? 0 : 1167;   /* refused: pad.c tries again */
}

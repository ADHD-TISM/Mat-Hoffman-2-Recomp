/* Gamepads in XInput's layout, and the SDL3 reader that fills it (sdlpad_win.c). pad.c's code is
 * written for XInput: with SDL3.dll next to the exe it reads SDL's pads through the same types. */
#include <windows.h>
typedef struct { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } xi_gamepad;
typedef struct { DWORD packet; xi_gamepad g; } xi_state;
typedef struct { WORD left, right; } xi_vibration;     /* left = low-frequency (large) motor */
int plat_sdlpad_open(char *why, int n);   /* 1: SDL3.dll loaded, plat_xinput_* read SDL; else why says why not */
void plat_sdlpad_pump(void);
unsigned plat_sdlpad_gen(DWORD idx);      /* changes when another pad is opened in that slot (0 without SDL) */
int plat_sdlpad_on(void);                 /* SDL is in use (its rumble stops after about 65 s by itself) */              /* SDL's pads: new states, connects and disconnects (no-op without it) */
DWORD plat_xinput_get(DWORD idx, xi_state *s);      /* 0 = a pad is there */
DWORD plat_xinput_set(DWORD idx, xi_vibration *v);

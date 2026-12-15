/* mh2.ini: the settings the launcher edits. Read once at start-up from the
 * current directory (the game folder). Without the file everything keeps the
 * built-in defaults, so development runs from ../disc behave as before. */
#pragma once

#define SCALE_MATCH (-1)    /* scale = match: the 3D resolution follows the window height (gs_gl.c match_scale) */

/* filter = nearest | smooth | bilinear | sharp | fsr (cfg_filter_name). smooth averages the texels each window
   pixel covers (area filter); sharp (sharp-bilinear) and fsr (AMD FSR 1: EASU + RCAS) only enlarge, so when the
   picture is reduced (3D resolution above the window) they use the smooth filter. */
/* skip_intro = never | always | after_first (the default; 0 and 1 also read as never and always) */
enum { SKIP_NEVER, SKIP_ALWAYS, SKIP_AFTER_FIRST };

enum { FILTER_NEAREST, FILTER_SMOOTH, FILTER_BILINEAR, FILTER_SHARP, FILTER_FSR, FILTER_N };
extern const char *const cfg_filter_name[FILTER_N];

enum { CFG_UP, CFG_DOWN, CFG_LEFT, CFG_RIGHT, CFG_START, CFG_SELECT, CFG_CROSS, CFG_CIRCLE,
       CFG_SQUARE, CFG_TRIANGLE, CFG_L1, CFG_R1, CFG_L2, CFG_R2, CFG_L3, CFG_R3,
       CFG_LS_UP, CFG_LS_DOWN, CFG_LS_LEFT, CFG_LS_RIGHT,
       CFG_RS_UP, CFG_RS_DOWN, CFG_RS_LEFT, CFG_RS_RIGHT, CFG_NKEYS };

typedef struct {
    int scale;              /* internal resolution 1..8, SCALE_MATCH (0 = leave the command line's) */
    int window_w, window_h; /* client size; 0 = default */
    int fullscreen;         /* borderless on the chosen monitor */
    int skip_intro;         /* SKIP_*: press Start for the player during the boot movies (pad.c intro_press) */
    int intro_seen;         /* 1 = the boot movies have played once (mh2.ini intro_seen, written by pad.c) */
    int widescreen;         /* 0 = 4:3, 1 = 16:9, 2 = 21:9: a wider 3D view (Hor+, camera hook in main.c) and a picture of that ratio */
    int stretch;            /* 1 = fill the window instead of 4:3 */
    int hud_stretch;        /* mh2.ini hud: 0 = center (widescreen keeps the HUD and menus at 4:3 shape in the middle,
                               gs_gl.c hud_k), 1 = stretch (drawn across the wide picture, as before) */
    char monitor[64];       /* mh2.ini monitor: "" = auto (the old rule), "primary", or part of a monitor's name */
    int filter;             /* FILTER_*: how the picture reaches the window (gs_gl.c present_rect_) */
    int log_verbose;        /* mh2.ini log_level: 0 normal, 1 verbose (memory card, pads, frame timing; main.c) */
    int hud_snap;           /* 1 = above 1x, flat 2D triangles showing a texel or more per 1x pixel sample as at 1x (gs_gl.c u_snap) */
    int frame_limit;        /* 0 = run as fast as possible */
    int vsync;              /* 1 = present in step with a 60/120 Hz display (gs_gl.c choose_vsync) */
    int gamepad;            /* 0 = ignore XInput pads */
    int rumble;             /* 1 = gamepad vibration when the game asks for it */
    int deadzone;           /* stick dead zone in percent of the travel (1-50), -1 = default (XInput's own values: about 24 % left, 27 % right) */
    int pad2;               /* player 2 (port 2): 0 off, 1 second XInput pad, 2 first XInput pad (keyboard stays player 1) */
    int keys[CFG_NKEYS][2]; /* virtual-key codes, 0 = none */
} bmx2_cfg;

extern bmx2_cfg g_cfg;
void config_load(const char *path);

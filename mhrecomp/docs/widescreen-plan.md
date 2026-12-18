# Widescreen plan (checklist section 5), 2026-12-12

Status: steps 1 and 2 done 2026-12-12 (approved: 16:9 and 21:9 first). 2026-12-15, the owner chose: HUD option A2
(2D kept at 4:3 shape in the middle, `hud = center | stretch`), movies at 4:3 found by their file, loading screens
follow the HUD rule, culling: shots of outdoor levels first. Built 2026-12-15: steps 5 and 6 (see "Built 2026-12-15").

Found in step 1: the camera update fn 1c5700 builds the projection each game frame and copies it to cam+0x80 with
fn 109700 (return address 1c5780); VU1 reads x 1.0 / y 4/3 from there. Step 2: a hook on fn 109700 scales x by 3/4
(16:9) or 9/16 (21:9, 64:27; 4/7 until 2026-12-15) for cameras whose screen edges at cam+0x328..0x334 span 640x448 (checked in a RAM dump: x 0.75
and 0.5714 with the old 4/7, y unchanged). Each present carries the ratio its frame was drawn with (latched at the DISPFB flip).

## Where it stands

- Before step 2 (as written on 2026-12-12): `widescreen = 1` only presented the 4:3 picture stretched to 16:9.
- The runtime has entry hooks: `tools/recomp_ee.py` HOOKS puts `ee_hook(addr)` at the start of chosen EE
  functions (runtime/main.c); a hook can change arguments or run the function's job itself.
- Dave Mirra 2 (another engine, same runtime) got Hor+ from two hooks: the camera aspect when a camera is made,
  and the view-frustum builder (culling). Its notes: Dave Mirra `bmx2recomp/NOTES.md`, "Widescreen (2026-11-21)".
- MH2's EE code loads 4:3-type constants (0.75 = 0x3f400000, 1.33 = 0x3faa0000) in about 20 places
  (gen/code_000..006.c). (Step 2 found the projection copy instead: fn 109700 from fn 1c5700.)

## Steps

1. Find the projection (research, about half a day). Dump VU1 memory (`VU_DUMP`) at two frames where only the camera
   turns; the quadwords that change are the view-projection. Trace which EE function writes them, and which of the
   ~20 constant sites feeds its horizontal scale. Result: one function and one value.
2. Hor+ hook (small). Hook that function: scale the horizontal projection by 4:3 / target (0.75 for 16:9). Check A/B
   shots: same subject size, more scene at the sides.
3. Culling (unknown size). Find the frustum or visibility test (planes or a cone from the FOV) and widen it by the
   same factor, so nothing pops in at the new edges. Test at 32:9, where every cull bug shows. If widening changes
   gameplay (objects spawned off screen), keep gameplay culling at 4:3.
4. Picture shape (small). The GS frame stays 640x448, squeezed; the present stretches it to the chosen ratio.
   `widescreen` becomes `aspect_ratio = 4:3 | 16:9 | 21:9 | 32:9 | window` (16:10 and custom later).
5. HUD (about a day). The HUD is drawn into the same squeezed frame, so it stretches. Option A: in the renderer,
   pull 2D draws (sprites and flat 2D triangles, already told apart by the HUD-line fix) toward their nearest
   screen edge or the centre, with a "HUD at 16:9" choice for 21:9 and 32:9. Option B: hook the game's HUD layout.
   A is generic but guesses anchors; B is exact but game-specific work. The user's choice.
6. FMV and menus (small to medium). Movies and full-screen menus pillarbox at 4:3 (black bars); detect them by the
   movie stream (cdvd.c) and by full-screen 2D draws.
7. Test: every level and the menus at 4:3, 16:9, 21:9 and 32:9 with the test picker route, shots at both edges;
   1x and 4:3 output stays byte-exact.

## Decisions for the user

- Go ahead with steps 1 and 2 (find the projection, Hor+ at 16:9)?
- HUD: option A (renderer) or B (game hook)?
- Which ratios first: 16:9 and 21:9 (P0), 32:9 later (P1)?

Estimate: 3 to 6 working days in all, most of it in culling and the HUD.

## Findings 2026-12-15 (steps 3, 5, 6; nothing built)

Headless GS_SHOT runs (`--scale 1`, `gs_thread = 0`, fresh card, boot movies, road trip, Oklahoma City ride) at 4:3,
16:9 and 21:9, plus a scratch build with the 21:9 factor set to 3/8 (32:9) to make cull gaps obvious. The GS target
is the squeezed 640x448 frame; the pictures were stretched to the picture shape afterwards, as the present does.

- Culling (step 3). No hole or missing object at the new edges in 50 ride shots at 32:9 (Oklahoma City warehouse,
  frames 9500-14450). fn 1c5700 multiplies the view matrix (cam+0xc0) by the projection (cam+0x80, already scaled
  by the hook) into cam+0x100; if the game culls against that product, the cull is already wide. Not proven: the
  cull code was not traced, and outdoor levels (long sight lines, small props) were not shot.
- HUD and menus (step 5). Every 2D layer stretches: HUD text (score, time), menu panels and text, the loading
  screen (a full-screen 2D picture). Menus with a 3D room behind them get Hor+ in the room and stretched 2D on top.
- Movies (step 6). Boot movies and road-trip videos stretch to the full width.
  - The 3D camera keeps running during movies: the road-trip videos had a full-screen camera update at least
    every 3 frames; the boot movies too, apart from gaps of up to 271 frames. It stops during the game's own
    pause screen (a frozen 3D frame under the pause text, 502 frames without one).
    So "no 3D camera this frame" cannot find movies, and it would pillarbox the pause screen.
  - All 116 movies are `TRACKS\UI\*.PSS`, played through the CD stream (cdvd.c, `sceCdSt*`). The stream also
    carries the garage TV on the title screen (and music, per a cdvd.c comment; not measured), so a movie needs its file: the stream's start sector
    against a list of the full-screen movie files (the boot movies are found this way already, `g_boot_stream`).
    Which files are drawn full screen and which on a TV in the scene (likely `*STILL.PSS`, and the title TV) is
    not yet known.

## Built 2026-12-15 (steps 5 and 6) and the outdoor culling shots

- HUD and menus (gs_gl.c is_hud_draw, hud_k). A 2D draw is one that is flat (one Q, one depth) in the top 4096
  depths of the 24-bit range on the 640-wide frame: menus draw at 0xffffff, the ride's HUD at 0xfffff9-0xfffffe;
  the 3D stayed under about 0x260000 in the survey (menus, road trip, Oklahoma City, Boston, San Francisco). Its x is
  pulled toward the middle by 3/4 (16:9) or 9/16 (21:9). Left as they are: draws across the whole width, and tiles of
  a bar that touch an edge with the other tiles of their row (same top and bottom, 64 px at most; the challenge
  screens' letterbox bands are 128-px tiles). The squeeze is sent to the graphics thread in order with the draws
  (gsthread.c C_HUD) by gs.c gs_hud_update, from the camera hook and each vsync; none with `hud = stretch` or during
  a full-screen movie.
- Movies (cdvd.c ui_file_at, ui_full_movie; gs.c). Each CD stream start is matched to its file in \TRACKS\UI and
  logged ("cdvd: stream starts MATOKL.PSS ... a full-screen movie"). Full screen, by a list: ACTIVIS, RAINBOW, INTRO,
  CREDITS and the riders' road-trip videos (COR/JOE/KEV/MAT/MIK/NAT/RIC/RUB/SET/SIM + OKL/CHIC/LANG/LVEG/NORL/PORT/
  BOST/HAW/FIN). The city previews (OKLAHOMA.PSS ...) play on the bus windscreen in level select: drawn in 4:3 screen
  place (a sprite, a depth mask, the glass, and a scissor on the glass), they are pulled in with the 3D (2026-12-16,
  gs_gl.c is_scene_movie; before that the picture stuck out left of the bus). A locked city shows its *STILL.PSS
  (CHSTILL, BOSTILL, NOSTILL seen 2026-12-17), looped by a seek to its first sector each frame: on the same list.
  While a listed movie plays, frames are presented at 4:3 with side bars. A movie not listed is only stretched.
  Seen: the 3 boot movies and MATOKL full screen, OKLAHOMA, CHSTILL, BOSTILL and NOSTILL on the windscreen; the
  other riders' videos, CREDITS and BIGRAMP / DAYFLAT / HPH / KELLY / PARKLVL / TIKIBATL and the other *STILL files were not played.
- Loading screens: a full-screen picture drawn across the whole width, so it stays stretched (the text on it is 2D
  and keeps its shape).
- Culling at 21:9 (decision 4: shots first). Boston: no gap in 46 shots. San Francisco: sky missing at the left
  edge in 21 of 92 shots (up to 21 of 638 px, the clear colour shows); 16:9 has none; at 32:9 (scratch build) the
  gap is up to 15 % of the width.
- Sky gap fixed (2026-12-15, owner: "Fix it now"). San Francisco at 21:9 showed the clear colour (110,135,161) at the
  top-left above the cloud band. The clouds are a sky box (fn 1d2670 -> fn 1d0910 grid, fn 1d1800 visibility;
  fn 252190 -> fn 1d1ea0 draw): 6 faces of 4x4 cells, +y up, clouds on the top face and the upper half of the sides
  (the empty lower half, null texture pointers, is the blue under the band at 4:3 too: the game's own look).
  Proof of the drop (VU1 probe at frame 6400): the sky program (VU1 entry 0x0890 / 0x04d8 -> 0x0580, 0x0640)
  kicked the gap's strip of 8 vertices with ADC set on every vertex; all 8 had Q > 0, one projected past the GS
  coordinate range. Its triangle test (0x08c0: CLIP of the 3 vertices against cam+0x2a0, the guard band) drops a
  straddling triangle unless bit 0 of VU1 word 41.x is set, which calls the game's own clipper (0x2b80). The sky
  uploads 0x6 there (clipping off; other objects 0x845, 0x847 ...); at 4:3 no sky triangle reaches the guard band.
  Fix (runtime/vu.c sky_clip): with widescreen on, a run from 0x0890 / 0x04d8 with word 41.x = 0x6 (the sky; any
  other object with these flags too) gets bit 0, for microcode whose sky code (0x04d8-0x04f0, 0x0580-0x1530, 0x2b80-0x4000) hashes as in the set it was traced in
  (7079571abd2e2a9c; 8 recorded sets match; Hawaii's c5a8f260c721cff7 differs and is left as it is, logged once).
  The EE's own tests (face angle, corner clip flags) were not the cause (forcing them changed nothing).
  Checked (gamepad = 0, gs_thread = 0 unless noted): widescreen off 26 of 26 shots identical; clear colour at an
  edge in 92 shots each: San Francisco 21:9 21 -> 0, 16:9 0, Boston 21:9 0, Hawaii 21:9 0; San Francisco 16:9 kept
  frames 5000-7100 identical, then the route drifts (the clipper's VU1 work changes emulated timing), so the
  clipper ran at 16:9 too (some flags-0x6 triangle straddled; not shown to be the sky); with the graphics thread on, a VU1 run
  uses the ratio the EE had when it queued it (gsthread.c C_VIF1 / C_VU1; a toggle itself not tested in a run); window run on the Dell at 21:9 2x with the graphics
  thread on: no clear colour at the top-left (6 shots).
- Test traps found here: a gamepad on this PC is read by headless runs through XInput (PAD_SDL=0 falls back to
  it), so test mh2.ini files need `gamepad = 0` (MENU_TEST still reads slot 0 while the menu is open, pad.c pad_menu_buttons4); the camera's address and the route move when that happens.


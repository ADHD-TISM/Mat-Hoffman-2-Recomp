# Widescreen plan (checklist section 5), 2026-12-12

Status: steps 1 and 2 done 2026-12-12 (approved: 16:9 and 21:9 first). Steps 3 to 6 wait; the HUD approach is the user's choice.

Found in step 1: the camera update fn 1c5700 builds the projection each game frame and copies it to cam+0x80 with
fn 109700 (return address 1c5780); VU1 reads x 1.0 / y 4/3 from there. Step 2: a hook on fn 109700 scales x by 3/4
(16:9) or 4/7 (21:9) for cameras whose screen edges at cam+0x328..0x334 span 640x448 (checked in a RAM dump: x 0.75
and 0.5714, y unchanged). Each present carries the ratio its frame was drawn with (latched at the DISPFB flip).

## Where it stands

- `widescreen = 1` only presents the 4:3 picture stretched to 16:9. There is no 3D hook, so the view is not wider.
- The runtime has entry hooks: `tools/recomp_ee.py` HOOKS puts `ee_hook(addr)` at the start of chosen EE
  functions (runtime/main.c); a hook can change arguments or run the function's job itself.
- Dave Mirra 2 (another engine, same runtime) got Hor+ from two hooks: the camera aspect when a camera is made,
  and the view-frustum builder (culling). Its notes: Dave Mirra `bmx2recomp/NOTES.md`, "Widescreen (2026-11-21)".
- MH2's EE code loads 4:3-type constants (0.75 = 0x3f400000, 1.33 = 0x3faa0000) in about 20 places
  (gen/code_000..006.c). One of them is likely the projection's aspect.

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

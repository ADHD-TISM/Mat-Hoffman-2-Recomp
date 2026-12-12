# 2D layers, upscale artifacts and motion vectors (findings, 2026-12-12)

Checklist section 4, items 3 to 5. Nothing here is built yet.

## 2D layers and seams

How it was checked:

- Reference route (Oklahoma City session), fullscreen 3440x1440 window, `filter = smooth`, `gs_thread = 0`.
- Window shots (`GS_SHOT_WINDOW=1`) every 500 frames from frame 1500, at scale 1, 2, 4 and 8.
- Crops of the time menu (frame 3002) and the riding HUD (frames 5502 and 6002) put side by side.

What was seen:

- Fonts ("score", "time", "2 minutes", button labels): clean at every scale. No gaps between glyphs, no bleeding.
- Panels and buttons: no seams between tiles.
- HUD divider lines (under "score" and "time", menu borders): solid grey at 1x, dashed white at 2x and above.

Why the lines change:

- The HUD is drawn as GS sprites (class 3 in a `GS_LOG` dump) with bilinear 256x256 4-bit textures, STQ
  coordinates, and corners on half pixels (for example 39.5, 25.5).
- At 1x the bilinear tap of a thin line texture averages its rows into a solid line. Above 1x the texture's own
  dotted art shows.
- Test: sampling every sprite at the point the 1x pixel samples (a shader snap per S x S block) made the fonts
  look as at 1x, but the lines stayed dashed. A sprite edge on a half pixel covers a different set of 1x pixel
  blocks above 1x, so coverage matters as well as sampling. The experiment was not kept.

Next step, if wanted:

1. Snap sprite corners to the 1x pixel grid with the GS rounding rule above 1x, then sample at the 1x point.
2. Compare the line crops at 1x, 2x, 4x and 8x again.
3. Offer it as a setting: it trades the sharp HUD text above 1x for the PS2 look. That choice is the user's.

## Motion vectors from VU1 output (for FSR 2/3, DLSS, XeSS: P2)

Facts:

- The GS side only gets 2D vertices (x, y, integer z, colour, STQ). There is no w, model or world data.
- Transformed vertices exist next to their inputs only at XGKICK (`vu.c` `vu_xgkick`, on the VU stage thread).
  With the graphics thread on, the packet then goes into a ring as raw bytes and the producing run is lost.
- Possible batch keys: VU1 program hash and entry, VIF1 TOPS/BASE/OFFSET, UNPACK destination and format.
  The EE source address of the VIF1 data is not kept (it is copied into the ring).
- Where the camera matrix sits in VU1 or EE memory is not known.

Methods:

| Method | Needs | Cost | Fails on |
|---|---|---|---|
| a. Key batches across frames, subtract last frame's positions | a per-run record in the VU stage, the key carried to the GS stage | low CPU | one program drawing many objects, skinning, LOD, objects appearing |
| b. Re-run the VU1 program with last frame's matrices | the matrix addresses per program, per-object keying as in a | about 2x VU1 time | animated input data |
| c. Camera only: depth plus previous and current view-projection | the camera matrix | very low | moving objects, particles; GS Z is a game-specific scale |

Rendering side:

- A motion target per render target; today's draws use dual-source blending, which allows only one colour
  output, so motion needs its own pass.
- FSR 2 needs sub-pixel jitter on 3D scene targets only, not the HUD, masks or targets the game reads back.

Estimate: 2 to 4 weeks for the static world plus camera; much more for the rider and skinned meshes. Risk:
PS2 effects (alpha blends, particles, feedback, read-backs) break temporal accumulation.

First measurements (no rendering code):

1. Per frame on a fixed camera path, log (program hash, entry, vertex count, first vertex) at XGKICK. Count how
   many keys repeat frame to frame and how much of the screen they cover.
2. Diff VU1 memory (`VU_DUMP`) between two frames where only the camera moved, to find the view-projection.

Recommendation: do not build until the user decides; measurement 1 shows whether method a is worth it.

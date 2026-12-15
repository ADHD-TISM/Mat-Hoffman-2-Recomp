# Mat Hoffman's Pro BMX 2 (PS2, SLUS-20335) static recomp — working notes

Layout (all inside `rea\Mat Hoffman's Pro BMX 2 (USA)\`): the `.iso`, `disc\`
(extracted with `tools/isoextract.py`), `mhrecomp\` (this project), `shots\`
(test screenshots). Runtime and tools were copied from the Dave Mirra 2 project
(`rea\Dave Mirra PS2\bmx2recomp`, skill `ps2-static-recomp`) on 2026-11-22 and
adapted. Git repository: the game folder (remote ADHD-TISM/Mat-Hoffman-2-Recomp).

## Build / run
    sh regen.sh        # EE ELF -> gen/*.c (passes --extra extra_ee.txt --code 42bf00-432980)
    sh build.sh        # -> build/mh2.exe
    build/mh2.exe --turbo --no-window --frames 900 ../disc
    python -I tools/recomp_iop.py ../disc/PS2SOUND.IRX ps2sound 80000 gen_iop
`SECS=500 sh tools/iterate.sh 40 --turbo --no-window --frames N` adds missing
EE entries. Screenshots: `GS_SHOT=<absolute path, forward slashes>`
`GS_SHOT_EVERY=N` then `SHEET_DIV=2 python -I tools/sheet.py out.png COLS *.ppm`
(the game changes the working directory, so a relative GS_SHOT fails).

## State (2026-11-24)
Scripted runs: boot movies, title, menus, rider select, the road trip
videos. Oklahoma City in Road trip: a full 2:00 run, results, "back to bus"
and the next run. Session, Free ride and 2-player Horse load and ride
Oklahoma City. Chicago (Road trip, reached with MH2_UNLOCK) loads and rides.
Saves: road trip and results-screen saves, boot autoload restores the career
(see Saves). Sound plays (checked by RMS on SPU_WAV, not by ear). Real time:
Oklahoma City 53 slow frames in 7200; Chicago 45 in 12540 with 10 audio
underruns after the speed work. 41 VU1 programs recompiled, VU_CHECK clean.
Hand play by the user started 2026-11-23 (found 0x119a40 and 0x26eea0, both
fixed). Not yet tried: the other 6 cities, secret levels, park editor, most
of multiplayer. Widescreen: no 3D hook then (2026-11-24); Hor+ since 2026-12-12
(see Widescreen Hor+).

Scripted route (turbo, vblank numbers): `3600:start` skips the intro video,
`3900:start` leaves the title, then X every 250 frames from 4300 walks road
trip -> rider -> save prompts -> video -> Oklahoma City (riding by ~9500).
Holding `up` rides. With the movies skipped earlier: Start at 1700/1900/2100
reaches the main menu by ~2300.

## What differs from Dave Mirra 2 (all fixed in this tree)
- ELF has no section names: text = start of segment to the last `jr ra`
  before the first 64 KB block without one (recomp_ee.py, eedis.py). C++ static
  initialisers live at 0x42bf00-0x432980 (`--code`).
- recomp_ee.py: the zero register is now `0ull` in 64-bit expressions.
  `0 << 56` on an int is undefined, clang dropped the store, and the game's
  snprintf lost every `%s` (file names came out empty).
- recomp_ee.py: C++ thunks (`j fn; nop` padded to 16 bytes, reached only
  through vtables) count as entries when a data word points at them. Without
  this 35 entries were missing; Session and Free ride crashed on load with
  "call to unknown address 00119a40". Road trip, Session, Free ride and
  2-player Horse all reach Oklahoma City with it (2026-11-23).
- Stock Sony libcdvd: `runtime/cdvd.c` is cdvdfsv at RPC level (read, search,
  S commands). The game has its own file table at 0x3f0da0 (982 entries,
  `tools/filetable.py`), so it only uses sceCdRead. N command 9 (streaming,
  probably the PSS movies) is NOT implemented.
- loadfile version must read "2430" or libkernel refuses every module.
- libkernel 2.4 kernel patches: syscalls 0x5a/0x5b/0x83 ignored, 0xfc-0xff
  mapped to the HLE alarm calls (kernel.c).
- hw.c: a 64-bit store to GS CSR spilled into the PMODE slot (display off);
  64-bit CSR reads now apply FINISH from the graphics thread; a CSR.FINISH
  spin waits for the graphics thread (gst_sync) instead of burning emulated time.
- kernel.c: chained interrupts are delivered at once (was 8 per event, the
  rest at the next vblank). The game takes one VIF1 interrupt per texture
  (FLUSHA with the i bit, handler fn 2282b0 uploads the next texture), dozens a
  frame; without this each frame showed a partial scene with wrong textures.
- hw.c: timer overflow / compare interrupts (INTC 9+n). The game counts
  timer 0 overflows (fn 2112f0) for its clock. The frame limiter counts GS
  VSINT interrupts (INTC 0, fn 22f510).
- iop.c: thevent, ioman (disc files), sifcmd 19-21 (GetNextRequest /
  ExecRequest), libsd 21-27, sysmem 6-8, thbase 34; heap 0xb0000-0x1bffff.
  sif.c: IOP heap for the EE with real frees at 0x1c0000.

- cdvd.c: sceCdSt* streaming (N command 9) for the PSS movies and the garage
  TV; without it the title ignored Start (it waits for the stream).
- vu.c: the clipping flag has its 4-instruction latency (clip pipeline in
  vu_t, ticked per pair, carried across recompiled chunks). The game's VU1
  clipper does three CLIPs then three FCGETs to read the three states; with
  instant flags every triangle crossing the screen edge was dropped (grey
  wedges). MAC/status flags still have no latency.
- iop.c: IOP heap with real frees (first fit); PS2SOUND reallocates its
  stream buffers per level.
- VU1 recompile: `VU_RECORD=<abs dir>` run, merge into gen_vu/ (new .bin and
  .pcs are copied, entries of a known .pcs are added to it, never replaced:
  the recorder lists only the entries that missed), add 0580 to every
  .pcs (a JR target the recorder does not see), `python -I tools/recomp_vu.py
  gen_vu/vu1_rec.h gen_vu/vu1_*.bin`, build (vu.c ~3 min). Other levels will
  bring new programs ("not recompiled, interpreting" in the log): record again.

## Launcher (2026-11-23)
`launcher/mh2launcher.py` (copy of the Dave Mirra 2 launcher, game names
changed): reads SLUS_203.35 and PS2SOUND.IRX from the user's image, runs the
recompilers (`--code 42bf00-432980`), rebuilds the VU1 snapshots from
`vu_recipe.json`, compiles into `work/`, puts mh2.exe + mh2.ini in `game/`,
and starts it with `--image <iso> <game folder>`. Root = the repository folder;
the disc image goes in `Mat Hoffman's Pro BMX 2/` (the old name `Mat Hoffman 2/`
still works) or is chosen on the Build tab.
`sh launcher/build_exe.sh` makes `Mat Hoffman's Pro BMX 2 Launcher.exe` (PyInstaller).
After recording new VU1 programs: `python -I tools/mkvurecipe.py gen_vu
vu_recipe.json ../disc/SLUS_203.35` (all programs so far are inside the ELF).

## Speed (2026-11-23, third session)
Real time in Chicago, no window: 2389 frames over 17 ms and 347 audio
underruns -> 45 and 10. Three changes:
- Early FINISH (gsthread.c, hw.c): the game ends each frame with a GIF path 3
  packet writing FINISH and spins on CSR. That spin used to drain both
  graphics stages (gst_sync): the EE waited 55 s of ~100 s. The EE now counts
  the FINISH writes it queues on path 3 and answers the spin at once; the GS
  stage swallows its own post for those. GS_EARLY_FINISH=0 turns it off. The
  EE may now run up to the frames-ahead limit (2) ahead of the screen.
  It answers only a spin that follows a CSR FINISH clear (hw.c g_fin_armed),
  so a spin on another CSR bit cannot use up a queued FINISH. Repeatable
  runs: if the GS stage already reached the FINISH before the 4th read, the
  normal post is seen earlier; runs matched on this machine, but a much
  faster host could still drift.
- Texture cache (gs_gl.c): the game uploads its textures again every frame
  with the same bytes. A hash of the source blocks skips the decode and the
  GL upload when unchanged (214k decodes -> 11k on the Chicago route).
- Row functions gs_read_row / gs_write_row (gs_mem.c) for T4/T8/CT16:
  uploads, decodes, local->local and target uploads no longer call the
  per-pixel functions (output checked identical, 16 frames).
- hw.c: the CSR spin rule no longer depends on whether the graphics thread is
  idle (it made scripted runs drift with host speed); two runs now match.

## Level crawl (2026-11-23)
`MH2_UNLOCK=1` (testing only; hook on fn 125040 in main.c) zeroes the fame
each road trip city needs. Route to Chicago: Start at 1700/1900/2100, X at
2600/2800 (road trip, rider), `right` at 3100, X every 200 frames from 3500,
`up` from 9100. Other cities stay locked on a fresh save (they need the
previous city's progress); free ride levels too. Found and fixed:
- recomp_ee.py: C++ thunks reached only through vtables (`j fn; nop`
  padded) and an empty `jr ra` right after a tail jump are entries now (42
  were missing; Session/Free ride crashed at 0x119a40, Chicago at 0x3232a0).
- 19 more VU1 programs (41 in gen_vu).
- Known, harmless so far: "vif1: unknown command ad6bad6b" once, at X on
  the results screen (also before these changes); libmtap version warning.
Developer build with an own clang: set MH2_CLANG. Update tab downloads need a
GitHub release of ADHD-TISM/Mat-Hoffman-2-Recomp (none yet).

## Saves (2026-11-23)
Tested on an empty card in work/mctest (run dir with SLUS_203.35, --image):
- Boot autoload: "Loading data...", reads BASLUS-20335BMX (3412 + 4-byte
  checksum) and C0 (8088 + 4), probes C1-C8. Works.
- Road trip start creates both saves; the results screen saves with circle
  (then X = yes on "overwrite the previously saved data").
- Round trip: run 1 set two career words (C0 +0x658 = 13, +0x12f8 = 11).
  After a boot with that card the game's career block at EE 0x8dd914 holds
  13 and 11 (0 with an empty card), and a run without riding saved them
  back unchanged.
- mc.c GetDir: flags != 0 ("next") now continues the previous listing; it
  used to restart. The game only uses single calls so far.
Fresh-card route: Start 3600/3900, X every 250 from 4300 to 11800 (the ride
starts on an X at the challenge screen, ~frame 17300), then up held with X
and circle taps; results ~25000.

## IOP wake-ups (2026-11-25)
kernel.c recompute_next overwrote the deadlines sif_poll set, so a
PS2SOUND DelayThread (e.g. 100 us) slept until the next unrelated EE event.
recompute_next now includes iop_next_wake() (iop.c), the earliest delayed
IOP thread. Calling recompute_next before sif_poll instead (keeping all of
sif_poll's requests) stalled the boot: the EE re-bound sids 12346/23456/
34567 forever after the 34567 bind. Delay deadlines alone are not the cause
(boot fine with them); which other sif_poll request causes it was not found.
Real time Chicago: 37 slow frames, 13 underruns (before 45 / 10).

## Scan of 2026-11-29
- sif.c: mtapman sceMtapGetModVersion (sid 80000905) answers 3.0; libmtap
  3.0 failed sceMtapInit on 0.0 ("Module version mismatch"). Other mtapman
  calls answer zeros (no multitap). An RPC with no handler is logged once per
  server and function; a full reply queue (64) is logged.
- recomp_ee.py: C.EQ/C.LT/C.LE compare through fpu_in (PS2 float rules for
  subnormals and NaN patterns loaded from data). 5740 compares.
- Tested: 2-player split screen with a second pad (PAD2_SCRIPT) rides
  Oklahoma City; Horse with one pad still works.

## Scan of 2026-11-29, second pass (sound, log)
- vu.c logged "VU1 code ... runs recompiled" at every program change, about 8
  lines a frame (24556 lines in one play log). Each program is now reported
  once. A 12000-frame Chicago run logs 186 lines, was about 95000.
- Static check: every MMI and VU0 macro opcode in gen/*.c has a case in mmi.c
  / vu0.c (the 45976 "PADDUB" hits are data decoded as code).
- Sound, measured on the Chicago route (--log-spu 2, SPU_WAV):
  - PS2SOUND.IRX: menu music is three looping voices (GLOBAL/AUDIO/GROOVE_L,
    GUITAR_L, SYNTH_L .VAG, 22 kHz); level music is ADPCM streamed into two
    stereo voice pairs (halves at 15020/18020/1b020/1e020, refilled through
    sceSdVoiceTrans); block transfer is used for movie sound only.
  - The EE sends sound commands in batches of 17680 bytes to servers 12346
    (fn 32) and 23456 (fn 33) in turn; 34567 loads samples (fn 5/15/16) and
    runs streams (26/27/28 start, 31 poll, 30 stop).
  - Registers used: VOLL/VOLR (never sweep mode), PITCH, ADSR1, SSA, KON,
    KOFF, VMIXE. Not used: ADSR2, PMON, NON, LSA, IRQA. So noise, pitch
    modulation and volume sweeps are not needed.
  - Reverb: sceSdSetEffectAttr asks for mode 7 (echo) depth 32767, then the
    game sets EVOLL/EVOLR to 0 and never changes them, so the effect return
    is silent on a console too. iop.c now logs every effect-attribute call.
  - The game writes ADSR1 with entry 0x300 | voice (no shift, no core bit), so
    it lands on another voice. That is the game's own behaviour.
  - 85 key-ons, 0 underruns; 1145 clipped samples in one 5 s window at the
    level start, none elsewhere.
- exec_request's log line (--log-sys 1) carries the frame number.
- Removed the dead ZAUDIO_HLE switch (old game).
- PAD_SCRIPT holds the buttons of an entry until the next entry. A route
  needs a release entry after each press ("1700:start,1710:,..."); without
  it the game sits at the title screen and every later measurement is wrong.

## Level select and the Boston fault (2026-11-29)
Level select cheat (the game's own): at "Press Start" press Square, Right,
Right, Triangle, Down, Square. The level map then shows the routes open (white
instead of red). It opens levels in Session / Free ride, not in Road trip.
Scripted (vblank numbers, each press 8 frames, then a release entry):
Start 1700, 1900; the six code buttons from 2250 every 24; Start 2500; Down
2750 (session); X 2950, 3150, 3350 (session, time, rider); Left/Right from
3600 every 30 on the level select screen; X every 200 from 4100; riding by
~4700. Right x1 Chicago, x2 Boston; Left x1 Las Vegas, x2 Los Angeles, x3
Portland. More presses stayed on Boston / Portland (list end or my timing).
GS_SHOT file numbers run ahead of the script's frame numbers.
- Loaded and ridden in Session: Oklahoma City, Chicago, Las Vegas, Los
  Angeles, Portland: no missing code, pictures correct.
- VU1 programs not yet recompiled ("not recompiled, interpreting", slow):
  Chicago session 835bd9121dfd90b1; a2bb5c82d9914659 (all new levels);
  Las Vegas 7079571abd2e2a9c bc464eadc256a021; Los Angeles bd27314b4eb0e804
  db05bd0f19404f84; Portland 2413c65182213362 7079571abd2e2a9c
  bc464eadc256a021 36eb699628b4713d c0ad1b26656a1a68. Record with VU_RECORD
  and add to vu_recipe.json. Do not record in Boston (see below).
- BOSTON IS BROKEN: black sky, a strip of large font glyphs along the top,
  HUD partly overdrawn. Same with VU_INTERP=1, so not the VU recompiler.
  Trail so far:
  - An effect object (at 017d2a40 in the scripted run; 334 and 6012 in its
    fields) has a particle buffer of 6012 x 3 = 18036 qwords at 01874900. Every
    second frame fn 2ec140 writes its DMA tag (ref, qwc 0x4674, ra 2ec358) and
    fn 221bd8.. links it into the VIF1 chain (ra 221d0c).
  - At DMA time that buffer does not hold VIF packets: it holds unrelated
    live data (small ints, pointers 017bxxxx, then MPG microcode uploads).
    VIF1 parses all 72144 words: pointers decode as STCYCL (the last one
    leaves CL 24 / WL 35 for the rest of the frame; other levels run 4/4), and
    the MPG commands in the junk reload VU1 programs (Boston's "new" programs
    69b08200757e5fa6, a17b4b9d46dc8b56 are probably products of this).
  - The sky program (12923f0f1a87d1f2, entry 0x80) kicks a fixed packet at VU
    address 0x25; in Boston 0x24-0x27 hold 127.0 rows instead, so the sky
    keeps the previous texture (the HUD font) and colour 0.
  - Not found yet: why the buffer holds other data. Candidates: the fill
    routine (fn 2ec470, the MMI code whose PMFHL/PMULTH cases were added
    untested) writes elsewhere or not at all; or the buffer pointer is
    wrong (allocation / heap top differs from a console).
  - Also seen: the same object renders to 0x2300 (inside the main Z buffer)
    and copies 20x334 / 4x334 strips there with local->local, psm 0x30.
- Dead end: swapping the level folder in the game's fopen (fn 1dd4b0) to
  load a locked level in Oklahoma City's place. The game crashes on the
  mismatched tables (call to 003fd700); removed again.
- New switches: LOG_VIF_LEVEL=<n> with LOG_GS_FROM=<frame> turns VIF logging
  on late; with VIF logging on, hw.c logs every VIF1 DMA chain tag ("dma1:").
  A watch build: `touch runtime/ee.h; OPT="-O2 -DEE_WATCH" sh build.sh`, then
  EE_WATCH=addr:len logs every store with the frame and ra.

## Boston: GS read-back (2026-11-29, later)
Cause of the Boston fault: the water uses the GS as a calculator.
- Every second frame the game draws into an off-screen target (FBP 2300, FBW
  6, Z at 2c00, inside the main Z buffer's memory): 13 perspective quads
  blend wave textures into R, G, B over x 0-57, y horizon-333, and write Z =
  q * 2^23 (reciprocal distance). 1-pixel columns at x 120-130 hold constant
  colours that are VIF codes (6e28c04e, 6c05c076, 17000000, 10000000).
- Local->local transfers build rows of 72 pixels in the Z buffer memory:
  code, 20 px colour, 20 px colour (x 60+), code, 20 px of Z, codes.
- Three local->host transfers (72x336, PSMZ32) read them into a buffer of
  6012 x 3 qwords (slots of 334 rows, each read is 336), which the next frames
  send down VIF1 as a ref: each row is UNPACK V4-8 x40, UNPACK V4-32 x5, MSCNT.
What was missing, now added:
- gs.c local_to_host + gs_readback, hw.c: DMA channel 1 towards memory
  (normal mode, DIR 0) delivers the pending read-back.
- gs_gl.c gsgl_sync_z: GPU depth -> local memory for a Z-format transfer
  source (per column: columns last written by a transfer are kept).
- gs_gl.c gsgl_sync_vram_exact: transfer sources are read at the GS sample
  point (top-left sub-pixel at scale > 1), not through the nearest blit.
Result: sky, level and HUD are correct; no junk reaches VIF1 (CL/WL stay
4/4). STILL WRONG: the water surface draws as long diagonal sheets. Checked:
codes exact, Z linear and exact (857 at half a row below the edge), horizon
row uncovered. Not explained: the second colour block (source x 60-117) is
only cleared (80000000) in strips 0 and 1; nothing in the frame draws there.
Next: find what should fill x 60-117 (a second quad set with another
XYOFFSET / context?), and read the VU1 program that eats the rows (data at
0x4e and 0x76 + TOPS). Boston's extra VU1 programs must be recorded again.
The lens-flare style 16x16 Z probes (main Z buffer) now get real depth.

## Boston water: what was ruled out (2026-11-29, last pass)
- Dropping the 18036-qword ref (test hack in hw.c, removed) gives a correct
  Boston without a water surface: the diagonal sheets are the water program's
  own output, nothing else is wrong in the level.
- The water program is VU1 code 69b08200757e5fa6 (entries 0000, 0020, 0c80;
  each row's MSCNT resumes at 0c80; idle loop at 0d18). It is interpreted.
  It chains DIV and ELENG without WAITQ/WAITP (mulq + div in one pair, eleng,
  eleng, mfp), so it depends on exact Q/P pipeline timing and on FDIV/EFU
  stalls. Divide by zero already gives +-max.
- Tried and reverted: making a new EFU operation commit the pending P (as
  q_set does for Q). No change in the picture, not verified, so not kept.
- Register trace of the off-screen pass: FRAME 2300/6, XYOFFSET x 1887 for
  the 322-wide clear, then x 2019 with SCISSOR 0-57 / 0-58 for the 58-wide
  clear and all 13 quads. Nothing is drawn at x 60-117 (second colour block).
- Boston needs 11 VU1 programs that are not in the recompiled set:
  12923f0f1a87d1f2 405faa12707c452b 681dc759a4082814 69b08200757e5fa6
  739e7ffc5c4103b9 7858688619b89aa5 a130777d46c12e97 a17b4b9d46dc8b56
  a2bb5c82d9914659 d683c32f70c1ef0a ffa9085dfe00dd46.
- Next ideas: trace one row through 69b08200 (inputs at 0x4e-0x7a, outputs
  kicked from the three buffers named at 0x43-0x45) and check the first
  vertex by hand; model the FDIV/EFU stall cycles in the Q/P pipeline; check
  the instruction-pair timing of MFP against P latency.
- Scripted Chicago runs of one build now differ in 2 of 11 screenshots (rider
  pose a frame apart). Not investigated; they were 11 of 11 before 02d0829.

## Boston water fixed: FDIV / EFU stalls (2026-11-29, Codex diagnosis)
The VU interpreter counted instruction pairs and did not model the stall a
new FDIV or EFU operation, or WAITQ/WAITP, causes while one is running. In
the water program (69b08200757e5fa6) the second ELENG at 0x0568 replaced the
pending P of the one at 0x0528, MFP at 0x0578 read a stale P and DIV at
0x0588 used it; the missing stall at WAITP (0x05d8) also left the pending DIV
behind schedule. vu_core.h now has vu_scalar_interlock (a DIV/SQRT/RSQRT
start advances both pipelines by the Q time left, an EFU start by the P time
left minus one) and vu_scalar_tick, called from VU_PAIR_G, VU_PAIR_PLAIN and
vu_interp_state; efu() keeps a P that is one cycle from done.
Checked: Boston water is flat with reflections and the sky is clear in 6
screenshots (frames 5000-7500); Chicago with VU_CHECK=1: 16971744 recompiled
runs checked, 0 mismatches, picture correct. Not checked against a console.
Still open for Boston: its 11 VU1 programs are interpreted (slow).

## 61 VU1 programs (2026-11-29)
Recorded in Session mode in Chicago, Boston, Las Vegas, Los Angeles and
Portland (9500 frames each, riding with a jump, a trick and turns): 20 new
programs, and 9 known ones gained entry points. gen_vu holds 61 .pcs,
vu_recipe.json 61 snapshots in 674 pieces, all found in SLUS_203.35.
VU_CHECK=1 over 8000 frames per level: 78.3 million recompiled runs, 0
mismatches, no program interpreted. Boston in turbo: frames over 25 ms went
from 1475 to 81 of about 8000. New Orleans and the secret levels are not
recorded (not reached yet).

## Level list of the cheat (2026-11-30)
With presses 70 frames apart: Right x3 and x4 stay on Boston, Left x4 and x5
stay on Portland. The level select cheat opens exactly six levels in Session
mode: Portland, Los Angeles, Las Vegas, Oklahoma City, Chicago, Boston. New
Orleans and the secret levels need road trip progress (or another unlock).
All six ride with correct pictures, no interpreted VU1 program and no error
in the log (build of 59ce861).
tools/sheet.py dropped leading pixel bytes that are ASCII whitespace until
336298e: any "green" or "purple" frame on a sheet made before that is the
tool, not the game.

## Boston speed (2026-11-30)
Real time, 7540 timed frames, Session route, build of 59ce861:
- window, no capture: 18 frames over 17 ms, 8 over 25 ms, none over 50 ms;
  the EE waited 4.9 s in full syncs after frame 5000 (about 1.9 ms a frame,
  the GS read-backs);
- no window: 26 over 17 ms, 12 over 25 ms;
- Oklahoma City in a window for comparison: 35 over 17 ms, 1 over 25 ms.
The "500 of 8940 frames over 17 ms" of the earlier window run was the cost
of GS_SHOT with GS_SHOT_WINDOW (window capture), not of the game.

## Debug aids added
- `ee_backtrace()` (cdvd.c): return addresses found on the guest stack.
- `recomp_ee.py --bbtrace ADDR`: logs every block of one function
  (`ee_bb` in main.c, `BB_FROM` / `BB_TO` frame range).
- HOOKS in recomp_ee.py: `ee_hook` logs a0-a3 and ra at function entry.

## Next steps
1. Hand play test by the user (keyboard: arrows, Enter = Start, K/Space = X).
2. Reach the other 6 road trip cities and the 4 secret levels (Austin,
   Daytona, SF, halfpipe, Hawaii): needs their unlock flags found (only
   Chicago opens with MH2_UNLOCK). Saves: done, see Saves.
3. Codex review findings: MSKPATH3 is not modelled (not needed so far: the
   game syncs textures with VIF1 interrupts). Done: GS register reads above
   0x12001000 return 0 (hw.c); disc image layout, see "Soak and disc image".
4. Leftovers from the old game: menu.c texts,
   widescreen hooks.
5. Done 2026-11-23: runtime/vu_core.h holds the VU types, register files,
   inline helpers and VU_PAIR macros; recomp_vu.py writes one
   gen_vu/vu1_rec_<hash>.c per program (vu1_rec.h keeps the table). A full
   launcher build (translate + compile) is 1 min 17 s, was ~9 min.
6. Known game names: 1dd4b0 fopen, 1dd6a0 fread, 1dd380 file table entry,
   1dd540 CD read, 36b940 snprintf, 36a950 printf core, 3a0d00 strlen,
   22ff60 end of frame / swap, 230870 display registers, 20f370 pad poll.

## MH2_UNLOCK level picker (2026-11-30, testing only)
`MH2_UNLOCK=1` draws a picker over the Session map (main.c ee_hook, menu.c).
Left/right step 1, up/down step 2, X rides, Triangle closes it. Order: Oklahoma
City, Chicago, Los Angeles, Las Vegas, New Orleans, Portland, Boston, Hawaii,
Daytona, San Francisco, Austin, Halfpipe (track IDs 0-10 and 14).
- The ID is written at game +0x48 when the map's input handler (fn 2a6e90)
  calls the folder resolver (fn 1251f0). The handler calls it from 11 places;
  any of them that Session mode can reach commits (one Hawaii path runs only
  with game mode 0). Any other resolver call closes the picker and logs it.
- WARNING: IDs 8, 9, 10 and 14 are past the game's eight Session slots. The
  game's tables for results, fame and unlock flags hold 8 entries. Do not save
  to the memory card after riding one of these levels.
- Scripted route: finish the picker presses before the first X. An X at frame
  4100 with presses 70 frames apart from 3600 commits after 8 presses; this
  made four "positions" load the same level in the first survey.
- Survey 2026-11-30: `right` x 0..11, 10,000 frames each, VU_RECORD: all 12
  levels load. 13 new VU1 programs (Hawaii 2, Halfpipe 3, Portland 7, Boston
  1) and 4 gained entries: 76 programs, recipe 850 pieces. Same 12 runs with
  VU_CHECK: 222.7 million runs, 0 mismatches, nothing interpreted.

## San Francisco freeze: a SIF packet overwritten (2026-11-30)
One scripted San Francisco run stopped at a fence (timer at 1:51, picture
frozen, vsyncs still counted). Its exit dump: main thread waiting on sema 8
with count 0, called from SifCallRpc (fn 38eac0, WaitSema at 38ec70): an RPC
reply from PS2SOUND never arrived. 60 later runs of the same route did not
freeze; identical runs differ in the picture at that frame, so it is timing.
- Cause found in the code, not caught live: kernel.c clears the DMAC channel 5
  flag before it runs the EE's SIF0 handler, and events (sif_poll) fire inside
  the handler. sif.c took "flag clear" as "packet read" and copied the next
  packet into the EE's single receive buffer. If the handler had not copied the
  first one yet, that packet (here an RPC_END) was lost.
- Fix: sif_poll holds the next packet while the EE's channel 5 handlers run
  or are due (kernel_sif0_busy: also covers a handler still pending after the
  game cleared the D_STAT bit itself, as its SIF set-up code at 38dc00 does).
  After the handlers return, kernel.c asks for an event 4,000 cycles later so a
  held packet does not wait for the next vblank.
- The exit report counts real holds only (a packet was ready and the old code
  would have delivered it): "sif: N packets delivered to the EE, a ready packet
  held back M times". 13 runs of 7,000 to 8,000 frames (12 levels and one
  normal Session run), about 56,000 packets: M is 0 in 12 runs and 1 in Boston.
  So the dangerous case is rare, which fits a freeze seen once.
- Not proven: that this window caused that freeze. If a level stops again with
  the main thread on sema 8, look at the IOP side (a PS2SOUND handler that
  does not return).

## Checks in a real window (2026-11-30)
- MH2_UNLOCK picker, real time, window captures: the panel draws over the
  Session map, the highlight follows `right` x 9, X loads San Francisco, the
  panel is gone on the loading screen.
- Real time, no audio, 8,000 frames, slow frames (over 17 ms) inside the ride:
  San Francisco 2, Hawaii 0. Whole run: Austin 2, Halfpipe 1. Slow frames in
  boot, movies and menus vary with host load (37 to 448 between two runs).
- Still open in gs_gl.c, both conservative and not met by this game: a Z buffer
  whose render target was evicted is not downloaded before a transfer reads it;
  the Z extent for 16-bit Z formats is over-estimated (ztarget has no format).

## Soak and disc image (2026-11-30, evening)
- Soak: tools-free script (PAD_SCRIPT with a new pad state every 60 frames:
  pedal, jump, turns, tricks), turbo, 20,000 frames, all 12 picker levels. All
  exit 0. Each run rides a full 2:00 session, shows "run results" and starts a
  second session; tricks land and score. That holds for IDs 8, 9, 10 and 14
  too (the results screen draws; saving after them stays untested and unsafe).
  119,837 SIF packets in the 12 runs, 0 held back; 1 hold in a 12,000-frame
  San Francisco trial.
- Disc image layout: cdvd.c, iop.c and the launcher each guessed .iso or raw
  .bin from the file size, with three different rules. A raw image of 128 x N
  sectors divides by 2048 and an .iso of 147 x N sectors divides by 2352. Now
  all three look for the volume descriptor (1, "CD001") at sector 16 at the
  three possible offsets (cdvd_layout in cdvd.c; Image in mh2launcher.py).
  Checked: the launcher refused a 147 x 20 sector .iso before and reads it now;
  a raw MODE2 copy of the disc with 128 x 17,313 sectors did not boot on the
  old build (47 frames) and now reaches the menu with the same picture and the
  same VU1 run count as the .iso.
- An image with no volume descriptor: the runtime exits with "is not a game
  disc image" (it used to guess from the size and fail later); the launcher
  refuses it too. gsgl_sync_z reads the rows drawn by any target that shares
  the Z texture, the same rule as gsgl_vram_written.
- Hand playtest by the user (2026-11-30, game\mh2.exe at 9be46ee, MH2_UNLOCK,
  low volume): reported "all good". No list of the levels ridden was given.
  Its log (60,646 frames, 118 over 17 ms) shows 4 VU1 programs that are not
  in gen_vu and ran interpreted: f75b7e19549cb6fd, 62522d7bafa82b87,
  5bc6b8456e803343, e646c86c38cdbba4, and two unrecorded entries (1090, 2138).
  The scripted surveys never reach them (one rider, Session, no menus beyond
  the map). Done: see the next two sections.

## 87 VU1 programs: Road Trip, Multiplayer, a hand recording (2026-11-30)
- The mode menu has four entries (it wraps): 0 Road Trip, 1 Session, 2 Free
  ride, 3 Multiplayer. All surveys before this one used Session only.
- Hand run by the user with VU_RECORD: 7 new programs (5bc6b8456e803343,
  62522d7bafa82b87, 7adf8ac27a16318f, 7bc05b20cfffe21c, a13d67a1bd0bc9b3,
  e646c86c38cdbba4, f983185084da6374). Where in the game they run is not known.
- Scripted (mode menu `down` x N, then X every 200 frames): Road Trip gives
  f75b7e19549cb6fd and the entries 1090 (aaba90026769be9d) and 2138
  (c7f551566c27d28c); Multiplayer gives 27eab1cf8930d70d, 97a3be677ef4000e,
  a47b07a2aa0e8e18. Total 87 programs, recipe 981 pieces.
- VU_CHECK, 20,000 frames: Road Trip 35.1 million runs, Multiplayer 38.8
  million runs, 0 mismatches, nothing interpreted; the 4 scripted programs ran
  recompiled. The 7 programs of the hand run were checked on 2026-12-01: the
  busy-input soak reaches them (Oklahoma City 3, Chicago 4), 83.4 million
  checked runs, 0 mismatches.

## VU1 closures: compiled code without a recorded snapshot (2026-12-01)
- Finding: a soak with busy pad input (soak script: a new pad state every 45 to
  75 frames, tricks, crashes, a second session) kept meeting new VU1 memory
  images: 76 -> 87 -> 104 -> 121 programs in three rounds, no end in sight. The
  recipe shows why: all images are built from 112 fixed pieces, each always at
  the same address, in many combinations.
- A run from entry E executes only the pairs reachable from E (its closure),
  and the generated code for those pairs depends on nothing else: flag
  liveness looks at successors, the clamp analysis only gets more careful with
  extra predecessors, a plain pair's check of the pair before it matters only
  when that pair runs first. 121 images hold 610 (image, entry) cases but only
  92 distinct closures.
- recomp_vu.py now lists every distinct closure in vu1_rec.h (ranges, two
  64-bit hashes, the snapshot's function, the U pairs inside the closure).
  vu.c: a run uses the recorded snapshot when the entry is one of its entries,
  else a closure of that entry whose bytes match the memory (result cached per
  memory hash and entry), else the interpreter. With a closure the JR guard and
  the entry check use the closure's own table (vu1_rec_ok): a JR to a pair
  outside it would run code generated from other bytes, so it falls back.
- VU_RECORD now writes an image only when a run from it was interpreted, with
  the entries that missed. Images served by compiled code are not recorded any
  more (they add nothing). VU_RECORD and VU_CHECK can be set together.
- Proof run: a build with only the first 76 programs, VU_CHECK, soak of
  Chicago, New Orleans, Boston and Halfpipe: 170 million checked runs, 10,863
  of them through closures, 0 mismatches.
- With 121 programs, third input pattern, 24,000 frames, all 12 levels: 620
  million checked runs, 0 mismatches; closures served 1.62 million runs
  (Boston 1.53 million); interpreted: Boston 12,388 and Hawaii 22,171 runs,
  0 in the other ten. Those gave 4 more images: 125 programs.
- So interpreted runs are now rare and harmless (the interpreter is correct,
  only slower). A new closure still needs a recording; the log line is
  "VU1 code <hash> entry <pc> not recompiled".
- Park editor (mode menu, right): 2 programs recorded. Not ridden further.

## Z slots and card write protection (2026-12-01)
- depth_for recycles the Z slot used longest ago and detaches its texture from
  the targets that held it. Tested with a build with -DZT_N=1 (one slot):
  Boston rides, exit 0, picture sane. The game itself stays under 16.
- mc_lock (mc.c) refuses every call that changes the card for the rest of the
  run. The MH2_UNLOCK picker sets it when it loads an ID past 7.
  MC_READONLY=1 sets it at start-up. Checked in Road Trip on an empty card:
  nothing is written. The game still shows "save successful" (it does not
  look at the error of these calls); only the log says the write was refused.
- A Session run does not write to the card at all (14,000 frames, 0 writes).

## Launcher exe and virus scanners (2026-12-01)
- VirusTotal, launcher exe only (never upload game/mh2.exe: it holds game code).
  One-file build with PyInstaller's prebuilt bootloader: 7 of 69 engines (APEX,
  Bkav, Cylance, DeepInstinct, Microsoft Wacapew.C!ml, SentinelOne, Skyhigh).
  One-folder build with the bootloader built from source: 3 of 65 (Bkav,
  Panda, Skyhigh); Microsoft no longer flags it.
- build_exe.sh now builds one-folder (exe + _internal in the repository folder)
  and takes PYI_SRC; build_bootloader.sh is the BMX 2 project's script. The
  scan used the bootloader tree already built there (PyInstaller 6.22.3);
  build_bootloader.sh itself was not run in this project.
- Git Bash does not convert a path with ' or ( in it for a Windows program:
  build_exe.sh passes PyInstaller cygpath -w paths. Without that the build
  went to C:/c/Users/... and the script found no program.
- Checked: the built exe answers `status` with exit code 0 and opens and
  closes its window. Not checked: a full Build from the packed exe (it
  downloads its own Python and compiler).

## Safe saves and crash reports (2026-12-10)
- The game saves by deleting a file and writing it again (results screen:
  Delete BASLUS-20335BMX, open 0x202, write, close; then C0 the same way), so
  a crash in between lost the save. mc.c now (its "safe saves" comment):
  writes a file to memcard\stageN.tmp and moves it into place at Close; keeps
  a deleted file in memcard\undo until its new version is complete, or a minute;
  puts it back at the next start if neither happened; and copies the card to
  memcard\backup1 (3 kept) before the first change of a run. A failed write
  answers "card full" and the old file stays.
- One running copy per game folder (memcard\lock); a second one says so and
  exits with code 8.
- Not covered: the two files of a save are safe one by one, not as a pair. A
  written file is on the card only after Close (the game always closes, and
  never calls Flush). Names with '!' are deleted at once.
- tools/test_mc.c: 47 checks, with runs killed during a save. Run it from an
  empty folder. In the game: road trip start and a results-screen save
  (overwrite) give the same 19 files, byte for byte, as the build before.
- Results-screen save by script: fresh-card route (see Saves), no buttons
  from 11900, then circle at 17300 and X at 17700.
- Crash reports (main.c, from WRC): an unhandled exception is logged
  ("CRASH:" lines), writes mh2_crash.dmp in the game folder and, in a window
  run, shows a message box. CRASH_TEST=<frame> crashes there on purpose;
  checked with and without a window. The launcher keeps the last run's log as
  mh2.prev.log. Not covered: exit() paths such as missing code (they have
  their own messages).

## RecompLauncher package (v0.1.0 released 2026-12-10)
- launcher/ps2launcher.py + mkmanifest.py are WRC's (keep them the same);
  game.json is this game's profile. Build the zip with
  PY_EMBED_ZIP=<python-3.12.8-embed-amd64.zip> sh launcher/release.sh v0.1.1 (it
  wants the tag on HEAD, here and on GitHub; TRY_RELEASE=1 skips that).
- After v0.1.0 the zip holds the signed embeddable Python instead of a
  PyInstaller program (game.json "runner": "python"), as virus scanners flagged
  that one. v0.1.0 players update through RecompLauncher (not tried yet).
- Closing the window (also Close Game, which posts WM_CLOSE) waits for a save
  to finish, 5 s at most (mc_saving). Checked: closed between the two files of
  a results-screen save, both were written first.
- Exit codes: 5 OpenGL, 7 disc (the launcher's), 8 already running.
- Known: a second Play while the game runs truncates the first one's mh2.log
  (ps2launcher.py, WRC too).
- Paths with any letters work: runtime/mh2.rc embeds utf8.manifest, which makes
  the game's code page UTF-8 (Windows 10 1903 and later), as in WRC. Only
  ps2launcher.py and build.sh link it; mh2launcher.py's builds do not.

## 3D resolution up to 8x, match window (2026-12-12)
- `scale` = 1..8 or `match` (menu, mh2.ini, `--scale`, both launchers). Match window picks the smallest scale
  whose picture is at least as tall as the picture on screen (4x at 3440x1440, 3x in the 1280x960 window); a new
  value must hold 30 presents. Scale changes run after SwapBuffers (gs_gl.c scale_step).
- Limits, set once at start-up: GL_MAX_TEXTURE_SIZE / 2048 (the widest target, FBW 32), and free GPU memory
  (GL_ATI_meminfo or GL_NVX_gpu_memory_info; need taken as 100 MB + 25 MB x scale^2 under 70% of free). The route
  used 1.3 GB at 8x on the RX 7900 XTX. A texture the GPU still refuses lowers the scale one step for the rest of
  the run (GS_OOM_TEST=<n> fakes the n-th refusal; tested 8x -> 7x); a frame or two can show wrong pixels first.
  Known: a cap from low free memory at start-up, or from a target wider than FBW 32, lasts until a restart.
- The area filter takes up to 8x8 taps for a scaled source, 4x4 for a 1x one (as before).
- 1x check: the reference route (Oklahoma City session, 9000 frames, 35 shots) gives identical shots with the old
  and new build only with `gs_thread = 0`; with the graphics thread on, two builds drift apart in emulated timing
  after about frame 5000 (the rider's path changes), the same build repeats.
- Not measured: 4x at 3440x1440 holding 60 fps. Fullscreen runs on 2026-12-12 had 1300 to 2200 slow frames for
  the old build at 2x and 4x as well, with other recomps' tests using about 5 cores; repeat on a quiet machine.

## Output filters (2026-12-12)
- `filter` = smooth (default: the area filter) | bilinear | sharp | fsr | nearest; menu, mh2.ini, both launchers.
  An unknown value keeps smooth. GS_PRESENT_BILINEAR is gone: `filter = bilinear` is the same one tap.
- sharp = sharp-bilinear: whole-factor nearest, then one bilinear step (gs_gl.c sfs_src).
- fsr = AMD FSR 1, written in GLSL from the algorithm (credit: THIRD_PARTY_LICENSES.md): EASU from the source into
  fsr_tex at the picture's size on screen (12 texelFetch taps clamped to the presented rectangle), then RCAS
  (sharpness 0.2 stops) to the window. If fsr_tex cannot be made, smooth is used until the picture on screen gets smaller.
- sharp and fsr only enlarge: when the source (GS size x scale) is not smaller than the picture on screen in both
  directions they use smooth, so at a high scale or with match window they look like smooth.
- Tested: GS_SHOT_WINDOW=1 shots of all five in a 3440x1440 window at 1x (and fsr at 3x) look right; the GS
  target shots of the five runs are identical (gs_thread = 0). Menu: right x3 from smooth saves fsr, left saves
  nearest, right x5 comes back to smooth.

## mh2.ini versioning (2026-12-12)
- `config_version = 1` (new files from both launchers carry it). A file without it is version 0 (v0.1.0-v0.1.2).
- At start-up an older file is copied to `mh2.ini.v<N>.bak` (once; an existing backup is kept), then each
  step in config.c `step[]` takes it one version forward through config_save (in place). 0 -> 1 only adds the
  version line. A newer version is read as it is and never rewritten.
- Values: whole numbers may carry a unit (`50%`, `2x`) and a comment after a blank (`50 # quiet`); out of range
  is clamped with a log line (scale 1-8, volume 0-100, window 320x240-16384x16384, on/off numbers); an
  unreadable value keeps the default with a log line; unknown keys are logged and ignored. `scale = 0` and
  `window_size = 0x0` keep their old meanings (command line's scale, auto).
- Tested: the v0.1.2 RecompLauncher default file and the old launcher's 54-key file migrate (only the version
  line added, backup identical); a second start writes nothing; out-of-range and bad values; a version-5 file
  stays untouched. Not tested: a read-only folder (the code logs and skips the migration).

## Intro movies after the first start (2026-12-12)
- `skip_intro` = after_first (default) | always | never; 0 and 1 still read as never and always. Menu: Game >
  Intro movies. When the last boot movie's stream (INTRO.PSS) stops, played out or skipped with Start, pad.c
  writes `intro_seen = 1` into mh2.ini; after_first then skips the boot movies. Deleting mh2.ini plays them again.
  The intro is a film of over 4 minutes: quitting during it leaves intro_seen unset.
- mh2.ini version 2: to_v2 turns `skip_intro = 0` (the old default, also an explicit choice: they cannot be told
  apart) into after_first; 1 stays always. Movies from the game's menus never reach the skip logic (cdvd.c
  reports only the 3 boot movie sectors).
- The reference route plays the intros: its mh2.ini needs `config_version = 2` and `skip_intro = never`.
- Tested: first start plays all three, Start in the intro writes intro_seen; the second start shows the title at
  frame 900 instead of 2500+; v1 files with 0 and 1 migrate; menu saves always / never / after_first.

## HUD lines above 1x (2026-12-12)
- The divider strips under "score"/"time" and the menu borders are flat 2D triangles with bilinear strips that show
  a texel or more per 1x pixel; above 1x they turned dashed. gs_gl.c u_snap (hud_snap = 1, ini only) makes such
  triangles (not sprites, not render-target textures, same Q, whole-pixel corners) take their texels at the 1x
  sample point above 1x. Sprites have their own state class 3 now (gs.c get_state), so fonts stay sharp.
- Finding draws: LOG_GS_FROM=<frame> with ref.sh, then the batch lines; logging every vertex of small batches
  was a temporary local change.

## Menu: Undo changes, Reset to defaults (2026-12-12)
- Game > Undo changes puts every setting back to its value when the menu opened and saves nothing. Game > Reset to
  defaults (press twice) sets the defaults a new mh2.ini has (scale 2, smooth, vsync on, volume 100, gamepad,
  vibration, player 2 on the second pad, intro after first start, widescreen off, 4:3, windowed) and writes every
  setting on close, because the live value can differ from the file (F11, --scale, SPU_VOLUME).
- Tested with MENU_TEST: change + Undo leaves the file alone; Reset writes the defaults; Reset + Undo leaves the
  file alone; Reset with --scale 2 live and scale = 4 in the file writes scale = 2.

## Session logs and crash files (2026-12-12)
- log.c: LOG writes to stderr (mh2.log through the launchers) and to the run's own
  %LOCALAPPDATA%\MatHoffman2Recomp\logs\mh2-<date>-<time>-<pid>.log (MH2_LOG_DIR=<folder> for tests); the newest 10
  runs are kept. The user's profile folder is written as %USERPROFILE% (whole folder names only).
- A crash writes <run>-crash.dmp and <run>-mh2.ini next to that log (no log folder: mh2_crash.dmp in the game folder
  as before); the box names %LOCALAPPDATA%\MatHoffman2Recomp\logs. Menu: Game > Open log folder (Windows' explorer).
- Tested: 12 starts keep 10 logs; the run's log equals stderr; a path under the profile shows as %USERPROFILE%,
  a longer name starting with it does not; CRASH_TEST=30 gives dump, ini copy and log in one folder.
  Not tested: Open log folder by hand (fullscreen may open it behind the game), the dump in a debugger.
- Test runs from Claude's tools write the folder into the app's private LOCALAPPDATA; use MH2_LOG_DIR.

## Widescreen Hor+ (2026-12-12)
- `widescreen = 0 | 1 (16:9) | 21:9`. The camera update fn 1c5700 builds the projection each game frame (fn 1ec5f0 ->
  library fn 36c230) and copies it to cam+0x80 with the matrix copy fn 109700 (returns to 1c5780; s0 = camera). VU1
  quadwords 8-11 get it: x 1.0, y 4/3 for 640x448. Hook (main.c, HOOKS 0x109700): x *= 3/4 or 9/16 (4/7 until 2026-12-15: 7:3, 1.6 % narrower than the 64:27 picture) before that copy,
  for cameras whose screen edges at cam+0x328/0x32c (x) and 0x330/0x334 (y) span 640x448. The picture is presented
  at 16:9 or 64:27 (gs_gl.c view_size). Each present carries the ratio its frame was drawn with (gs.c: priv[31] of the
  present copy, latched at the game's DISPFB flip), so a queued frame or the paused menu keeps its shape.
- How it was found: VU_DUMP at frame 5990 (projection rows in VU1 qw 8-11), EE_DUMP (the matrix at 0x0b753a0 =
  cam 0x0b75320 + 0x80), a temporary log in vu0_sqc2 for stores to cam+0x80 (the EE_WATCH build does not see VU0
  stores), then the caller. Scaling f12 of fn 20d400 or the aspect input of fn 1ec5f0 zooms both axes: not usable.
- Tested: frame 6000 shots: same vertical view, wider sides, the same rider pose; RAM dump x 0.75 / 0.5714 (the old 4/7; 9/16 = 0.5625 since 2026-12-15, checked by shots only); 21:9
  window picture 3413 px wide at 1440 (64:27); widescreen off: 1x reference byte-exact.
- Not done: culling at the new edges (nothing seen missing on the route), HUD (stretched), movies (stretched), 32:9.
  Note: a different widescreen setting changes emulated timing, so scripted routes diverge after a while.

## Gamepads through SDL 3 (2026-12-13)
- runtime/sdlpad_win.c + sdlpad.h: BMX 2's SDL3 pad layer (by way of WRC, with its stick-centre fix). SDL3.dll
  (official 3.4.20 x64, the file BMX 2 and WRC use, SHA-256 66844f10...) is in third_party/sdl3 with its zlib
  LICENSE.txt; build.sh copies it to build/, both launchers to game/ (ps2launcher.py place_runtime_files, from
  game.json "runtime_files"; mh2launcher.py the same), at build, at "up to date" and before Play. The release
  zip itself has no SDL3.dll: the setup step's project download (mhrecomp/) carries it.
- pad.c: xi_load tries SDL first (log "pad: gamepads read through SDL 3.4.20"), else the XInput DLLs (log "SDL
  not used (why)"). PAD_SDL=0 (tests) skips SDL. pad_vsync pumps SDL every vblank; pad_menu_buttons pumps it while
  the pause menu is open. With SDL every pad, Xbox ones too, is read through SDL in XInput's layout. A pad plugged
  in while the game runs takes the lowest free slot (player 1 = slot 0, player 2 = slot 1 with pad2 = gamepad2),
  with any mix of Xbox, DualShock 4, DualSense, Switch Pro. Pads already connected at start are numbered in SDL's
  enumeration order, which goes by driver (Xbox pads and PlayStation pads can come in either order), not by when
  they were plugged in. If they come out swapped: unplug both while the game runs, plug in player 1's pad and wait
  about 2 seconds (the log says "is gamepad 1"), then plug in player 2's. SDL's removals are handled before its additions in one pump, so a replacement takes the freed slot. Rumble goes through SDL_RumbleGamepad with the same values as
  XInput (large 0-255, small on/off). Touchpad click = Select (XInput's Back bit: touchpad + Start also opens the
  pause menu, as Back + Start). The menu reads the same raw buttons, so it works with SDL pads. MH2 has no pad
  remapping (only keyboard keys in mh2.ini), so nothing to cover there.
- Codex review fixes: connect/disconnect events are never flushed (one queued after the read waits for the next
  pump); a pad that SDL reports gone frees its slot, and a freed slot opens any connected pad not open yet; a new
  pad in a slot (plat_sdlpad_gen) drops pad.c's rumble cache; a held nonzero rumble is sent again every 30 s of
  real time through SDL (SDL ends a rumble after about 65 s); SDL and the rumble state are only touched on the EE
  thread (an exit() on the graphics worker skips the motor stop and the SDL shutdown); launcher versions 5 (mh2launcher.py) and 2 (game.json), so the
  standalone launcher's update installs the SDL3.dll copy step.
- Checked: no pad attached, SDL on and off: the game boots and rides (Session route, Oklahoma City).
- Timing (WRC once ran at half speed with SDL on; not seen here): real time, window on the Dell, 9000 frames of
  the Session route (PAD_SCRIPT, Start 1700/1900/2500, down 2750, X 2950-4500, up from 4700), runs interleaved.
  Frames over 17 ms of 8940: SDL on 2, 1, 1; SDL off 2, 3, 0. None over 50 ms in any run.
- Not checked (no pad here): a real DualShock 4 / DualSense / Switch pad, rumble on one, touchpad, plugging in and
  out during play, two pads of different kinds.

## Pause chord per pad (2026-12-14)
- Select+Start (Back+Start on an Xbox pad) must be held on one pad: one player's Select and the other's Start no
  longer open or close the menu (as in BMX 2 and WRC). pad.c pad_menu_buttons4 gives the buttons per controller
  slot (-1 when the slot is not read); menu.c chord_edge counts a chord only on a 0 -> 1 change in the same slot,
  with the same SDL pad (plat_sdlpad_gen): a slot read for the first time, or a pad newly opened there, only seeds.
- Checked: build, scripted ride, MENU_TEST opens and closes the menu in a window. Not checked: with real pads
  (none here). Codex: 5 passes.

## Stick dead zone setting (2026-12-14)
- `deadzone` = default | 1-50 (percent of the stick's travel, both sticks); menu Controls > Stick dead zone
  (Default, 5-40 in steps of 5), mh2.ini, both launchers. default keeps the old values exactly (XInput's 7849 left,
  8689 right, travel not rescaled). A set value rescales the travel past it (pad.c axis_dz, WRC's rule): the PS2
  axis reads 129 / 127 just past the edge and 255 / 0 at full travel. 0 reads as default; over 50 and below 0
  are clamped to 50 / 1. The default is about 24 % (left) and 27 % (right), so 5-20 are smaller dead zones: the
  menu and launchers say "Default (about 25%)", and the help says 30 % or more for a drifting stick.
- Known (Codex): the old launcher's Save rewrites the first line of a key, the game reads the last, so a hand-made
  mh2.ini with two deadzone lines keeps the second (true of every key). The MH2_UNLOCK level picker shares the
  menu's texture height, so each new menu row makes it a little smaller (testing only).
- Checked: ini values 20, 99 (clamped to 50), abc (the earlier value kept, logged), default, 0; MENU_TEST right x2 saves 10;
  axis_dz ends (0, 255) and edges (127, 129) in a scratch test. Not checked with a real stick (no pad here).

## Version in the log and the window title (2026-12-14)
- Both launchers start the game with MH2_VERSION = the project tag the exe was built from (build_tag, recorded
  the moment a new exe replaces the old one, or when a build finds the game up to date; a failed link or replace
  keeps the old exe's tag, and an up-to-date check never erases a recorded tag with an unknown one (Codex); ps2launcher.py: game.json "version_env"; mh2launcher.py:
  always). Not the installed tag: an Update or a failed build can move that ahead of the exe. A developer's own
  copy gets none (an inherited MH2_VERSION is removed). main.c reads it once at start-up (printable ASCII, 32
  characters at most, else ignored), logs "Mat Hoffman's Pro BMX 2 recomp, v0.1.3" as the first line, and the
  window title reads "Mat Hoffman's Pro BMX 2 (v0.1.3)". Without it: "developer build (no usable MH2_VERSION)"
  and the old title. An environment variable, not an argument: an older mh2.exe would take an unknown argument
  as its disc folder.
- Checked: title and log line with v0.1.3; 32 characters kept, 40 ignored; a control character ignored; no
  variable. Claude review, 2 rounds (Codex was at its limit).

## Copy log (2026-12-14)
- Pause menu > Game > Copy log: the end of this run's own log (log.c: <log folder>\<stem>.log, written by no other
  run, already with %USERPROFILE% for the profile folder), 1 MB at most, starting at a whole line, onto the
  clipboard as Unicode text (gs_gl.c gsgl_clipboard_set, BMX 2's). The row then says "Copied (Ctrl+V)", "No log
  file found" (no log folder, or the file cannot be opened) or "Could not copy". OpenClipboard is tried 5 times
  10 ms apart (clipboard history holds it a moment). The action rows (Open log folder, Copy log, Exit) show no
  < > around their text. README warns that the log shows folder paths.
- Checked: MENU_TEST in a window copied the run's log (5283 bytes, first line the version); a scratch copy of the
  code on a 3.2 MB file gave 1,048,572 bytes starting at a line start.
- Codex review: an empty selection (an empty log) now says "The log is empty" and leaves the clipboard alone;
  README: only the profile folder written out in full is masked. Known: before Windows 10 1903 (no UTF-8 code
  page) a non-ASCII path in the log may show as replacement characters.

## About page (2026-12-14)
- Pause menu > Game > About: the version (MH2_VERSION, "developer build" without it), this program's MIT
  licence, "no game data", and the third-party parts with their licences (SDL 3 zlib, FSR 1 MIT, mingw-w64 ZPL
  2.1, LLVM compiler-rt Apache 2.0 with LLVM Exceptions), pointing to mhrecomp\THIRD_PARTY_LICENSES.md (the list,
  with the texts or the main text of each: Codex). Enter/Cross or Esc/Circle goes back to the rows. Keep this list in step with THIRD_PARTY_LICENSES.md.
- Checked: window screenshot of the page; MENU_TEST up, up, ok, back, down, back logs "about", "about closed",
  "closed".

## F12 screenshot (2026-12-14)
- gs_gl.c, from BMX 2 (8318f43, Windows part): F12 (no repeat while held; the "not when a key binding uses it"
  check is kept, though mh2.ini cannot name F-keys yet) is read at the next present, after the picture and before the menu overlay and the swap (glReadPixels:
  a one-frame hitch). A thread of its own writes a PNG (stored deflate blocks, own CRC-32 and Adler-32; 1280x960
  is 3.7 MB, 3440x1440 about 15 MB) as screenshots\mh2_<stamp>.<pid>.part in the game folder, then publishes it
  under the first free mh2_<stamp>[_n].png (MoveFileExA, never replacing). One writer at a time; extra presses
  are logged as skipped; exit waits up to 5 s.
- Checked: two F12 presses (posted WM_KEYDOWN) in a window gave two 1280x960 PNGs; Python decodes them, the
  CRCs match, no .part left; with the pause menu open the shot has no menu.
- Codex review: a window that changed size (or was minimised) between the size check and the read gives no shot
  (logged). Known: an F12 and a window close in the same message pump can exit before the next present takes
  the shot.

## Monitor picker (2026-12-14)
- From BMX 2 (f69c8b3, Windows part). mh2.ini `monitor` = auto (default: the old rule, the last 3440x1440
  monitor, else a non-primary one, else the primary one) | primary | part of a monitor's own name (case ignored;
  "Name#k" for the k-th of identical monitors). config.c monitor_choose: exact name, then the k-th, then a
  substring; a name or #k not connected opens on the primary one (logged). gs_gl.c reads the names with
  QueryDisplayConfig (the target's friendly name for the source's \\.\DISPLAYn), up to 16 monitors, each logged.
  The window now falls back to the primary monitor when nothing else is chosen (it used CW_USEDEFAULT before).
- Menu: Monitor row under Display (Auto, Primary, each monitor), saved as `monitor =`; the label reads "Monitor
  (next start)" while it differs from the start-up value. Undo restores a hand-written name; Reset sets auto.
- Checked on this PC (Dell AW3418DW, primary LC49G95T): auto and "Dell AW3418DW" -> Dell; primary and "lc49" ->
  LC49G95T; "nothing" and "Dell AW3418DW#2" -> LC49G95T with the log line; menu right x3 from Auto saved
  "LC49G95T"; Undo after a change brought "aw34" back and saved nothing.
- Known (Codex, as in BMX 2): a name saved by the menu that is no longer connected falls back to a substring
  match, so "Panel" with only "Panel Pro" connected opens on "Panel Pro", not on the primary; a monitor really
  named "Panel#2" next to two "Panel"s shares that key; a window_size wider than the chosen monitor can overlap
  its neighbour, and fullscreen then follows the larger overlap.

## Crash reports (2026-12-14)
- main.c crash_filter, BMX 2's crash report rules (81377ee) on MH2's layout (files next to the run's log, the
  newest 10 runs kept by log.c's prune, which now also deletes <stem>-crash.txt): the text report <stem>-crash.txt
  first (version, time, error, address, frame, EE ra), the same lines in the log; then the faulting module and a
  MiniDumpNormal dump (was ThreadInfo + IndirectlyReferencedMemory: a smaller file, no heap pieces) on a helper
  thread, waited 10 s at most; the mh2.ini copy; then a task-modal box naming the files, saying they hold folder
  paths and (the .dmp) pieces of the game's memory, kept on this PC, reporting the player's choice. g_crashing
  keeps a window close from ending the game during the report (gs_gl.c end_if_closed). No log folder:
  mh2_crash.txt / .dmp in the game folder.
- Checked: CRASH_TEST=60 with --no-window: .txt (version v0.1.3, module mh2.exe+offset), .dmp 179 KB, mh2.ini
  copy, log lines; a window run showed the box (screenshot).
- Claude review fixes: the same thread faulting again inside its report ends the process (another thread still
  waits); the pause menu's Exit does nothing during a report; an empty or cut .txt (full disk) is deleted and
  not named; the box's buffers are static and it names the faulting module (a DLL) when known. Known, as in
  BMX 2: the helper thread is created in the filter, so a crash while the loader lock is held gets no dump or
  module line (the text report is already written).
- Codex review fixes: the dump is written as <dump>.part and named only when complete; every report line counts
  for "written whole"; the launcher watch thread waits while a report is in progress. Known: a stderr that is a
  full pipe (not how the launchers run it: they give it a file) would block the first log line; a crash file
  locked by a reader when its run is pruned stays (prune only looks at .log names).
- Second Codex pass: prune also deletes a <stem>-crash.dmp.part left by an exit during the dump; the watch
  thread's "no window yet" exit also waits for a report in progress. Known: the F12 size check does not see a
  window that shrinks and grows back to the same size during the read; the launchers' build_tag is set right
  after the exe is replaced, so a launcher killed between the two steps leaves the old tag; an up-to-date check
  after a docs-only update relabels the same exe with the new tag (its runtime sources are the same).
- Codex pass on fa3797f: the watch thread's two forced exits now claim g_crashing (0 -> 2, watch_end) before
  ending the game, so a crash report that starts in between is never cut off; a report already in progress (1)
  keeps the game until its box is closed.

## Log levels (2026-12-14)
- From BMX 2 (06cdc41). mh2.ini `log_level` = normal | verbose (an unknown value reads as normal, logged);
  `--log-level normal|verbose` wins (any other value stops with a message). Verbose turns on the memory-card
  calls (--log-mc), pad changes (--log-pad) and the frame-timing lines over their thresholds (slow frames, pace
  and present gaps; graphics thread busy and GPU time only with GS_FRAME_TIMES too); "log: level ..." at start. --log-frames now means level 2:
  only it logs presents (gsthread.c: those over 3 ms; every one with PRESENT_LOG_ALL=1 too). The first frame after the pause menu is not a "pace gap" (kernel.c).
  Launchers: RecompLauncher "Log detail" (Game group), the old launcher's Debug tab; ini default normal.
- Checked (turbo, 2500 frames): verbose ini -> 392 mc lines, pad lines; normal and "junk" (logged) -> normal;
  verbose ini with --log-level normal -> normal; --log-level loud -> stops with the message. Launcher tests pass.
  Size not measured on a ride: boot gave 27 KB against 7.4 KB normal (164 card info calls, 2 lines each); a save
  screen polling the card, or a PC missing 60 fps, could reach about 9 MB an hour. The docs say "usually a few MB".

## PAD_RUMBLE_TEST removed (2026-12-14)
- pad.c had a debug switch PAD_RUMBLE_TEST=<frame> that called EE fn 0x16bb80 from the vblank. That address is
  Dave Mirra BMX 2's vibrate function (the code came from there); in MH2 it is not known to be one, so the call
  could run unrelated game code. Removed; rumble is tested through the game's own act blocks (--log-pad).

## Launcher version 6 / 3, widescreen findings (2026-12-15)
- Launcher versions 6 (mh2launcher.py) and 3 (game.json): the launchers changed after 5 / 2 was set (dead zone,
  version in the title, log levels, build tag). v0.1.2 shipped 4 / 1; 5 / 2 was never pushed.
- Widescreen culling, HUD and movies: findings in docs/widescreen-plan.md ("Findings 2026-12-15"). In short: no
  cull gap seen at 32:9 in the warehouse; movies keep the 3D camera running, the pause screen stops it.
- Test runs: the disc folder argument becomes the working directory, so mh2.ini, memcard\ and the one-copy lock
  are read there. Give each headless run its own folder (with SLUS_203.35 and mh2.ini) and `--image <iso>`;
  a second run on the same folder stops with "another copy of the game is running from this folder" (and shows a message box unless headless).

## Widescreen HUD and movies (2026-12-15)
- Owner's choice: the 2D keeps its 4:3 shape in the middle (`hud = center`, default; `stretch` = as before; menu
  row "HUD and menus", mh2.ini, old launcher), full-screen movies at 4:3. Details: docs/widescreen-plan.md "Built
  2026-12-15". Widescreen off: 1x reference 26 of 26 shots identical (gs_thread = 0).
- Checked: headless 16:9 and 21:9 shots of the menus, the loading screen, the ride, Boston and San Francisco; window
  runs on the Dell with the graphics thread on (16:9 1x, 21:9 2x, GS_SHOT_WINDOW): movie with side bars, HUD in the
  middle, the challenge screens' bands across the width; MENU_TEST down, down, right, back saved `hud = stretch`.
- Headless test runs read a real gamepad: with PAD_SDL=0 pad.c falls back to XInput, and a pad in use on this PC
  changed routes (a boot movie skipped, a menu taken). Test mh2.ini files need `gamepad = 0`; MENU_TEST runs still
  read slot 0 while the menu is open. (The keyboard is
  read only while the game window has focus.)
- San Francisco sky gap at 21:9: cloud cells that exist are lost after the EE, most likely dropped by the VU1
  program because an edge lies in the camera plane; the game's own tests are not the cause. Not fixed
  (docs/widescreen-plan.md "Sky gap traced").
- Not checked: the other riders' road-trip videos and CREDITS (listed as full-screen by name only), above 2x, a
  real pad, a 16:10 or 32:9 monitor.


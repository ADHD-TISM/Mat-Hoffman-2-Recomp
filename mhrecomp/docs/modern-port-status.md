# Modern port status

Where the Mat Hoffman's Pro BMX 2 recomp stands against `docs/modern-port-checklist.md` (the checklist shared by
all the recomps). Section numbers match the checklist. Status as of 2026-12-12 (v0.1.2 released), from `NOTES.md`
and a search of `runtime/` and `launcher/`. "Not found" means a search did not find it, not that it is proven absent.

| Mark | Meaning |
|------|---------|
| Done | Built and checked. |
| Partial | Some of the section exists. The "Missing" column lists the rest. |
| None | Not started, or not found. |

## P0

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 1 | Settings menu | Partial | Overlay menu (`menu.c`, Esc or Select+Start on one pad, pauses the game; pad buttons named as on a PlayStation pad): widescreen, picture shape, filter, fullscreen, vsync, 3D resolution, monitor, volume, gamepad, vibration, stick dead zone, player 2 pad, intro movies, Undo changes, Reset to defaults (press twice), Open log folder, Copy log, About, Exit; changes saved to `mh2.ini` when one was read at start-up. RecompLauncher's settings page rebinds keys; the old launcher has Reset to defaults | In the overlay: remap page, performance page, rebindable menu key |
| 2 | Graphics API | Partial | OpenGL 3.3 renderer (`gs_gl.c`), on a graphics thread by default (`gs_thread = 0` runs it on the emulation thread); batched draws; texture cache on GS texture state and source bytes | Vulkan back end (WRC has one); NVIDIA and Intel checks (built on AMD) |
| 3 | Display and window | Partial | Windowed, borderless fullscreen (F11, Alt+Enter), `window_size`, `frame_limit`; vsync pacing near 60/120/180/240 Hz, timer pacing at other rates; monitor picker by the monitor's own name (`monitor` = auto (the old rule: a 3440x1440, else a secondary monitor) / primary / part of a name; not connected: the primary; menu row) | Exclusive fullscreen, frame cap in 1 fps steps; VRR and HDR not checked |
| 4 | Resolution scaling | Partial | Internal resolution 1x to 8x and "match window" (`scale = 1..8 / match`; menu, `mh2.ini`, `--scale`, both launchers), changed live; the GPU's texture limit caps it, and a refused texture lowers it one step; output filters smooth (area filter), bilinear, sharp-bilinear, FSR 1 (EASU + RCAS) and nearest (`filter`; menu, both launchers) | 2D layers (HUD, text, FMV) scaled apart from 3D; seam, sprite-gap and crack fixes; 4x at 3440x1440 at 60 fps not measured |
| 5 | Widescreen | Partial | `widescreen = 0 / 1 (16:9) / 21:9` (menu, mh2.ini, old launcher): Hor+ 3D view (camera projection x scaled, vertical view kept) and the picture presented at 16:9 or 64:27; HUD and menus kept at 4:3 shape in the middle (`hud = center`, default, or `stretch`; menu, mh2.ini, old launcher); full-screen movies at 4:3 with side bars (a list: boot movies, CREDITS, the riders' road-trip videos; others such as BIGRAMP, KELLY, DAYFLAT stay stretched) (2026-12-15) | Culling: sky missing at the top-left in San Francisco at 21:9 (traced to the VU1 sky-box program; needs clipping there); HUD elements anchored to the screen edges; loading screens (stretched); 32:9; RecompLauncher choice |
| 9 | Save files | Done | Memory card as files; temp file and rename at Close; undo of deleted files; 3 card backups (`memcard\backup1..3`); one running copy per folder; `tools/test_mc.c` (47 checks, kills during a save) | Saves under the user profile (they sit in the game folder); the two files of a save are safe one by one, not as a pair; card image import / export |
| 10 | Controllers | Partial | Keyboard (keys rebound in `mh2.ini` or RecompLauncher); SDL 3 pads (Xbox, DualShock 4, DualSense, Switch Pro and others; `SDL3.dll` 3.4.20 next to the game) with XInput as the fallback; stick dead zone setting (`deadzone` = default, about 25 %, or 1-50 % in mh2.ini; the menu and both launchers offer Default and 5-40 % in steps of 5); player 2 with any mix of pads; rumble; plug and unplug during play; touchpad = Select; the menu chord is one pad's; issue form "Controller report" | A hand test with PlayStation pads; remap in the menu; unplug-to-pause check |
| 11 | Optimizations | Partial | Tested rides run near 60 fps in real time with occasional slow frames; 125 VU1 programs and closure matching recompiled; early FINISH; render queue of 2 presents (3 can be outstanding) | Frame-time graph; 99th percentile target; 10-minute hitch check |
| 14 | Disc handling | Partial | Reads `.iso`, raw `.bin` and `.cue` (volume descriptor check); the launcher checks the `SYSTEM.CNF` boot serial and the SHA-256 of the code pieces it takes from the disc, and caches what it found | `.chd`; a whole-disc known-dump table (Redump); distinct "bad dump" and "modified dump" messages |
| 15 | Logging and crashes | Partial | `mh2.log` in the game folder (launchers keep the previous runs); each run also writes `%LOCALAPPDATA%\MatHoffman2Recomp\logs\mh2-<date>-<time>-<pid>.log`, newest 10 kept; the profile folder is written as `%USERPROFILE%`; a crash writes a report on this PC only, next to the run's log: `<run>-crash.txt` (version, error, module+offset, frame), a MiniDumpNormal `<run>-crash.dmp` (made on a helper thread, 10 s at most) and `<run>-mh2.ini`, logs CRASH lines and shows a box naming them (contents, and that reporting is the player's choice; Ctrl+C copies it); newest 10 runs kept; menu: Open log folder, Copy log (the end of this run's log, 1 MB at most, from a whole line); log levels (`log_level` = normal / verbose, `--log-level`; RecompLauncher "Log detail") | Dump opened in a debugger with symbols not checked |
| 16 | Regression tests | Partial | `--turbo`, `PAD_SCRIPT`/`PAD2_SCRIPT`, `GS_SHOT` dumps, `VU_CHECK`, `CRASH_TEST`, `MENU_TEST`, soak scripts; the exit report lists slow frames, the worst frames and present gaps | A golden-image compare tool; a stored replay per level; a 99th-percentile regression threshold |
| 17 | Config versioning | Done | `config_version = 2`; older files are backed up to `mh2.ini.v<N>.bak` and migrated one step at a time (steps kept in `config.c`); a newer version is read and left alone; every value checked: out of range clamped to the nearest valid value, unreadable values keep the default, unknown keys logged | — |
| 18 | Licences | Done | MIT `LICENSE`; release zips carry `THIRD_PARTY_NOTICES.txt` with the embedded Python's licence; `mhrecomp/THIRD_PARTY_LICENSES.md` lists every part in `mh2.exe` (mingw-w64 runtime, LLVM compiler-rt) and FSR 1, with versions and licence texts, and SDL 3; About page in the pause menu (version, licences) | — |

## P1 and P2

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 6 | Anti-aliasing | Partial | Supersampling through 3D resolution (area filter over the whole picture) | AA on the 3D layer only; FXAA, SMAA, MSAA |
| 12 | Audio | Partial | WinMM output thread at 48 kHz stereo, underrun and drift counts; master volume | Music and effects volumes, device picker, latency setting |
| 13 | Quality-of-life | Partial | `skip_intro = after_first` (default) / always / never, in the menu and both launchers; `intro_seen` in `mh2.ini` after the boot movies, so deleting the file plays them again; Exit in the menu; F12 screenshot (PNG at output resolution, without the pause menu, `game\screenshots`) | Fast-forward key |
| 19 | Packaging and updates | Done | RecompLauncher releases (embedded Python runner, v0.1.2), release zip, UTF-8 manifest, release notes; the version in the log and the window title (`MH2_VERSION` from both launchers); About page in the pause menu | — |
| 20 | Linux and Steam Deck | None | — | A Linux build |
| 29 | Platform integration | None | — | Achievements |
| 7, 8, 21–28 | ReShade, RT, latency, patch database, textures, localization, mods, photo mode, frame generation, online | None | — | — |

## Work list

In this order. Section 4 first: the user named graphics upscaling a main item (2026-12-12).

1. Resolution scaling (4):
   1. Done 2026-12-12: internal resolution up to 8x, plus "match window" (picks the smallest scale whose picture
      is at least as tall as the picture on screen: 4x at 3440x1440). 8x used 1.3 GB of GPU memory on the route.
   2. Done 2026-12-12: output filters bilinear, sharp-bilinear and FSR 1 (`filter = bilinear | sharp | fsr`); sharp and
      fsr only enlarge, so above the window's size they act as smooth. Credit in `THIRD_PARTY_LICENSES.md`.
   3. 2D layers (HUD, text, FMV) scaled apart from 3D: done 2026-12-12 for the one artifact found. Flat 2D triangles that show a
      texel or more per 1x pixel (HUD and menu divider strips, button icons) take their texels at the 1x sample point above 1x
      (`hud_snap = 1`, ini only); fonts (sprites) stay sharp; 3D is untouched. See `docs/upscale-2d-and-motion.md`.
   4. Upscale artifacts: no seams or gaps on the sampled menus and HUD at 1x, 2x, 4x and 8x; the dashed HUD lines are fixed (item 3).
   5. Research done 2026-12-12 (`docs/upscale-2d-and-motion.md`): motion vectors are possible only inside the VU stage;
      2-4 weeks for the static world plus camera. Not built; first two measurements listed there.
   6. Acceptance: 4x at 3440x1440 holds 60 fps; no seams on UI or fonts at 1x, 2x, 4x and 8x.
2. The other open P0 items, smallest first: config versioning (17, done 2026-12-12), third-party licence list (18, done 2026-12-12; About page done 2026-12-14),
   `skip_intro = after_first` (13, done 2026-12-12), logging (15, done 2026-12-12 except log levels; Copy log done 2026-12-14), menu Undo / Reset (1, done 2026-12-12), widescreen (5, large).
3. Done 2026-12-14: launcher version bumped (`LAUNCHER_VERSION` 5 in `launcher/mh2launcher.py`, `launcher_version` 2 in
   `launcher/game.json`), with the SDL pad change. Bumped again 2026-12-15 to 6 and 3: the launchers changed after
   version 5 (dead zone, version in the title, log levels, build tag kept through failed builds), and v0.1.2 shipped 4 and 1.

Each item is one commit, tested, reviewed by Codex, with 1x output byte-exact on a reference route.
Reference check: run the same scripted route with the old and the new build at `--scale 1` with `gs_thread = 0` in
`mh2.ini`. With the graphics thread on, two builds drift apart in emulated timing (the rider's path changes after
about 5000 frames), so the pictures cannot be compared there.

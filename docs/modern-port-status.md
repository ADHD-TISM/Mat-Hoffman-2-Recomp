# Modern port status

Where the Mat Hoffman's Pro BMX 2 recomp stands against `docs/modern-port-checklist.md` (the checklist shared by all
the recomps). Section numbers match the checklist. Status as of 2026-12-03 (early work in progress, no catalog
release), from the README, `mhrecomp/NOTES.md` and a search of `mhrecomp/runtime` and `launcher/`. "Not found" means a
search did not find it, not that it is proven absent. The README's "What works" and the NOTES "State (2026-11-24)"
block are older than the later NOTES sections; this file follows the later ones.

| Mark | Meaning |
|------|---------|
| Done | Built and checked. |
| Partial | Some of the section exists. The "Missing" column lists the rest. |
| None | Not started, or not found. |

## P0

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 1 | Settings menu | Partial | Overlay menu (`menu.c`, same design as Dave Mirra 2): widescreen, picture shape, filter, fullscreen, vsync, internal resolution, volume, gamepad, vibration, player 2, Exit; the launcher's Settings tab also has the keys and Reset to defaults | Undo / Reset to defaults in the game's menu; a controls page in the game; performance page |
| 2 | Graphics API | Partial | OpenGL 3.3, graphics thread | Vulkan or D3D12 (WRC has a Vulkan back end to copy from); NVIDIA and Intel checks |
| 3 | Display and window | Partial | Windowed, `window_size`, borderless fullscreen, vsync, `frame_limit` | Exclusive fullscreen, monitor picker by name, VRR and HDR not checked |
| 4 | Resolution scaling | Partial | Internal resolution 1x to 4x, nearest or linear enlarging | 8x, FSR 1, separate 2D scaling |
| 5 | Widescreen | None | A 16:9 picture option | No 3D hook yet: the option gives no wider view (README, `main.c`). Hor+ camera hook first, then 21:9 and 32:9 |
| 9 | Save files | Partial | Road trip and results-screen saves, automatic load at start | Atomic writes and 3 backups not found; saves under the user profile |
| 10 | Controllers | Partial | Keyboard, XInput pads, player 2, rumble, key bindings (the launcher's Settings tab or the settings file) | SDL pads (PlayStation, Switch); stick deadzone; pad button remapping; hot-plug check |
| 11 | Optimizations | Partial | 125 VU1 programs recompiled; slow-frame counts measured in real time for Oklahoma City, Chicago, Boston, San Francisco, Hawaii, Austin and the Halfpipe (NOTES) | The remaining levels measured; frame-time graph; 99th percentile |
| 14 | Disc handling | Partial | `.iso`, `.bin`/`.cue`; serial check (SLUS-20335) in the launcher | `.chd`; a hash match against known dumps; revision named in the message |
| 15 | Logging and crashes | Partial | `game\mh2.log`, written by the launcher on every Play without the debug console; a message box when untranslated code is reached | Minidump and crash dialog; "Open log folder"; older logs kept |
| 16 | Regression tests | Partial | `--turbo`, `PAD_SCRIPT`, screenshot dumps, `MH2_UNLOCK` level picker for tests | A golden-image compare tool; a frame-time check |
| 17 | Config versioning | Partial | `volume` clamped to 0–100 on load | A version line, migration with a backup; every value clamped and written back |
| 18 | Licences | None | — | A `LICENSE` file (none at the repository root), a third-party list in the release, an About page |

## P1 and P2

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 6 | Anti-aliasing | Partial | Supersampling through internal resolution | FXAA, SMAA, MSAA |
| 12 | Audio | Partial | Master volume | Music and effects volumes, device picker |
| 13 | Quality-of-life | Partial | `skip_intro` on or off, clean Exit | `skip_intro = after_first` (P0 in the checklist); a screenshot key |
| 19 | Packaging and updates | Partial | One-folder launcher exe that builds from the disc | RecompLauncher manifest and catalog entry; release zip |
| 20 | Linux and Steam Deck | None | — | A Linux build (Dave Mirra 2's `plat_sdl.c` shows the way) |
| 29 | Platform integration | None | — | Recomp Achievements (Dave Mirra 2 has them) |
| 7, 8, 21–28 | ReShade, RT, latency, patch database, textures, localization, mods, photo mode, frame generation, online | None | — | — |

## Work list

In this order. All 12 levels, the secret ones included, load and ride by script (`MH2_UNLOCK`, a 20,000-frame soak),
and a hand playtest reported all good; what is open is narrower:

1. Play coverage: the cities reached through Road Trip progress (not the test picker), riding in the park editor,
   saving after reaching track IDs 8 and up (Daytona, San Francisco, Austin, Halfpipe) through Road Trip (saves after
   picking them in the test picker are refused on purpose), and a full run by hand.
2. Crash reports (15): minidump and a dialog; also bring the README's "What works" and the NOTES state up to date.
3. Config versioning (17).
4. Memory card safety (9): temp file and rename, 3 backups.
5. Widescreen (5, large): find the camera setup, add a Hor+ hook, then 21:9 and 32:9.
6. Controls (10): SDL pads, deadzone, pad remapping.
7. `skip_intro = after_first` (13).
8. RecompLauncher support and a release (19), then achievements (29).

# Mat Hoffman's Pro BMX 2 — PC recompilation

> **Early work in progress.** Expect bugs, crashes and missing effects.

A native Windows build of **Mat Hoffman's Pro BMX 2** (PlayStation 2, USA,
SLUS-20335). The game's own program is translated to C and compiled for the
PC. It is not an emulator: the game code runs natively, and a small runtime
stands in for the PS2 hardware. Graphics run on your GPU through OpenGL.

**No game data is included.** You need your own copy of the game. The launcher
reads the code from your disc image and builds the game on your PC.

## What works

- The intro movies, menus and the road trip videos.
- All 12 levels load and ride, the 4 secret ones included. The road trip
  cities past Chicago and the secret levels were reached with a test picker,
  not by playing up to them.
- Road trip, Session, Free ride and Multiplayer.
- Saving and loading on a memory card (road trip and results-screen saves,
  automatic load at start).
- Music, sound effects and movie sound.
- Keyboard and gamepads: Xbox, DualShock 4, DualSense, Switch Pro and others
  (through SDL 3), with rumble. PlayStation pads (DualShock 4, DualSense)
  should work but are untested: please report how yours works (Issues > New
  issue > Controller report).
- Close to 60 fps in real time (a few slow frames).

Most of this was tested with scripted input, plus some hand play.

Not tested yet: a full road trip by hand, saving in the secret levels, riding
in the park editor, and most of multiplayer. Widescreen (16:9 and 21:9)
widens the 3D view, keeps the HUD and menus at their shape in the middle,
and plays full-screen movies at 4:3. The pictures behind loading screens are
still stretched, and at 21:9 a corner of San Francisco's sky can show plain
blue where the game has no clouds. If the game reaches code that was not translated, it stops
with a message box (see Troubleshooting).

## Requirements

- Windows 10 or 11, 64-bit.
- A GPU with OpenGL 3.3.
- About 1 GB of free disk space.
- Your own disc image of **Mat Hoffman's Pro BMX 2, USA (SLUS-20335),
  version 1.00**: an `.iso`, or a `.bin` + `.cue`. Other regions do not work.

Setting the game up downloads a C compiler and this project's source into the
game's own folder (about 190 MB) and writes nothing outside it.

## Install and play

**With [RecompLauncher](https://recomplauncher.com)**: add the game, pick your
disc image, and let it set the game up. Setting up takes a few minutes: it
translates and compiles the game on your PC. Then press Play. Do not skip the
setup: without it, Play does nothing.

**From a copy of this repository** (developers), there is also a launcher with
a window of its own. It needs Python 3 with Tk:

1. Run `python launcher/mh2launcher.py`.
2. Choose your disc image on the **Build** tab.
3. Click **Download** on the **Update** tab, then **Build the game** on the
   **Build** tab.
4. Click **Play** on the **Play** tab.

After you pull new code, build again. Builds keep your settings and memory
card saves.

## Controls

The keyboard defaults are below. Change them in RecompLauncher's settings for
the game.

| PS2 | Keyboard |
|---|---|
| D-pad | Arrow keys |
| Left stick | W A S D |
| Right stick | Numpad 8 4 2 6 |
| Cross | K or Space |
| Circle | L |
| Square | J |
| Triangle | I |
| L1 / R1 | Q / E |
| L2 / R2 | 1 / 3 |
| L3 / R3 | Z / C |
| Start | Enter |
| Select | Backspace or Right Shift |

A gamepad works as the PS2 pad: Xbox (A = Cross, B = Circle, X = Square,
Y = Triangle), DualShock 4 and DualSense (the same buttons; touchpad click =
Select), Switch Pro and others, read through SDL 3 (`SDL3.dll` next to the
game). Without SDL3.dll only Xbox-style (XInput) pads work. A second gamepad
is player 2; any mix of pads works. Pads can be plugged in and out while
playing. If a pad acts wrong when the game is started from Steam, turn off
Steam Input for the game. **F11** or **Alt+Enter** toggles fullscreen.
**F12** saves a screenshot at the window's size, without the pause menu, as
`game\screenshots\mh2_<date>_<time>.png` (`_2`, `_3` ... for more in the same second). Started from Steam, Steam's own
screenshot (also F12 by default) may be taken too.

In the game: press Start once to skip the intro movie, and Start again at the
title. On the results screen, Circle saves and Cross continues.

**Esc** (or Select+Start on a gamepad: Back+Start on an Xbox pad) pauses the
game and opens a menu with settings and Exit. Its changes are saved to `game\mh2.ini`.

For a bug report, **Game > Copy log** in that menu puts the end of this run's
log (1 MB at most) on the clipboard; paste it into the issue. **The log shows
folder paths**, such as the game's folder and your disc image's. Your Windows
user folder, written out in full, shows as `%USERPROFILE%`; other folder names
(and a short 8.3 form of a path) stay. Read it before you post it.

## Settings

RecompLauncher's settings for the game and the in-game menu edit
`game\mh2.ini`: internal resolution, window size, fullscreen, picture shape,
picture filter, volume, vsync, gamepads, vibration and the key bindings.
Delete the file to get the defaults back. Widescreen is the pause menu's
Widescreen row, or `widescreen = 16:9` or `21:9` in mh2.ini; the HUD and
menus row (`hud = center` or `stretch`) picks how the 2D is drawn with it.

**Monitor:** the pause menu (Esc) has a **Monitor** row: Auto, Primary, or one
of your monitors by its own name (for example `Dell AW3418DW`). The window
moves there at the next start. In `mh2.ini` it is `monitor = auto`, `primary`,
or any part of the name. If that monitor is not connected, the game opens on
the primary one. Auto picks a 3440x1440 monitor, else a second monitor, else
the primary one. Two monitors with the same name are told apart as `Name` and
`Name#2`.

## Saves

The memory card is the folder `game\memcard\mc0`. Back it up to keep your saves.

The game also copies the card before the first save of each run, to
`game\memcard\backup1` (the newest), `backup2` and `backup3`. To go back to
one, close the game, then replace the contents of `mc0` with the contents of
that backup.

## Troubleshooting

- **"is not a disc image" or "does not match":** check that the image is the
  USA version 1.00 (SLUS-20335) and is not compressed.
- **A message box says the game called code that was not recompiled:** please
  open an issue with the address from the message and what you were doing.
  The address is also written to `game\missing_entries.txt`.
- **A message box says the game stopped because of an error:** the game saved
  a crash report on this PC (nothing is sent anywhere): a short `-crash.txt`, a
  small `-crash.dmp`, the run's log and a copy of `mh2.ini`, in
  `%LOCALAPPDATA%\MatHoffman2Recomp\logs` (the newest 10 runs are kept), or
  `mh2_crash.txt` and `mh2_crash.dmp` in the game folder if that folder could
  not be made. Attach the files the box lists; reporting is your choice. They show
  folder names, and the `.dmp` holds pieces of the game's memory (thread
  stacks), so look before you post them.
- **The game closes without a message:** `game\mh2.log` holds the game's own
  messages. Attach its last lines to an issue.
- **For a detailed bug report:** set **Log detail** to Verbose in the launcher's
  settings (`log_level = verbose` in `game\mh2.ini`), play until the problem
  shows, then use **Copy log**. Verbose adds memory card, gamepad and
  frame-timing lines (usually a few MB an hour); set it back to Normal afterwards.

## Building from source (developers)

The launcher does all of this for you. To work on the code directly:

- `mhrecomp/tools/recomp_ee.py`, `recomp_iop.py` and `recomp_vu.py` translate
  the game's main CPU, the sound driver (`PS2SOUND.IRX`) and the VU1 programs
  to C. `vu_recipe.json` says where each VU1 program is in the game's files,
  so they are rebuilt from your disc.
- `mhrecomp/runtime/` is the hardware runtime: GS on OpenGL (on worker
  threads), VIF/VU, IPU movies, SPU2 sound, CD streaming, pad, memory card,
  kernel.
- `mhrecomp/regen.sh` and `mhrecomp/build.sh` regenerate the code and build
  `mh2.exe` with clang. They expect the disc's files extracted to `disc\`
  next to `mhrecomp\` (`tools/isoextract.py`), and the sound driver and VU1
  code in `gen_iop\` and `gen_vu\` (`tools/recomp_iop.py`, `recomp_vu.py`).
- `mhrecomp/NOTES.md` holds the research notes, test routes and current state.
- `launcher/ps2launcher.py` is the program RecompLauncher runs (shared with the
  WRC project); `launcher/game.json` is this game's profile for it.
  `python -I launcher/mkmanifest.py` writes `recomplauncher.json` from the
  profile, and `sh launcher/release.sh v1.2.3` packs a release zip: that
  launcher with the official embeddable Python, which is signed, so virus
  scanners flag it less than a packed program. Set
  `PY_EMBED_ZIP=<python-3.12.8-embed-amd64.zip>`, from python.org: exactly that
  version, as every file in it is checked.
- `launcher/mh2launcher.py` is the launcher with a window;
  `launcher/build_exe.sh` packs it.
- `build_exe.sh` needs PyInstaller, and takes `PYI_SRC=<a PyInstaller source
  tree with a bootloader built from source>`: virus scanners flag its prebuilt
  bootloader more often.

Never commit game data: no disc images, extracted files or generated code.
The `.gitignore` only lets source files in.

## License

The code in this repository is under the [MIT License](LICENSE). It grants no
rights to Mat Hoffman's Pro BMX 2 or its data, which belong to their owners.
This project is not affiliated with or endorsed by them.

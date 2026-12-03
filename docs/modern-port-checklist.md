# Modern Port Checklist

What an older game needs before it counts as playable on a modern PC.
It applies to static recomps (PS1, PS2, N64) and source ports alike.

Each feature has a tier and acceptance criteria. A feature is done only when every criterion passes on real hardware.

| Tier | Meaning |
|------|---------|
| **P0** | Required for release. The game is not "playable" without it. |
| **P1** | Expected by players. Ship it in the first update at the latest. |
| **P2** | Nice to have. Build it after P0 and P1 are stable. |

---

## 0. Ground rules

- Never change game logic to get a graphics or input feature. Hook at the boundary: GPU commands, pad reads, memory-card calls, timers.
- Keep an "original" mode for every enhancement. Players and testers must be able to compare against stock behaviour.
- Read settings once at startup or on change. Never call `getenv`, read a file, or parse a string per frame, draw, or instruction.
- Every option the menu exposes must also exist in the config file and on the command line, for scripted test runs.
- Log the GPU, driver, API, resolution, and every non-default setting at startup.

---

## 1. In-game settings menu (P0)

An overlay menu, separate from the game's own menus, that opens at any time.

### Requirements

- Opens from a keyboard key (default `F1`) and a pad chord (default `Back + Start`). Both are rebindable.
- Pauses emulated time while open. Audio pauses or ducks.
- Fully usable with keyboard, mouse, and gamepad. No setting needs the mouse.
- Changes apply live where possible. Settings that need a restart say so on the same line.
- "Apply", "Revert", and "Reset to defaults" on every page.
- Scales with output resolution. Readable at 720p and at 5120x1440.
- Stays inside the 16:9 safe area on ultrawide screens.
- Never draws into the game's framebuffer. It must not show up in screenshots unless the user asks.

### Pages

| Page | Contents |
|------|----------|
| Display | API, monitor, window mode, resolution, refresh rate, VSync, frame cap, HDR |
| Graphics | Internal resolution scale, aspect ratio, FOV, AA, texture filtering, ReShade toggle, RT/GI |
| Controls | Device list, per-action rebinding, deadzones, sensitivity, rumble, glyph style |
| Audio | Master, music, SFX, voice volume; output device; latency |
| Game | Language, subtitles, cheats or debug options the original game shipped |
| Saves | Slot list, import, export, backup folder |
| Performance | FPS counter, frame-time graph, CPU/GPU timing, shader cache status |

### Acceptance

- [ ] Menu opens and closes 100 times in a row without a crash or stuck input.
- [ ] Every setting survives a restart.
- [ ] A pad-only player can change every setting and exit the game.
- [ ] A corrupt config file falls back to defaults and logs one warning.

---

## 2. Modern graphics API (P0)

### Backends

| Backend | Tier | Notes |
|---------|------|-------|
| Vulkan 1.3 | P0 | Default on Windows and Linux. Needed for ray tracing on Linux. |
| Direct3D 12 | P1 | Default fallback on Windows. Needed for some overlays and capture tools. |
| OpenGL 4.6 | P1 | Compatibility fallback for old or broken drivers. No RT. |
| Metal (via MoltenVK) | P2 | macOS only. |

### Requirements

- One renderer interface. Backends implement it; game code never calls an API directly.
- Translate the original GPU's command stream (GTE/GPU, GS, RDP) into modern draws. Batch by state; do not issue one draw per primitive.
- Emulate original blending, dithering, and depth quirks in shaders. Each quirk gets an "accurate" and an "enhanced" path.
- Upload textures through a cache keyed by VRAM address, format, and palette. Invalidate on write.
- Persist compiled pipelines/shaders to disk. Second launch must not stutter.
- Handle device loss, window resize, and monitor change without a restart.
- Validation layers clean in debug builds.

### Acceptance

- [ ] Same scene matches pixel-for-pixel across backends at native resolution with enhancements off.
- [ ] No shader-compile stutter above 2 ms on the second run of a level.
- [ ] Alt-tab, resize, and monitor hot-plug 20 times each without a crash or black screen.
- [ ] Runs on one NVIDIA, one AMD, and one Intel GPU.

---

## 3. Display and window (P0)

- Window modes: windowed, borderless fullscreen, exclusive fullscreen.
- Monitor picker by name, not index. Remember the choice by monitor name and fall back to primary if it is gone.
- Any refresh rate the monitor reports. VRR (G-Sync/FreeSync) works in borderless and exclusive modes.
- VSync on, off, and adaptive. Frame cap in 1 fps steps.
- Correct DPI handling. No blurry Windows bitmap scaling.
- HDR output (P2): scRGB or HDR10, with paper-white and peak-nits sliders. Original SDR content maps into it without clipping.

---

## 4. Resolution scaling (P0)

- Internal render resolution: 1x to 8x native, plus "match output".
- Separate output resolution. Scale the final image with a chosen filter: nearest, bilinear, sharp-bilinear, or FSR 1.
- Upscalers (P2): FSR 2/3, DLSS, XeSS when motion vectors exist. A recomp usually has to generate motion vectors from transformed vertices first.
- 2D layers (HUD, text, FMV, pre-rendered backgrounds) scale separately from 3D, so they do not shimmer or misalign.
- Fix the classic upscale artifacts: texture seams, sprite gaps, polygon cracks, sub-pixel jitter. PS1 needs PGXP-style precision for vertices.

### Acceptance

- [ ] 4x internal at 3440x1440 holds the target frame rate on the reference GPU.
- [ ] No seams on tiled UI or fonts at 1x, 2x, 4x, and 8x.

---

## 5. Widescreen up to 32:9 (P0 for 16:9 and 21:9, P1 for 32:9)

### Supported ratios

4:3 (original), 16:10, 16:9, 21:9 (2560x1080, 3440x1440), 32:9 (3840x1080, 5120x1440), and custom.

### Requirements

- **Hor+ FOV.** Keep vertical FOV fixed and widen horizontal FOV. Patch the projection at the game's matrix setup, not per vertex.
- **Culling.** Widen the game's frustum and object culling so nothing pops in at the screen edges. Test at 32:9; it shows every culling bug.
- **LOD and draw distance.** Objects at the new edges must use the same LOD as the centre.
- **HUD anchoring.** Each HUD element anchors left, centre, or right. Offer "HUD at 16:9" so elements do not reach the far edges of a 32:9 screen.
- **2D content.** FMV, pre-rendered backgrounds, menus, and loading screens pillarbox to their own ratio. Fill bars with black, blur, or a border image.
- **Sky and backdrops.** Stretch or extend skyboxes so no edge of the box shows.
- **FOV slider.** ±20 degrees on top of the ratio-corrected value.
- **Camera-bound logic.** Some games spawn or despawn objects off screen. Keep gameplay culling at the original FOV if widening it changes behaviour.

### Acceptance

- [ ] Every level and menu checked at 4:3, 16:9, 21:9, and 32:9.
- [ ] No pop-in, missing geometry, or stretched HUD at 32:9.
- [ ] FMV plays at its own ratio with correct bars.

---

## 6. Anti-aliasing (P1)

| Method | Cost | Notes |
|--------|------|-------|
| SSAA (via resolution scale) | High | Best quality. Free once resolution scaling exists. |
| MSAA 2x/4x/8x | Medium | Needs care with the game's alpha-tested textures; add alpha-to-coverage. |
| FXAA | Low | Post-process. Blurs text; apply before the HUD. |
| SMAA 1x/T2x | Low–medium | Better edges than FXAA. |
| TAA | Medium | Needs motion vectors and jitter. Ghosting risk on 2D sprites. |

- Apply AA to the 3D layer only. HUD and text stay sharp.
- Allow combinations, for example 2x scale plus SMAA.

---

## 7. ReShade support (P1)

- Work with ReShade on every backend it supports (Vulkan, D3D12, OpenGL).
- Expose a real depth buffer. Write a linear or standard depth target for the 3D layer, never one that includes the HUD.
- Keep the HUD out of the depth buffer so depth-of-field and SSAO effects do not wrap around it.
- Support ReShade's add-on API (P2): hand it the 3D-only colour and depth before the HUD pass, so effects skip the UI.
- Do not conflict with the in-game menu. Default keys must not overlap (`Home` for ReShade, `F1` for the menu).
- Document the install steps and which backend DLL name to use.

### Acceptance

- [ ] A depth-based shader (SSAO or DOF) lines up with geometry at 16:9 and 32:9.
- [ ] The HUD shows no depth effects.

---

## 8. Ray tracing and global illumination (P2)

This is the hardest item. Old games have no world-space scene, no materials, and often no normals. Plan for a large effort.

### Prerequisites

1. **Scene reconstruction.** Capture transformed geometry in world space, not screen space. On PS1 this means hooking the GTE before projection.
2. **Stable mesh identity.** Hash vertex data and texture so a mesh is recognised frame to frame.
3. **Materials.** Map each texture hash to albedo, roughness, metal, emissive, and normal. Ship a replacement-asset pack format for this.
4. **Lights.** Read the game's light data where it exists. Otherwise, author lights per level in a data file.
5. **Acceleration structures.** Build BLAS per mesh and TLAS per frame. Rebuild only what moved.

### Features, in build order

| Feature | Method | Notes |
|---------|--------|-------|
| RT shadows | 1 ray per pixel per light | Easiest win. Replaces blob shadows. |
| RT ambient occlusion | Short rays | Cheap, large visual gain. |
| Global illumination | DDGI probes, or ReSTIR GI | DDGI is stable and scales; ReSTIR is higher quality. |
| RT reflections | Glossy rays on marked materials | Needs good roughness values. |
| Path tracing | Full | Only with a denoiser (NRD, or vendor equivalents). |

### Requirements

- Vulkan ray tracing (`VK_KHR_ray_tracing_pipeline` or ray queries) and DXR 1.1.
- A denoiser for every RT effect.
- A non-RT GI fallback for GPUs without RT: SSGI or baked light probes.
- A per-effect toggle and a quality preset in the menu.
- Original lighting stays available as the default.

### Reference

NVIDIA RTX Remix does this for fixed-function D3D8/D3D9 games. Its asset and capture model is a good design reference for a recomp's own path.

---

## 9. Save files (P0)

- Translate memory-card, controller-pak, or EEPROM calls into files on disk.
- Store saves under the user's profile (`%APPDATA%\<Game>\saves` on Windows), never next to the executable.
- One file per slot or card, in a documented format. Keep raw card images importable and exportable for emulator users.
- Write atomically: write to a temp file, flush, then rename. A crash mid-save must never corrupt the old save.
- Keep the last 3 versions of each save as backups.
- Save states (P1): full-state snapshot in the menu, 10 slots, with a thumbnail and timestamp. Mark them as version-specific.
- Cloud sync friendliness (P2): saves are small files with stable names, so Steam Cloud or other tools can sync them.

### Acceptance

- [ ] Kill the process during a save 50 times. The previous save loads every time.
- [ ] A save made in the original game, imported from a card image, loads.

---

## 10. Controller support and remapping (P0)

### Devices

- Use SDL3 (or SDL2) gamepad API for Xbox, PlayStation, Switch Pro, and generic pads.
- Keyboard and mouse as a full input device.
- Hot-plug: connect and disconnect at any time without losing bindings.
- Multiple players: assign devices to ports in the menu.

### Remapping

- Rebind every original button and axis to any pad button, axis, key, or mouse button.
- Analog-to-digital and digital-to-analog mapping, for games that had only a D-pad or only sticks.
- Per-stick deadzone (inner and outer), response curve, and invert.
- Trigger thresholds for games that expect digital L2/R2.
- Profiles: save, load, and set a default per device type.
- Glyphs: show Xbox, PlayStation, or Switch button icons to match the connected pad, including in the game's own prompts where they can be replaced.
- Rumble: map the original vibration motors to the pad. Strength slider and off switch.
- Gyro aiming (P2) for PlayStation and Switch pads.

### Acceptance

- [ ] Every original input reachable from keyboard alone and pad alone.
- [ ] Unplug a pad during play; the game pauses and resumes on reconnect.
- [ ] Bindings survive a restart and a different USB port.

---

## 11. Optimizations (P0)

### Frame pacing

- Hit the original logic rate exactly (for example 59.94 or 50 Hz) with even frame times.
- High frame rate (P1): run rendering above the logic rate with interpolation, or uncap logic only where the game is delta-time safe. Never change game speed.
- Frame-time graph in the menu. Target 99th percentile within 1 ms of the mean.

### CPU

- Static recomps: compile with full optimization and link-time optimization. Profile the hottest recompiled functions first.
- Remove per-instruction checks from release builds. No logging, `getenv`, or debug branches on hot paths.
- Run audio and file I/O on their own threads. The game thread never blocks on disk.

### GPU

- Batch draws and minimise state changes.
- Persistent shader and pipeline cache.
- Async texture upload.
- GPU timing queries per pass, shown in the performance page.

### Loading

- Load disc images or extracted files from SSD-friendly formats. Remove original seek delays unless a game depends on them.
- Keep an "accurate load timing" option for games that break without delays.

### Acceptance

- [ ] Reference PC holds the target frame rate at 4x internal resolution, 32:9, SMAA, no RT.
- [ ] No hitch over 8 ms in a 10-minute play session after the shader cache is warm.

### Multithreaded rendering

- Run emulation and rendering on separate threads. The game thread hands each frame's GPU commands to a render thread through a queue.
- Keep the queue at most 1 frame deep, so threading adds no input latency.
- Record command buffers on several threads (Vulkan, D3D12). Split by pass or by draw range.
- Software renderers: split the screen into tiles or bands, one worker thread per band.
- Upload textures and compile pipelines on background threads.
- Sync points are explicit: VRAM reads back to the game, framebuffer copies, and present. Flush the queue only there.
- A setting picks the thread count: `auto` (cores minus 2) or a number. `1` gives the single-thread path for debugging.
- Output must match the single-thread path pixel for pixel.

### Acceptance

- [ ] Same golden images with 1 thread and with `auto`.
- [ ] Render-thread time per frame shown in the performance page.
- [ ] No added latency against the single-thread path (section 21).
- [ ] 10 minutes of play under a thread sanitizer with no data races.
---

## 12. Audio (P1)

- Output through a modern API (WASAPI, or SDL3 audio) at 48 kHz.
- Volume sliders per bus, matching the game's mixer where it has one.
- Output device picker and hot-swap.
- Latency setting. Default under 40 ms.
- Keep audio in sync at uncapped frame rates.

---

## 13. Quality-of-life (P1 unless noted)

- Fast-forward and pause keys.
- Skip intros after the first launch (P0 for every game). The first launch plays every logo and intro movie once. Later launches skip them. A menu option, `skip_intro = after_first | always | never`, defaults to `after_first`. Store the first-launch flag in the settings file, so deleting it plays them again.
  - [ ] First launch shows every intro; second launch reaches the title screen with none.
  - [ ] Movies picked from the game's own menus still play.
- Screenshot key that saves at output resolution, with and without the HUD.
- Achievements (P2): see section 29.
- Accessibility: subtitle size, colour-blind filters, hold-to-toggle options.
- Clean exit: "Quit" in the menu returns a 0 exit code and saves settings.

---

## 14. Disc and asset handling (P0)

> **Warning:** Never ship game code, assets, or BIOS files. The player supplies their own copy.

- Accept the common dump formats: BIN/CUE, ISO, CHD, and raw cartridge ROMs (z64/n64/v64 byte orders).
- Hash the image (SHA-1 or CRC32 per track) and match it against a table of known dumps (Redump, No-Intro).
- Report the exact region and revision found. Name what is wrong if the image is unsupported, bad, or modified.
- Check the disc serial before the hash, so a wrong game fails fast with a clear message.
- Extract or index assets on first run only. Cache the result and re-check only when the image changes.
- Recompiled code must match the supported revision. Refuse other revisions instead of running and crashing.

### Acceptance

- [ ] Each supported revision is detected by name.
- [ ] A wrong game, a bad dump, and a modified dump each give a distinct message.
- [ ] The release archive contains no copyrighted game data.

---

## 15. Logging and crash reporting (P0)

- Write a log file per session under the user profile. Keep the last 10.
- Log levels: error, warning, info, debug. Release builds default to info.
- On a crash, write a minidump (Windows) or core file, plus the log and current config.
- Show a crash dialog with the file location and a "copy to clipboard" button.
- Add "Open log folder" and "Copy log" to the settings menu.
- Never log personal data. Strip user names from paths in logs that players will share.

### Acceptance

- [ ] A forced crash produces a dump, log, and config in one folder.
- [ ] The dump opens in a debugger with symbols from the matching build.

---

## 16. Automated regression testing (P0)

- **Input replays.** Record pad input per frame to a file. Play it back with fixed timing and nopad mode.
- **Deterministic runs.** Fixed RNG seed, fixed frame timing, and no wall-clock reads during a test.
- **Golden images.** Capture screenshots at fixed frames. Compare against stored references with a tolerance.
- **Per-backend runs.** Run the same replay on Vulkan, D3D12, and OpenGL.
- **Performance runs.** Record frame times along a fixed route. Fail if the 99th percentile regresses by more than 10%.
- Run the suite on every release build. Store failing images next to the reference for review.

### Acceptance

- [ ] At least 1 replay per level or major mode.
- [ ] The same build gives identical images across 3 runs.

---

## 17. Config versioning (P0)

- Store a `version` field in the config file.
- Migrate each older version forward one step at a time. Keep every migration in code.
- Ignore and log unknown keys. Never crash on them.
- Back up the old config before migrating.
- Clamp every value to its valid range on load.

### Acceptance

- [ ] A config from every released version loads in the newest build.
- [ ] Out-of-range values load as the nearest valid value.

---

## 18. Third-party licences (P0)

- Keep a `THIRD_PARTY_LICENSES` file listing every library, its version, and its licence text.
- Check the terms of each SDK before shipping. DLSS, XeSS, and some console-SDK headers have their own distribution rules.
- ReShade is installed by the player, not bundled, unless its licence allows it.
- Show the licence list in the menu's About page.

---

## 19. Packaging and updates (P1)

- One portable zip and, optionally, one installer.
- Settings and saves live outside the install folder, so updates never touch them.
- A version string in the window title, the log, and the About page.
- An optional update check that only reads a version file. It never downloads or installs without the player's yes.
- Release notes with every version.
- Launcher integration: a manifest for launchers or front-ends, with prepare and run commands.

---

## 20. Linux and Steam Deck (P1)

- Native Linux build, or verified Proton support with Vulkan.
- Follow XDG paths on Linux: `~/.config` for settings, `~/.local/share` for saves.
- Steam Deck preset: 1280x800 (16:10), 40/60 Hz options, a TDP-friendly quality level.
- Menu text readable on a 7-inch screen.
- Suspend and resume without audio or input loss.
- On-screen keyboard support for any text field.

### Acceptance

- [ ] Plays start to finish on a Steam Deck at a steady 60 fps or 40 fps preset.
- [ ] Suspend and resume 20 times without a crash.

---

## 21. Input latency (P1)

- Measure button-press-to-photon latency with a high-speed camera or a latency tester. Record it per backend.
- Poll input as late as possible before the game reads it.
- Keep the render queue at 1 frame or less. Offer a "low latency" mode.
- Support NVIDIA Reflex and AMD Anti-Lag where available.
- Exclusive fullscreen and VRR as the low-latency path.
- Optional run-ahead (P2) for games with fixed internal lag. This needs fast save states.

### Acceptance

- [ ] Latency in low-latency mode is no worse than the original console on a CRT plus 1 frame.

---

## 22. Per-game patch database (P1)

- Keep game-specific fixes in a data file, keyed by game ID and revision.
- Patch types: memory writes, function hooks, timing hacks, widescreen values, culling values, texture hash fixes.
- Each patch has a name, a description, a default state, and a menu toggle where safe.
- The core runtime never contains `if (game == X)` branches.
- Validate the file at load. Log and skip a bad patch instead of crashing.

---

## 23. Texture replacement (P1)

- Hash each texture by its data and palette. Use the same hash as the ray-tracing material system (section 8).
- Load replacement textures from a pack folder: PNG for authoring, DDS/KTX2 with BC7 compression for release.
- Dump mode: write every new texture hash and image to disk for pack authors.
- Support higher resolution than the original. Keep UV mapping and alpha behaviour correct.
- Load packs on a background thread. Show the original until the replacement is ready.
- Memory budget setting, so large packs do not exhaust VRAM.

### Acceptance

- [ ] A 4x texture pack loads with no stutter after the first visit to a level.
- [ ] Dump mode captures every texture in a level in one pass.

---

## 24. Localization (P1)

- Every menu string lives in a translation file. No strings in code.
- UTF-8 throughout, with fonts covering Latin, Cyrillic, Greek, CJK, and Korean.
- Text layout handles longer strings without clipping. German runs about 30% longer than English.
- Language picker in the menu, separate from the game's own language.
- Date, number, and key-name formats follow the chosen language.

---

## 25. Mod loader (P2)

- A `mods` folder with one folder per mod and a manifest (name, version, author, game revision).
- Mods can supply textures, audio, data files, and patch-database entries.
- Load order set in the menu. Later mods override earlier ones.
- Detect conflicts and list them.
- A "disable all mods" switch, and a startup key to boot without mods.
- Code mods, if allowed, run only from the user's own mods folder and are clearly marked as unsafe.

---

## 26. Photo mode (P2)

- Pause the game and detach a free camera, limited to a radius around the player.
- Hide the HUD, adjust FOV, roll, depth of field, and exposure.
- Capture at up to 4x the output resolution, as PNG or EXR.
- Restore the exact game state when photo mode closes.

---

## 27. Frame generation (P2)

- FSR 3 frame generation and DLSS frame generation, where the hardware supports them.
- Needs motion vectors and a depth buffer without the HUD. Reuse the TAA and upscaler inputs (sections 4 and 6).
- Draw the HUD after generation, or pass it as a separate layer, so it does not smear.
- Pair it with a latency reducer (section 21). Show a warning that it adds latency.
- Off by default.

---

## 28. Online play (P2)

- Rollback netplay for games with local multiplayer.
- Requires fully deterministic game logic: no wall-clock reads, no uninitialised memory, fixed float behaviour.
- Requires fast save states: under 2 ms to save and load.
- Desync detection: compare a hash of game state every frame. Report the first frame that differs.
- Connection by direct IP or a relay. Never expose the player's IP without telling them.
- Input delay and rollback window settings in the menu.

### Acceptance

- [ ] 30 minutes of play at 100 ms simulated latency with no desync.

---

## 29. Platform integration (P2)

- **Steam Input.** Expose the game's actions to Steam Input, or turn Steam Input off cleanly so the built-in remapper works alone.
- **Achievements.** Read game memory for unlock conditions. Keep definitions in a data file. Show unlocks in the overlay menu.
- **Rich presence.** Current level or mode, through Discord or Steam where available.
- Every integration is optional and off by default when its platform is absent.

---

## 30. Test matrix

Run before every release.

| Area | Configurations |
|------|----------------|
| APIs | Vulkan, D3D12, OpenGL |
| GPUs | NVIDIA, AMD, Intel |
| Ratios | 4:3, 16:9, 21:9, 32:9 |
| Scale | 1x, 4x, 8x |
| Input | Keyboard only, Xbox pad, PlayStation pad, hot-plug |
| Saves | New save, load, crash mid-save, import card image |
| Discs | Each supported revision, wrong game, bad dump |
| Platforms | Windows, Linux or Proton, Steam Deck |
| Config | Fresh install, config from every past release |
| Regression | Full replay suite on every backend |
| Session | 1 full playthrough, or every level once |

Record pass or fail with a screenshot for each cell. A feature with an untested cell is not done.

---

## 31. Build order

1. Disc handling, logging, and crash reporting.
2. Graphics backend, display, and resolution scaling.
3. Input replays and golden-image tests.
4. Save files, controller support, and config versioning.
5. Settings menu.
6. Widescreen, HUD anchoring, and the per-game patch database.
7. Optimizations, frame pacing, and input latency.
8. Anti-aliasing and ReShade.
9. Audio, localization, and quality-of-life.
10. Packaging, updates, Linux and Steam Deck. Check licences before the first release.
11. Texture replacement and mod loader.
12. Photo mode, frame generation, and platform integration.
13. Ray tracing and GI.
14. Online play.

When able: multithreaded rendering (section 11). Fit it in whenever a step touches the renderer; it needs no fixed slot.

# SDL 3.4.20 (SDL3.dll)

`SDL3.dll` is the official Windows x64 build of SDL 3.4.20 from
https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20
(SDL3-3.4.20-win32-x64.zip), unchanged. It is the same file the Dave Mirra BMX 2
and WRC recomps use (SHA-256 66844f10251cc1c10619ed5d8e4e3224f564900ee6d69ba87d63de782addae40).

The game loads it at run time from its own folder (`runtime/sdlpad_win.c`) to read
PlayStation, Switch and other gamepads. `build.sh` copies it next to `build/mh2.exe`;
both launchers copy it next to `game/mh2.exe`. Licence: zlib (`LICENSE.txt`).

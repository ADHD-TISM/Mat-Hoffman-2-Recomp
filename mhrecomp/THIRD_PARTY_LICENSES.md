# Third-party licences

The game program (`mh2.exe`) is built on the player's PC from this folder (`mhrecomp/`), with the
llvm-mingw toolchain that the launcher downloads. This file lists every outside part that ends up in the
program, or that its source is based on, with its licence.

| Part | Version | Where it is | Licence |
|---|---|---|---|
| mingw-w64 runtime (CRT start-up, math and helper code) | llvm-mingw 20261104 (UCRT) | linked into `mh2.exe` (`-static`) | ZPL 2.1, parts public domain |
| LLVM compiler-rt builtins | llvm-mingw 20261104 | linked into `mh2.exe` | Apache 2.0 with LLVM Exceptions |
| AMD FidelityFX Super Resolution 1 (algorithm) | FSR 1.0 | `runtime/gs_gl.c`, `filter = fsr` | MIT |
| Sharp-bilinear (method) | - | `runtime/gs_gl.c`, `filter = sharp` | no code copied |
| SDL (Simple DirectMedia Layer) | 3.4.20, official Windows x64 build | `third_party/sdl3/SDL3.dll`, copied next to `mh2.exe`; loaded at run time for gamepads (`runtime/sdlpad_win.c`) | zlib |

Not part of the program:

- The llvm-mingw toolchain and the embeddable Python are tools the launcher downloads to build the game; they
  are not shipped in `mh2.exe`. Their licences are in `tools/llvm-mingw/LICENSE.TXT` and
  `tools/python/LICENSE.txt` after setup.
- Release zips carry the launcher's own `THIRD_PARTY_NOTICES.txt` (the embedded Python's licence).
- `winpthreads` is not linked (the runtime uses Windows threads directly).
- Windows system libraries (UCRT, OpenGL, XInput, WinMM, GDI) are used from Windows and not shipped.
- `SDL3.dll` is not linked into `mh2.exe`: it is a separate file next to it, shipped unchanged (see SDL below).
- No SDK with its own distribution rules (DLSS, XeSS, console SDK headers) is used. ReShade is not bundled.

## mingw-w64 runtime

- Source: https://www.mingw-w64.org/ (as packaged in llvm-mingw, https://github.com/mstorsjo/llvm-mingw)
- The full list of the runtime's licences is `x86_64-w64-mingw32/share/mingw32/COPYING.MinGW-w64-runtime.txt`
  in the toolchain. The main licence:

```
With exception of certain parts that are prominently marked as being
in the Public Domain, BSD, or LGPL this Software is provided under the
Zope Public License (ZPL) Version 2.1.

Copyright (c) 2009 - 2013 by the mingw-w64 project

See the AUTHORS file for the list of contributors to the mingw-w64 project.

This license has been certified as open source. It has also been designated
as GPL compatible by the Free Software Foundation (FSF).

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

   1. Redistributions in source code must retain the accompanying copyright
      notice, this list of conditions, and the following disclaimer.
   2. Redistributions in binary form must reproduce the accompanying
      copyright notice, this list of conditions, and the following disclaimer
      in the documentation and/or other materials provided with the
      distribution.
   3. Names of the copyright holders must not be used to endorse or promote
      products derived from this software without prior written permission
      from the copyright holders.
   4. The right to distribute this software or to use it for any purpose does
      not give you the right to use Servicemarks (sm) or Trademarks (tm) of
      the copyright holders.  Use of them is covered by separate agreement
      with the copyright holders.
   5. If any files are modified, you must cause the modified files to carry
      prominent notices stating that you changed the files and the date of
      any change.

Disclaimer

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS ``AS IS'' AND ANY EXPRESSED
OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO
EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY DIRECT, INDIRECT,
INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, 
OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE,
EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## LLVM compiler-rt

- Source: https://llvm.org/ (as packaged in llvm-mingw)
- Licence: Apache License 2.0 with LLVM Exceptions (full text: `tools/llvm-mingw/LICENSE.TXT`). The exception
  that covers code the compiler embeds in a program:

```
---- LLVM Exceptions to the Apache 2.0 License ----

As an exception, if, as a result of your compiling your source code, portions
of this Software are embedded into an Object form of such source code, you
may redistribute such embedded portions in such Object form without complying
with the conditions of Sections 4(a), 4(b) and 4(d) of the License.

In addition, if you combine or link compiled forms of this Software with
software that is licensed under the GPLv2 ("Combined Software") and if a
court of competent jurisdiction determines that the patent provision (Section
3), the indemnity provision (Section 9) or other Section of the License
conflicts with the conditions of the GPLv2, you may retroactively and
prospectively choose to deem waived or otherwise exclude such Section(s) of
the License, but only in their entirety and only with respect to the Combined
Software.
```

## AMD FidelityFX Super Resolution 1 (FSR 1)

- Used in: `mhrecomp/runtime/gs_gl.c`, the `filter = fsr` present shaders (`efs_src`, `rfs_src`).
- What: the EASU upscaling pass and the RCAS sharpening pass, rewritten in GLSL 3.30 from AMD's published algorithm.
- Source: AMD FidelityFX FSR 1, https://github.com/GPUOpen-Effects/FidelityFX-FSR
- Licence: MIT.

```
Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

## Sharp-bilinear

- Used in: `mhrecomp/runtime/gs_gl.c`, the `filter = sharp` shader (`sfs_src`).
- What: the common sharp-bilinear method (whole-factor nearest enlargement, then one bilinear step), written here from its description.
- No outside code is copied.

## SDL

- Source: https://www.libsdl.org/ , https://github.com/libsdl-org/SDL (release-3.4.20,
  SDL3-3.4.20-win32-x64.zip, `SDL3.dll` unchanged; also in `third_party/sdl3/LICENSE.txt`)

```
Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

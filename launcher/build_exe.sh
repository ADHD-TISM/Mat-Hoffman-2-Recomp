#!/bin/sh
# Build the launcher: "Mat Hoffman's Pro BMX 2 Launcher.exe" with its _internal folder (Python and the packed
# files), both put in the repository folder. The program needs _internal next to it.
# One-folder mode, not one-file: a one-file program unpacks itself to a temporary folder at every start, which
# virus scanners read as a dropper (VirusTotal 2026-12-01: 7 of 69 engines flagged the one-file build).
# Windows only, run from Git Bash: the result is a Windows program.
# Needs Python 3 with Tk and PyInstaller 6 or later (python -m pip install pyinstaller).
# DIST=<folder> puts the program there instead of the repository folder. An _internal folder there is replaced
# only if this launcher is next to it: every one-folder PyInstaller program has a folder of that name.
# Not caught: a folder with another program's _internal and an old copy of this launcher (the one-file build
# had no _internal of its own). Do not point DIST at another program's folder.
# PYI_SRC=<a PyInstaller source tree> builds with that PyInstaller and its bootloader, built from source by
# launcher/build_bootloader.sh (fewer false alarms from virus scanners than the prebuilt one). Without it, the
# installed PyInstaller is used. It replaces any PYTHONPATH.
set -e
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) ;;
    *) echo "launcher/build_exe.sh builds the Windows program: run it from Git Bash on Windows" >&2; exit 2;;
esac
if [ -n "$PYI_SRC" ]; then
    SRC_DIR=$(CDPATH= cd -- "$PYI_SRC" 2>/dev/null && pwd) || { echo "no folder $PYI_SRC" >&2; exit 2; }
    PYI_SRC=$SRC_DIR   # absolute: the build below runs from another folder
    [ -f "$PYI_SRC/PyInstaller/bootloader/Windows-64bit-intel/runw.exe" ] || { echo "no bootloader in $PYI_SRC (run launcher/build_bootloader.sh)" >&2; exit 2; }
    PYTHONPATH=$(cygpath -w "$PYI_SRC")
    export PYTHONPATH
    # fail rather than quietly build with the installed PyInstaller and its prebuilt bootloader
    ${PYTHON:-python} -c 'import os, sys, PyInstaller; sys.exit(not os.path.samefile(os.path.dirname(PyInstaller.__file__), os.path.join(sys.argv[1], "PyInstaller")))' "$PYTHONPATH" \
      || { echo "PyInstaller is not taken from $PYI_SRC" >&2; exit 2; }
fi
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=${DIST:-$HERE/..}
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
cd "$HERE"
WORK=../work/launcher_pyi
mkdir -p "$WORK"
WORK=$(CDPATH= cd -- "$WORK" && pwd)
PROG="Mat Hoffman's Pro BMX 2 Launcher"
# checked before the build, so a wrong DIST costs no build time and nothing is removed
if [ -e "$OUT/_internal" ] && [ ! -f "$OUT/$PROG.exe" ]; then
    if [ -n "$DIST" ]; then
        echo "$OUT/_internal belongs to another program (no $PROG.exe next to it): choose another DIST" >&2
    else
        echo "$OUT/_internal has no $PROG.exe next to it: remove that folder if it is a leftover of this launcher, or set DIST" >&2
    fi
    exit 2
fi
rm -rf "$WORK/onedir"
# PyInstaller is a Windows program: give it Windows paths (Git Bash does not convert a path with ' or ( in it)
WWORK=$(cygpath -w "$WORK")
${PYTHON:-python} -m PyInstaller --onedir --windowed --noconfirm --clean --name "$PROG" \
  --distpath "$WWORK/onedir" --workpath "$WWORK" --specpath "$WWORK" mh2launcher.py
# PyInstaller makes <dist>/<name>/<name>.exe + _internal; put both at the top of OUT, replacing an older build
[ -f "$WORK/onedir/$PROG/$PROG.exe" ] && [ -d "$WORK/onedir/$PROG/_internal" ] || { echo "PyInstaller made no $PROG.exe with _internal" >&2; exit 2; }
rm -rf "$OUT/_internal" "$OUT/$PROG.exe"
mv "$WORK/onedir/$PROG/$PROG.exe" "$WORK/onedir/$PROG/_internal" "$OUT/"
echo "built $OUT/$PROG.exe with _internal"

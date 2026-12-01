#!/bin/sh
# Build the launcher: "Mat Hoffman's Pro BMX 2 Launcher.exe" with its _internal folder (Python and the packed
# files), both put in the repository folder. The program needs _internal next to it.
# One-folder mode, not one-file: a one-file program unpacks itself to a temporary folder at every start, which
# virus scanners read as a dropper (VirusTotal 2026-12-01: 7 of 69 engines flagged the one-file build).
# Windows only, run from Git Bash: the result is a Windows program.
# Needs Python 3 with Tk and PyInstaller 6 or later (python -m pip install pyinstaller).
# DIST=<folder> puts the program there instead of the repository folder. An _internal folder in the output folder
# (DIST or the repository folder) is replaced only if this launcher is next to it: every one-folder PyInstaller
# program has a folder of that name.
# The new program is put next to the old one first and the old one is deleted last: if the install fails (a
# running launcher keeps its files open), the old program is back. Leftover .new/.old files stop the script.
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
    PYTHONPATH=$(cygpath -w "$PYI_SRC") || { echo "cygpath failed on $PYI_SRC" >&2; exit 2; }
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
    if [ "$OUT" -ef "$HERE/.." ]; then   # the repository folder, whether or not DIST names it
        echo "$OUT/_internal has no $PROG.exe next to it: remove that folder if it is a leftover of this launcher, or set DIST to another folder" >&2
    else
        echo "$OUT/_internal belongs to another program (no $PROG.exe next to it): choose another DIST" >&2
    fi
    exit 2
fi
# the program file is replaced whole, so it must be a plain file, never a folder or a link
if [ -e "$OUT/$PROG.exe" ] || [ -L "$OUT/$PROG.exe" ]; then
    { [ -f "$OUT/$PROG.exe" ] && [ ! -L "$OUT/$PROG.exe" ]; } || { echo "$OUT/$PROG.exe is not a plain file: move it away" >&2; exit 2; }
fi
for x in "$OUT/_internal.new" "$OUT/_internal.old" "$OUT/$PROG.exe.new" "$OUT/$PROG.exe.old"; do
    if [ -e "$x" ] || [ -L "$x" ]; then
        echo "$x is left from an earlier install: if the program or _internal is missing, move the .old one back; delete the rest; then build again" >&2; exit 2
    fi
done
rm -rf "$WORK/onedir"
# PyInstaller is a Windows program: give it Windows paths (Git Bash does not convert a path with ' or ( in it)
WWORK=$(cygpath -w "$WORK") || { echo "cygpath failed on $WORK" >&2; exit 2; }
${PYTHON:-python} -m PyInstaller --onedir --windowed --noconfirm --clean --name "$PROG" \
  --distpath "$WWORK/onedir" --workpath "$WWORK" --specpath "$WWORK" mh2launcher.py
# PyInstaller makes <dist>/<name>/<name>.exe + _internal; put both at the top of OUT, replacing an older build
[ -f "$WORK/onedir/$PROG/$PROG.exe" ] && [ -d "$WORK/onedir/$PROG/_internal" ] || { echo "PyInstaller made no $PROG.exe with _internal" >&2; exit 2; }
NEWI="$OUT/_internal.new"; NEWE="$OUT/$PROG.exe.new"; OLDI="$OUT/_internal.old"; OLDE="$OUT/$PROG.exe.old"
# What this install has done so far. A failure undoes exactly that and nothing else (mv -T: the exact target,
# never "into" a folder that is there).
sni=0; sne=0; moi=0; moe=0; pni=0; pne=0
undo() {   # $1 says why: remove what this install placed, put the old pair back, report what could not be undone
    left=""
    if [ $pne = 1 ]; then rm -f "$OUT/$PROG.exe" || left="$left $OUT/$PROG.exe"; fi
    if [ $pni = 1 ]; then rm -rf "$OUT/_internal" || left="$left $OUT/_internal"; fi
    if [ $moe = 1 ]; then mv -T "$OLDE" "$OUT/$PROG.exe" || left="$left $OLDE"; fi
    if [ $moi = 1 ]; then mv -T "$OLDI" "$OUT/_internal" || left="$left $OLDI"; fi
    if [ $sne = 1 ]; then rm -f "$NEWE" || left="$left $NEWE"; fi
    if [ $sni = 1 ]; then rm -rf "$NEWI" || left="$left $NEWI"; fi
    echo "$1" >&2
    if [ -n "$left" ]; then echo "left behind, move or delete by hand:$left" >&2; fi
    exit 2
}
mv -T "$WORK/onedir/$PROG/_internal" "$NEWI" || undo "could not copy the new build into $OUT: the old program is unchanged"
sni=1
mv -T "$WORK/onedir/$PROG/$PROG.exe" "$NEWE" || undo "could not copy the new build into $OUT: the old program is unchanged"
sne=1
if [ -e "$OUT/_internal" ]; then
    mv -T "$OUT/_internal" "$OLDI" || undo "could not move $OUT/_internal aside: close the launcher and build again"
    moi=1
fi
if [ -e "$OUT/$PROG.exe" ]; then
    mv -T "$OUT/$PROG.exe" "$OLDE" || undo "could not move $OUT/$PROG.exe aside: close the launcher and build again"
    moe=1
fi
mv -T "$NEWI" "$OUT/_internal" || undo "could not put the new build in $OUT: the old program is back"
sni=0; pni=1
mv -T "$NEWE" "$OUT/$PROG.exe" || undo "could not put the new build in $OUT: the old program is back"
sne=0; pne=1
rm -rf "$OLDI" "$OLDE" || echo "note: could not delete $OLDI or $OLDE: delete them yourself" >&2
echo "built $OUT/$PROG.exe with _internal"

#!/bin/sh
# Build the release program: launcher/dist/<program>.exe with its _internal folder (Python, ps2launcher.py, game.json and
# the version it installs) next to it. It has no window: RecompLauncher runs it (recomplauncher.json); it builds the
# game from the player's disc and starts it. One-folder mode: a one-file program unpacks itself at every start,
# which virus scanners read as a dropper. (build_exe.sh builds the other launcher, the one with a window.)
# Needs Python 3 and PyInstaller 6 or later (python -m pip install pyinstaller).
# DIST=<folder> builds into another folder. RELEASE_TAG=<version> (release.sh sets it) packs that project version in:
# the setup step then installs exactly it. PYI_SRC=<a PyInstaller source tree with a bootloader built from source>
# builds with that PyInstaller (fewer false alarms from virus scanners than the prebuilt bootloader).
set -e
if [ -n "$PYI_SRC" ]; then
    SRC_DIR=$(CDPATH= cd -- "$PYI_SRC" 2>/dev/null && pwd) || { echo "no folder $PYI_SRC" >&2; exit 2; }
    PYI_SRC=$SRC_DIR
    [ -f "$PYI_SRC/PyInstaller/bootloader/Windows-64bit-intel/runw.exe" ] || { echo "no bootloader in $PYI_SRC" >&2; exit 2; }
    PYTHONPATH=$(cygpath -w "$PYI_SRC" 2>/dev/null || echo "$PYI_SRC")
    export PYTHONPATH
    "${PYTHON:-python}" -c 'import os, sys, PyInstaller; sys.exit(not os.path.samefile(os.path.dirname(PyInstaller.__file__), os.path.join(sys.argv[1], "PyInstaller")))' "$PYTHONPATH" \
      || { echo "PyInstaller is not taken from $PYI_SRC" >&2; exit 2; }
fi
OUT=${DIST:-$(dirname "$0")/dist}
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
# Windows paths for the Windows programs: Git Bash does not convert a path with ' or ( in it
w() { cygpath -w "$1" 2>/dev/null || echo "$1"; }
CDPATH= cd -- "$(dirname -- "$0")"
PROG=$("${PYTHON:-python}" -I -c 'import json, sys; print(json.load(open(sys.argv[1], encoding="utf-8"))["program"])' game.json)
"${PYTHON:-python}" -I mkmanifest.py --check     # the manifest the release ships must match the profile packed in
WORK=../work/launcher_rl
mkdir -p "$WORK"
WORK=$(CDPATH= cd -- "$WORK" && pwd)
printf '%s\n' "$RELEASE_TAG" > "$WORK/release_tag.txt"   # empty without RELEASE_TAG: then the newest is taken
# the licence of the code in the program (Python), packed in and put next to it as THIRD_PARTY_NOTICES.txt
"${PYTHON:-python}" -I - "$(w "$WORK/THIRD_PARTY_NOTICES.txt")" "$PROG" <<'EOF'
import os, sys
out, prog = sys.argv[1], sys.argv[2]
py = os.path.join(sys.base_prefix, "LICENSE.txt")
if not os.path.isfile(py):
    sys.exit("no %s: build with a full Python install, so its licence goes in the notices" % py)
with open(py, encoding="utf-8", errors="replace") as f:
    text = f.read().strip()
with open(out, "w", encoding="utf-8", newline="\r\n") as f:
    f.write("%s.exe and its _internal folder contain the following third-party code.\n" % prog)
    f.write("\n" + "=" * 78 + "\nPython %d.%d (the program runs on it)\n" % sys.version_info[:2] + "=" * 78 + "\n\n" + text + "\n")
EOF
cp "$WORK/THIRD_PARTY_NOTICES.txt" "$OUT/THIRD_PARTY_NOTICES.txt"
# Windows version info (product, company, version): fewer virus scanners flag the program by mistake with it. The numbers
# are RELEASE_TAG's first three (v1.2.3 -> 1.2.3.0); without a tag, 0.0.0.0.
NUMS=$(printf '%s\n' "$RELEASE_TAG" | sed 's/^v//' | awk -F. '{for (i = 1; i <= 3; i++) if ($i > 65535) exit 1; printf "%d, %d, %d, 0", $1, $2, $3}') \
  || { echo "$RELEASE_TAG: Windows version numbers go up to 65535" >&2; exit 2; }
VER=$(printf '%s\n' "$NUMS" | sed 's/, /./g')
cat > "$WORK/version_info.txt" <<EOF
VSVersionInfo(
  ffi=FixedFileInfo(filevers=($NUMS), prodvers=($NUMS), mask=0x3f, flags=0x0, OS=0x40004, fileType=0x1, subtype=0x0, date=(0, 0)),
  kids=[
    StringFileInfo([StringTable('040904B0', [
      StringStruct('CompanyName', 'ADHD-TISM'),
      StringStruct('FileDescription', '$PROG'),
      StringStruct('FileVersion', '$VER'),
      StringStruct('InternalName', '$PROG'),
      StringStruct('LegalCopyright', 'Copyright (c) 2026 ADHD-TISM. MIT License.'),
      StringStruct('OriginalFilename', '$PROG.exe'),
      StringStruct('ProductName', '$PROG'),
      StringStruct('ProductVersion', '$VER')])]),
    VarFileInfo([VarStruct('Translation', [1033, 1200])])
  ]
)
EOF
rm -rf "$WORK/onedir"
"${PYTHON:-python}" -m PyInstaller --onedir --windowed --noconfirm --clean --name "$PROG" \
  --version-file "$(w "$WORK/version_info.txt")" \
  --add-data "$(w "$WORK/release_tag.txt"):." --add-data "$(w "$WORK/THIRD_PARTY_NOTICES.txt"):." --add-data "$(w "$(pwd)/game.json"):." \
  --distpath "$(w "$WORK/onedir")" --workpath "$(w "$WORK")" --specpath "$(w "$WORK")" ps2launcher.py
[ -f "$WORK/onedir/$PROG/$PROG.exe" ] && [ -d "$WORK/onedir/$PROG/_internal" ] || { echo "PyInstaller made no $PROG.exe with _internal" >&2; exit 2; }
# every one-folder PyInstaller program has a folder of that name
[ ! -e "$OUT/_internal" ] || [ -f "$OUT/$PROG.exe" ] || { echo "$OUT/_internal belongs to another program: choose another DIST" >&2; exit 2; }
rm -rf "$OUT/_internal" "$OUT/$PROG.exe"
mv "$WORK/onedir/$PROG/$PROG.exe" "$WORK/onedir/$PROG/_internal" "$OUT/"
echo "built $OUT/$PROG.exe with _internal"

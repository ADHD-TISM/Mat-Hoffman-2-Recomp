#!/bin/sh
# Build PyInstaller's Windows bootloader (the small program that starts the packed launcher) from source, so a
# release does not carry the prebuilt one that virus scanners know from many other programs.
# Downloads the PyInstaller source package from PyPI (about 4.4 MB) after asking nothing: run it only when you mean
# to. Checks its SHA-256, unpacks it into OUT (default ../build/pyinstaller-src) and builds the 64-bit Windows
# bootloader there with MinGW-w64 gcc (put its bin folder first in PATH). Then build with that source tree:
#   PYI_SRC=<OUT>/pyinstaller-6.22.3 sh launcher/build_exe.sh
# The tree is built in OUT/pyinstaller-<version>.stage and moved to OUT/pyinstaller-<version> only when the build
# made runw.exe; the old tree is kept until then. A tree or stage folder there that this script did not make
# (no .built-by-build_bootloader.sh or .stage-of-build_bootloader.sh in it) is never replaced or deleted.
# usage: sh launcher/build_bootloader.sh [OUT]
set -e
V=6.22.3
SHA=05eb2f5615503e72939a7224d68b4aff572c6b0438ee4a17d0a4b481f399362d
URL=https://files.pythonhosted.org/packages/63/41/f90302845945abd4ed647933ff5ee7c6ac93983187be67f897b6cb613331/pyinstaller-$V.tar.gz
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=${1:-$HERE/../build/pyinstaller-src}
command -v gcc >/dev/null || { echo "gcc (MinGW-w64) is not in PATH" >&2; exit 1; }
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
cd "$OUT"
TREE="pyinstaller-$V"; STAGE="$TREE.stage"; MARK=.built-by-build_bootloader.sh; SMARK=.stage-of-build_bootloader.sh
# checked first, before any download or deletion
if [ -L "$TREE" ] || { [ -e "$TREE" ] && [ ! -f "$TREE/$MARK" ]; }; then
    echo "$OUT/$TREE exists and was not made by this script: move it away, or choose another OUT" >&2; exit 1
fi
if [ -L "$STAGE" ] || { [ -e "$STAGE" ] && [ ! -f "$STAGE/$SMARK" ]; }; then
    echo "$OUT/$STAGE exists and was not made by this script: move it away, or choose another OUT" >&2; exit 1
fi
if [ -e "$TREE.old" ] || [ -L "$TREE.old" ]; then
    echo "$OUT/$TREE.old is left from an earlier run: if $TREE is missing, move it back; else delete it" >&2; exit 1
fi
# only a download that matches the checksum gets the final name, so a failed one is fetched again next time
if [ ! -f "pyinstaller-$V.tar.gz" ]; then
    rm -f "pyinstaller-$V.tar.gz.part"
    curl -fsSL -o "pyinstaller-$V.tar.gz.part" "$URL"
    echo "$SHA  pyinstaller-$V.tar.gz.part" | sha256sum -c -
    mv "pyinstaller-$V.tar.gz.part" "pyinstaller-$V.tar.gz"
fi
echo "$SHA  pyinstaller-$V.tar.gz" | sha256sum -c -
rm -rf "$STAGE"     # none, or made by this script (checked above)
mkdir "$STAGE"
: > "$STAGE/$SMARK"
tar -xzf "pyinstaller-$V.tar.gz" -C "$STAGE"
# the source package also carries the prebuilt Windows bootloaders: remove them, so the tree has one only if the
# build below made it (build_exe.sh checks for it)
rm -rf "$STAGE/$TREE"/PyInstaller/bootloader/Windows-*
gcc --version | head -1
( cd "$STAGE/$TREE/bootloader" && ${PYTHON:-python} ./waf --gcc distclean all --target-arch=64bit > "$OUT/$STAGE/waf.log" 2>&1 )   || { tail -30 "$STAGE/waf.log"; echo "build failed: the unpacked tree is left in $OUT/$STAGE" >&2; exit 1; }
[ -f "$STAGE/$TREE/PyInstaller/bootloader/Windows-64bit-intel/runw.exe" ]   || { echo "the build made no runw.exe: the unpacked tree is left in $OUT/$STAGE" >&2; exit 1; }
: > "$STAGE/$TREE/$MARK"
# the old tree (made by this script, checked above) stays until the new one is in place
if [ -e "$TREE" ]; then
    mv -T "$TREE" "$TREE.old" || { echo "could not move $OUT/$TREE aside (a program is using it?): the old tree is unchanged" >&2; exit 1; }
fi
if ! mv -T "$STAGE/$TREE" "$TREE"; then
    if [ -e "$TREE.old" ]; then mv -T "$TREE.old" "$TREE" || echo "could not move $OUT/$TREE.old back: do it by hand" >&2; fi
    echo "could not put the new tree in place: the old tree is back" >&2; exit 1
fi
rm -rf "$TREE.old" || echo "note: could not delete $OUT/$TREE.old: delete it yourself" >&2
mv "$STAGE/waf.log" waf.log || echo "note: the build log is in $OUT/$STAGE" >&2
rm -rf "$STAGE" || echo "note: could not delete $OUT/$STAGE" >&2
ls -l "$TREE"/PyInstaller/bootloader/Windows-64bit-intel/run*.exe
echo "built: PYI_SRC=$OUT/$TREE"

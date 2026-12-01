#!/bin/sh
# Build PyInstaller's Windows bootloader (the small program that starts the packed launcher) from source, so a
# release does not carry the prebuilt one that virus scanners know from many other programs.
# Downloads the PyInstaller source package from PyPI (about 4.4 MB) after asking nothing: run it only when you mean
# to. Checks its SHA-256, unpacks it into OUT (default ../build/pyinstaller-src) and builds the 64-bit Windows
# bootloader there with MinGW-w64 gcc (put its bin folder first in PATH). Then build with that source tree:
#   PYI_SRC=<OUT>/pyinstaller-6.22.3 sh launcher/build_exe.sh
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
# only a download that matches the checksum gets the final name, so a failed one is fetched again next time
if [ ! -f "pyinstaller-$V.tar.gz" ]; then
    rm -f "pyinstaller-$V.tar.gz.part"
    curl -fsSL -o "pyinstaller-$V.tar.gz.part" "$URL"
    echo "$SHA  pyinstaller-$V.tar.gz.part" | sha256sum -c -
    mv "pyinstaller-$V.tar.gz.part" "pyinstaller-$V.tar.gz"
fi
echo "$SHA  pyinstaller-$V.tar.gz" | sha256sum -c -
rm -rf "pyinstaller-$V"
tar -xzf "pyinstaller-$V.tar.gz"
# the source package also carries the prebuilt Windows bootloaders: remove them, so the tree has one only if the
# build below made it (build_exe.sh checks for it)
rm -rf "pyinstaller-$V"/PyInstaller/bootloader/Windows-*
gcc --version | head -1
cd "pyinstaller-$V/bootloader"
${PYTHON:-python} ./waf --gcc distclean all --target-arch=64bit > ../../waf.log 2>&1 || { tail -30 ../../waf.log; exit 1; }
ls -l ../PyInstaller/bootloader/Windows-64bit-intel/run*.exe
echo "built: PYI_SRC=$OUT/pyinstaller-$V"

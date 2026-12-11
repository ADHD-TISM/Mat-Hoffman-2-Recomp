#!/bin/sh
# Pack a release: <Program>-<version>-Windows-x64.zip. With "runner": "python" in game.json (as here): the official
# embeddable Python, ps2launcher.py and game.json (mkrelease.py); set PY_EMBED_ZIP=<python.org's embeddable zip> or
# PY_EMBED_DIR=<that zip unpacked by the launcher, tools/python>, both checked. Otherwise: "<program>.exe" and its
# _internal folder (PyInstaller, build_program.sh). Both with recomplauncher.json (RecompLauncher installs from it),
# LICENSE.txt and THIRD_PARTY_NOTICES.txt at the top.
# Attach it to the GitHub release of the same tag.
# usage: sh launcher/release.sh v1.2.3 [out folder]      (out folder: launcher/dist)
# Players' setup step downloads the project at this tag, so the tag must be HEAD, here and on GitHub
# (TRY_RELEASE=1 skips those checks, for a test zip that is never published).
set -e
w() { cygpath -w "$1" 2>/dev/null || echo "$1"; }   # Git Bash does not convert a path with ' or ( in it
V=${1:?usage: sh launcher/release.sh <version, like v1.2.3> [out folder]}
if ! printf '%s\n' "$V" | grep -Eq '^v[0-9]+(\.[0-9]+)*$'; then
    echo "the version must look like v1.2.3, not $V" >&2; exit 2
fi
if [ "$TRY_RELEASE" != 1 ]; then
    REPO_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
    G() { git -C "$(w "$REPO_DIR")" "$@"; }
    HEAD=$(G rev-parse HEAD)
    CHANGES=$(G status --porcelain --untracked-files=no)
    [ -z "$CHANGES" ] || { echo "the working tree has changes: commit them first" >&2; exit 2; }
    [ "$(G rev-parse "$V^{commit}" 2>/dev/null)" = "$HEAD" ] || { echo "tag $V is not on HEAD" >&2; exit 2; }
    # the repository players' setup downloads from (game.json "repo"), not whatever origin is (Codex)
    REPO=$("${PYTHON:-python}" -I -c 'import json, sys; print(json.load(open(sys.argv[1], encoding="utf-8"))["repo"])' "$(w "$REPO_DIR/launcher/game.json")")
    REFS=$(G ls-remote --tags "https://github.com/$REPO.git")
    REMOTE=$(printf '%s\n' "$REFS" | awk -v r="refs/tags/$V^{}" '$2 == r { print $1 }')
    [ -n "$REMOTE" ] || REMOTE=$(printf '%s\n' "$REFS" | awk -v r="refs/tags/$V" '$2 == r { print $1 }')
    [ "$REMOTE" = "$HEAD" ] || { echo "tag $V on $REPO is ${REMOTE:-missing}, not HEAD: publish the tag there" >&2; exit 2; }
fi
OUT=${2:-$(dirname -- "$0")/dist}
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RUNNER=$("${PYTHON:-python}" -I -c 'import json, sys; print(json.load(open(sys.argv[1], encoding="utf-8")).get("runner", ""))' "$(w "$HERE/game.json")")
if [ "$RUNNER" = python ]; then
    if [ -n "$PY_EMBED_ZIP" ]; then
        set -- --python-zip "$(w "$PY_EMBED_ZIP")"
    elif [ -n "$PY_EMBED_DIR" ]; then
        set -- --python-dir "$(w "$PY_EMBED_DIR")"
    else
        echo "set PY_EMBED_ZIP or PY_EMBED_DIR (the embeddable Python to ship)" >&2; exit 2
    fi
    "${PYTHON:-python}" -I "$(w "$HERE/mkrelease.py")" "$V" "$(w "$OUT")" "$@"
    exit 0
fi
RELEASE_TAG="$V" DIST="$OUT" sh "$HERE/build_program.sh"
PROG=$("${PYTHON:-python}" -I -c 'import json, sys; print(json.load(open(sys.argv[1], encoding="utf-8"))["program"])' "$(w "$HERE/game.json")")
cp "$HERE/../LICENSE" "$OUT/LICENSE.txt"
ZIP="$OUT/$(printf '%s' "$PROG" | tr -d ' :')-$V-Windows-x64.zip"
"${PYTHON:-python}" -I -c '
import os, sys, zipfile
out, internal, files = sys.argv[1], sys.argv[2], sys.argv[3:]
with zipfile.ZipFile(out + ".tmp", "w", zipfile.ZIP_DEFLATED) as z:
    for f in files:
        z.write(f, os.path.basename(f))
    n = 0
    for r, ds, fs in os.walk(internal):
        ds.sort()
        for f in sorted(fs):
            p = os.path.join(r, f)
            z.write(p, "_internal/" + os.path.relpath(p, internal).replace(os.sep, "/"))
            n += 1
if not n:
    os.remove(out + ".tmp")
    sys.exit("%s is empty" % internal)
os.replace(out + ".tmp", out)
' "$(w "$ZIP")" "$(w "$OUT/_internal")" "$(w "$OUT/$PROG.exe")" "$(w "$HERE/../recomplauncher.json")" "$(w "$OUT/LICENSE.txt")" "$(w "$OUT/THIRD_PARTY_NOTICES.txt")"
echo "packed $ZIP"

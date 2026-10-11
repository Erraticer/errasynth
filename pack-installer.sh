#!/usr/bin/env bash
# Build the Windows installer from a packed release folder.
#
# pack-release.sh produces the payload; this turns it into ErraSynth_Setup_*.exe
# with Inno Setup's compiler. Run it after pack-release.sh.
#
#   bash pack-installer.sh                  # newest release folder
#   bash pack-installer.sh <release-dir>    # a specific one
#   ISCC=/path/to/ISCC.exe bash pack-installer.sh    # non-default compiler
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# ---- the compiler ------------------------------------------------------------
# Inno Setup 6. Not vendored: it is a 10 MB toolchain that only this script
# needs, so it is looked up rather than committed.
ISCC="${ISCC:-}"
if [ -z "$ISCC" ]; then
  for c in "/c/Program Files (x86)/Inno Setup 6/ISCC.exe" \
           "/c/Program Files/Inno Setup 6/ISCC.exe" \
           "$HOME/AppData/Local/Programs/Inno Setup 6/ISCC.exe"; do
    if [ -x "$c" ]; then ISCC="$c"; break; fi
  done
fi
if [ -z "$ISCC" ] || [ ! -x "$ISCC" ]; then
  echo "Inno Setup 6 not found. Install it, or point ISCC at the compiler:"
  echo "  ISCC='/c/Program Files (x86)/Inno Setup 6/ISCC.exe' bash pack-installer.sh"
  echo "(the download is at https://jrsoftware.org/isdl.php - innosetup-6.x.x.exe)"
  exit 1
fi

# ---- which release -----------------------------------------------------------
REL="${1:-}"
if [ -z "$REL" ]; then
  REL=$(ls -dt "$ROOT"/releases/ErraSynth_v* 2>/dev/null | head -1 || true)
fi
[ -n "$REL" ] || { echo "No release folder found. Run pack-release.sh first."; exit 1; }
[ -d "$REL" ] || { echo "Not a directory: $REL"; exit 1; }

# Refuse a payload that predates the bundle change. An older release shipped
# VST3 as a bare file, and installing that would drop the factory Modules/ into
# Common Files\VST3 - a folder shared with every other vendor on the machine.
# Better to stop than to ship that quietly.
MISSING=""
for f in "VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3" \
         "VST3/ErraSynth.vst3/Contents/Resources/moduleinfo.json" \
         "VST/ErraSynth.dll" \
         "Standalone/ErraSynth.exe" \
         "Standalone/Modules" \
         "licences/GPLv3.txt" \
         "SOURCE.md" \
         "Standalone/msvcp140.dll" \
         "Standalone/vcruntime140.dll" \
         "Standalone/vcruntime140_1.dll" \
         "VST3/ErraSynth.vst3/Contents/x86_64-win/msvcp140.dll" \
         "VST3/ErraSynth.vst3/Contents/x86_64-win/vcruntime140.dll" \
         "VST3/ErraSynth.vst3/Contents/x86_64-win/vcruntime140_1.dll" \
         "VST/msvcp140.dll" \
         "VST/vcruntime140.dll" \
         "VST/vcruntime140_1.dll"; do
  [ -e "$REL/$f" ] || MISSING="$MISSING\n  $f"
done
if [ -n "$MISSING" ]; then
  echo "REFUSING to build: this release folder is not the shape the installer expects."
  printf '  missing:%b\n' "$MISSING"
  echo
  echo "  Older releases shipped VST3 as a bare .vst3 file instead of a bundle, and"
  echo "  releases before 2026-10-08 did not carry the MSVC runtime DLLs beside each"
  echo "  binary - without them the plug-in cannot load on a machine that has no"
  echo "  Visual C++ redistributable installed."
  echo "  Re-run pack-release.sh and package the folder it prints."
  exit 1
fi

# The wizard's own text files live beside the .iss, not in the release: the
# licence page is a short notice rather than the 35 KB GPLv3 text, and the README
# that lands in the install folder is written for someone who already installed.
# A missing one is a broken checkout, not a broken release.
# Each one is listed in both languages, because [Languages] names a different file
# per language: shipping only the English pair builds fine and then hands a
# Chinese user English text, which is the failure this guard exists to catch.
ASSETS_MISSING=""
for f in "installer/LICENCE-NOTICE.txt" "installer/README-installed.txt" \
         "installer/LICENCE-NOTICE.zh-CN.txt" "installer/README-installed.zh-CN.txt" \
         "installer/ChineseSimplified.isl" \
         "resources/branding/ErraSynth.ico" "resources/branding/ErraSynth.png"; do
  [ -e "$ROOT/$f" ] || ASSETS_MISSING="$ASSETS_MISSING\n  $f"
done
if [ -n "$ASSETS_MISSING" ]; then
  echo "REFUSING to build: installer text assets are missing from the checkout."
  printf '  missing:%b\n' "$ASSETS_MISSING"
  exit 1
fi

# ---- identity ----------------------------------------------------------------
VERSION=$(sed -n 's/^project(ErraSynth VERSION \(.*\))$/\1/p' "$ROOT/CMakeLists.txt" | head -1)
[ -n "$VERSION" ] || { echo "Could not read the version from CMakeLists.txt"; exit 1; }
case "$VERSION" in
  *[!0-9.]*) echo "Version '$VERSION' is not x.y.z - Inno needs digits and dots."; exit 1 ;;
esac

BASE="$(basename "$REL")"
HASH=$(printf '%s' "$BASE" | sed -n 's/^ErraSynth_v[^_]*_\([0-9a-f]\{1,\}\).*/\1/p')
[ -n "$HASH" ] || HASH="unknown"
SUFFIX=""
case "$BASE" in *_dirty) SUFFIX="_dirty" ;; esac

OUT_DIR="$ROOT/releases"
# The commit goes in the filename. Inno takes one fixed output name per run, so
# without it every build silently overwrote releases/ErraSynth_Setup_v0.4.0.exe
# and the only copy of a shipped installer was the one on whatever desktop it had
# been sent to. Name the file after the tree it came from and the history keeps
# itself.
OUT_NAME="ErraSynth_Setup_v${VERSION}_${HASH}${SUFFIX}"

echo "release:  $BASE"
echo "version:  $VERSION   commit: $HASH"
echo "compiler: $ISCC"
echo "output:   $OUT_DIR/$OUT_NAME.exe"
echo

# Git Bash rewrites anything that looks like a Unix path, including the /D and
# /O switches below. Opt out for this one call.
export MSYS2_ARG_CONV_EXCL='*'
"$ISCC" "/DReleaseDir=$(cygpath -w "$REL")" \
        "/DAppVersion=$VERSION" \
        "/DAppHash=$HASH" \
        "/O$(cygpath -w "$OUT_DIR")" \
        "/F$OUT_NAME" \
        "$(cygpath -w "$ROOT/installer/ErraSynth.iss")"

echo
ls -la "$OUT_DIR/$OUT_NAME.exe" | awk '{printf "built: %.1f MB  %s\n", $5/1048576, $9}'
echo
echo "Note: the installer is not code-signed, so Windows SmartScreen will warn"
echo "whoever runs it. Tell them to use 'More info' > 'Run anyway'."

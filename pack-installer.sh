#!/usr/bin/env bash
# Build the Windows installer from a packed release folder.
#
# pack-release.sh produces the payload; this turns it into ErraSynth_Setup_*.exe
# with Inno Setup's compiler. Run it after pack-release.sh.
#
#   bash pack-installer.sh                  # newest release folder, both wizards
#   bash pack-installer.sh <release-dir>    # a specific one
#   ERRA_PACK_VST2=0 bash pack-installer.sh --check-only <release-dir>  # ISCC /O-
#   bash pack-installer.sh --synth-only     # the synth's wizard only
#   bash pack-installer.sh --fx-only        # the FX wizard only (fails if absent)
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
# Options first, then at most one positional arg (the release folder). Parsed by
# hand rather than with getopts because one of them is a product selector, not a
# flag, and getopts cannot say "either".
WANT_SYNTH=1
WANT_FX=1
CHECK_ONLY=0
REL=""
for arg in "$@"; do
  case "$arg" in
    --check-only) CHECK_ONLY=1 ;;
    --synth-only) WANT_SYNTH=1; WANT_FX=0 ;;
    --fx-only|--fx) WANT_SYNTH=0; WANT_FX=1 ;;
    -h|--help)
      sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'
      exit 0 ;;
    -*) echo "unknown option: $arg"; exit 2 ;;
    *)  REL="$arg" ;;
  esac
done

if [ -z "$REL" ]; then
  REL=$(ls -dt "$ROOT"/releases/ErraSynth_v* 2>/dev/null | head -1 || true)
fi
[ -n "$REL" ] || { echo "No release folder found. Run pack-release.sh first."; exit 1; }
[ -d "$REL" ] || { echo "Not a directory: $REL"; exit 1; }
# Absolute, because ISCC resolves a relative Source path against the .iss file's
# own directory, not against the working directory this was run from - so
# `bash pack-installer.sh releases/ErraSynth_v...` used to look for the payload
# inside installer/. Only surfaced on the FX wizard, whose Sources are named one
# file at a time; the synth's `Standalone\*` glob hid it by matching nothing.
REL="$(cd "$REL" && pwd)"

if [ "${ERRA_PACK_VST2:-}" != 0 ]; then
  echo "Explicit ERRA_PACK_VST2=0 required. Legacy distribution is disabled." >&2
  exit 1
fi
FORMAT_ARGS=("/DNoVst2=1")
FORMAT_TAG="_no-vst2"
"${ERRA_BRIDGE_PYTHON:-python}" -B "$ROOT/tools/check_no_vst2.py" "$REL"
SESSION_ARGS=()
BANK_TAG=""
if [ "$WANT_SYNTH" = 1 ]; then
  case "${ERRA_PACK_SESSIONS-1}" in
    1) [ -d "${ERRA_SESSIONS_DIR:-}" ] && [ -f "${ERRA_SESSIONS_HELPER:-}" ] ||
         { echo "Full installer requires the verified bank and AddSessions.exe" >&2; exit 1; }
       count="${ERRA_SESSIONS_COUNT-420}"
       catalog=()
       if [[ -n "${ERRA_SESSIONS_CATALOG:-}${ERRA_SESSIONS_CATALOG_SHA256:-}" ]]; then
         catalog=(--catalog "${ERRA_SESSIONS_CATALOG:-}" --catalog-sha "${ERRA_SESSIONS_CATALOG_SHA256:-}")
       fi
       "${ERRA_BRIDGE_PYTHON:-python}" -B "$ROOT/tools/check_sessions.py" "$ERRA_SESSIONS_DIR" "$ERRA_SESSIONS_HELPER" --count "$count" "${catalog[@]}"
       if [[ "$count" != 420 ]]; then BANK_TAG="_sessions$count"; fi
       SESSION_ARGS=("/DSessionsCount=$count" "/DSessionsDir=$(cygpath -aw "$ERRA_SESSIONS_DIR")" "/DSessionsHelper=$(cygpath -aw "$ERRA_SESSIONS_HELPER")") ;;
    0) [ -z "${ERRA_SESSIONS_DIR:-}${ERRA_SESSIONS_HELPER:-}" ] ||
         { echo "Clear Sessions inputs for the lite installer" >&2; exit 1; }
       SESSION_ARGS=("/DLiteInstrument=1"); BANK_TAG="_lite" ;;
    *) echo "ERRA_PACK_SESSIONS must be 0 or 1" >&2; exit 1 ;;
  esac
fi
"${ERRA_BRIDGE_PYTHON:-python}" -B -X utf8 "$ROOT/tools/windows_delivery.py" verify "$REL"
CHECK_ARGS=(--package "$REL")
if [ "$WANT_SYNTH" = 0 ]; then CHECK_ARGS+=(--fx-only); fi
"${ERRA_BRIDGE_PYTHON:-python}" -B -X utf8 "$ROOT/tools/check_release.py" "${CHECK_ARGS[@]}"

# Refuse a payload that predates the bundle change. An older release shipped
# VST3 as a bare file, and installing that would drop the factory Modules/ into
# Common Files\VST3 - a folder shared with every other vendor on the machine.
# Better to stop than to ship that quietly.
MISSING=""
if [ "$WANT_SYNTH" = 1 ]; then
for f in "VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3" \
         "VST3/ErraSynth.vst3/Contents/x86_64-win/ErraPresetIndex.exe" \
         "VST3/ErraSynth.vst3/Contents/Resources/moduleinfo.json" \
         "VST/ErraSynth.dll" \
         "VST/ErraPresetIndex.exe" \
         "Standalone/ErraSynth.exe" \
         "Standalone/ErraPresetIndex.exe" \
         "AgentBridge/ErraSynthBridge.exe" \
         "AgentBridge/_internal/base_library.zip" \
         "AgentBridge/errasynth/SKILL.md" \
         "AgentBridge/docs/AGENT_QUICKSTART_ZH.md" \
         "Standalone/Modules" \
         "licences/GPLv3.txt" \
         "SOURCE.md" \
         "Standalone/msvcp140.dll" \
         "Standalone/vcruntime140.dll" \
         "Standalone/vcruntime140_1.dll" \
         "VST3/ErraSynth.vst3/Contents/x86_64-win/msvcp140.dll" \
         "VST3/ErraSynth.vst3/Contents/x86_64-win/vcruntime140.dll" \
         "VST3/ErraSynth.vst3/Contents/x86_64-win/vcruntime140_1.dll" \
         "VST/vcruntime140.dll" \
         "VST/vcruntime140_1.dll"; do
  if [[ -n "$FORMAT_TAG" && "$f" == VST/* ]]; then continue; fi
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
fi

# ---- the FX product's shape ---------------------------------------------------
# Checked separately from the synth's, because the two wizards read different
# files out of the same folder and neither may borrow the other's guarantee.
# The FX entry names its files one by one (it has to - Standalone\ holds both
# exes), so every one of them has to be here or the wizard compiles into one
# that installs a broken product.
FX_OK=0
if [ "$WANT_FX" = 1 ]; then
  if [ -e "$REL/Standalone/ErraSynth FX.exe" ]; then
    FX_MISSING=""
    for f in "Standalone/ErraSynth FX.exe" \
             "VST3/ErraSynth FX.vst3/Contents/x86_64-win/ErraSynth FX.vst3" \
             "VST3/ErraSynth FX.vst3/Contents/x86_64-win/ErraPresetIndex.exe" \
             "VST3/ErraSynth FX.vst3/Contents/Resources/moduleinfo.json" \
             "VST/ErraSynth FX.dll" \
             "Standalone/Modules" \
             "Standalone/mascots" \
             "Standalone/vcruntime140.dll" \
             "VST3/ErraSynth FX.vst3/Contents/x86_64-win/msvcp140.dll" \
             "VST3/ErraSynth FX.vst3/Contents/x86_64-win/vcruntime140.dll" \
             "VST/vcruntime140.dll"; do
      if [[ -n "$FORMAT_TAG" && "$f" == VST/* ]]; then continue; fi
      [ -e "$REL/$f" ] || FX_MISSING="$FX_MISSING\n  $f"
    done
    if [ -n "$FX_MISSING" ]; then
      echo "REFUSING to build the FX installer: the FX exe is here but the rest is not."
      printf '  missing:%b\n' "$FX_MISSING"
      echo
      echo "  pack-release.sh puts the shared CRT/Modules/mascots into Standalone\\ and"
      echo "  VST\\, and each VST3 bundle carries its own. One of those steps was skipped,"
      echo "  which means this folder was assembled by hand or by an older pack-release.sh."
      exit 1
    fi
    FX_OK=1
  elif [ "$WANT_SYNTH" = 0 ]; then
    echo "REFUSING: --fx-only was asked for, but this release folder has no FX payload."
    echo "  missing: $REL/Standalone/ErraSynth FX.exe"
    echo "  Build the FX (-Target ErraSynthFX_All) and pack it in, or drop --fx-only."
    exit 1
  else
    echo "NOTE: no FX payload in $REL - building the synth installer only."
    WANT_FX=0
  fi
fi

# The wizard's own text files live beside the .iss, not in the release: the
# licence page is a short notice rather than the 35 KB GPLv3 text, and the README
# that lands in the install folder is written for someone who already installed.
# A missing one is a broken checkout, not a broken release.
# Each one is listed in both languages, because [Languages] names a different file
# per language: shipping only the English pair builds fine and then hands a
# Chinese user English text, which is the failure this guard exists to catch.
ASSETS_MISSING=""
ASSETS=("installer/PluginOptions.iss" "installer/PluginWizard.iss" \
        "installer/LICENCE-NOTICE.txt" "installer/README-installed.txt" \
        "installer/LICENCE-NOTICE.zh-CN.txt" "installer/README-installed.zh-CN.txt" \
        "installer/ChineseSimplified.isl" \
        "resources/branding/ErraSynth.ico" "resources/branding/ErraSynth.png")
if [ "$WANT_FX" = 1 ]; then
  ASSETS+=("installer/ErraSynthFX.iss" \
           "installer/README-installed-fx.txt" \
           "installer/README-installed-fx.zh-CN.txt")
fi
for f in "${ASSETS[@]}"; do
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
OUT_NAME="ErraSynth_Setup_v${VERSION}_${HASH}${FORMAT_TAG}${BANK_TAG}${SUFFIX}"
FX_OUT_NAME="ErraSynth_FX_Setup_v${VERSION}_${HASH}${FORMAT_TAG}${SUFFIX}"

echo "release:  $BASE"
echo "version:  $VERSION   commit: $HASH"
echo "compiler: $ISCC"
if [ "$CHECK_ONLY" = 1 ]; then
  echo "Check only, output disabled."
else
  if [ "$WANT_SYNTH" = 1 ]; then echo "output:   $OUT_DIR/$OUT_NAME.exe"; fi
  if [ "$WANT_FX" = 1 ];    then echo "output:   $OUT_DIR/$FX_OUT_NAME.exe"; fi
fi

# Git Bash rewrites anything that looks like a Unix path, including the /D and
# /O switches below. Opt out for both calls.
export MSYS2_ARG_CONV_EXCL='*'

build_iss() { # <iss file name> <output base name>
  local sessions=() output=("/O$(cygpath -w "$OUT_DIR")" "/F$2")
  if [ "$CHECK_ONLY" = 1 ]; then output=("/O-"); fi
  if [ "$1" = ErraSynth.iss ]; then sessions=("${SESSION_ARGS[@]}"); fi
  "$ISCC" "${FORMAT_ARGS[@]}" "${sessions[@]}" "/DReleaseDir=$(cygpath -w "$REL")" \
          "/DAppVersion=$VERSION" \
          "/DAppHash=$HASH" \
          "${output[@]}" \
          "$(cygpath -w "$ROOT/installer/$1")"
  if [ "$CHECK_ONLY" = 1 ]; then return 0; fi
  ls -la "$OUT_DIR/$2.exe" | awk '{printf "built: %.1f MB  %s\n", $5/1048576, $9}'
}

if [ "$WANT_SYNTH" = 1 ]; then
  echo
  build_iss "ErraSynth.iss" "$OUT_NAME"
fi
if [ "$WANT_FX" = 1 ]; then
  echo
  build_iss "ErraSynthFX.iss" "$FX_OUT_NAME"
fi

echo
if [ "$CHECK_ONLY" = 1 ]; then exit 0; fi
echo "Note: the installers are not code-signed, so Windows SmartScreen will warn"
echo "whoever runs them. Tell them to use 'More info' > 'Run anyway'."

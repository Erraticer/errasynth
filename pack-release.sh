#!/usr/bin/env bash
# Collect release artefacts into releases/ErraSynth_v<version>_<hash>_<date>/
# Run AFTER a successful build (and optionally sync-build.sh). Never overwrites.
# Configure with -DERRA_BUILD_VST2=OFF and set ERRA_PACK_VST2=0 for both packaging scripts.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Build tree: the directory holding the artefacts. Override with ERRA_BUILD_TREE
# for per-line worktrees, same convention as sync-build.sh
# (e.g. ERRA_BUILD_TREE="D:/osb-agent-preset").
ART="${ERRA_BUILD_TREE:-C:/osb}/ErraSynth_artefacts/Release"

# Source tree: the checkout those artefacts were built FROM. For a per-line build
# this is the worktree, not $ROOT. Defaults to $ROOT, so building main in C:/osb
# and packing from main needs no extra arguments.
SRC_TREE="${ERRA_SOURCE_TREE:-$ROOT}"

# Where the JUCE licence text lives (JUCE sits beside the project, not inside it).
JUCE_DIR="${ERRA_JUCE_DIR:-$(dirname "$ROOT")/JUCE}"

VERSION=$(sed -n 's/^project(ErraSynth VERSION \(.*\))$/\1/p' "$SRC_TREE/CMakeLists.txt" | head -1)
HASH=$(git -C "$SRC_TREE" rev-parse --short HEAD)
FULL_HASH=$(git -C "$SRC_TREE" rev-parse HEAD)
BRANCH=$(git -C "$SRC_TREE" rev-parse --abbrev-ref HEAD)
DATE=$(date +%Y-%m-%d)

# Uncommitted work is not a commit. A folder named after a hash that never
# contained this code is a trap for whoever opens it a week later, so say
# "dirty" out loud instead of implying a provenance the hash cannot back up.
#
# One path is exempt: site/, the marketing website. Nothing under it is copied
# into a release folder - the payload is the selected format folders, the factory
# modules and the licences, all assembled further down this script - so a
# half-written page there cannot make the folder's contents disagree with its
# commit hash, which is the only thing this marker warns about. Every other
# path still counts, so real work in progress in Source/ still says dirty.
if [ -n "$(git -C "$SRC_TREE" status --porcelain 2>/dev/null | grep -v '^.. site/' || true)" ]; then
  DIRTY="_dirty"
else
  DIRTY=""
fi

# Validate the configure stamp before creating any release files.
STAMP_HEADER="${ERRA_BUILD_TREE:-C:/osb}/generated/erra_build_stamp.h"
"${ERRA_BRIDGE_PYTHON:-python}" -B -X utf8 "$SRC_TREE/tools/check_release.py" --build-dir "${ERRA_BUILD_TREE:-C:/osb}"

# Which editor got built into these artefacts. Two builds of the same commit
# differ only by this, so the folder has to say which one it is or the two are
# indistinguishable a week later.
CACHE="$(dirname "$ART")/../CMakeCache.txt"
UI_RAW=$(grep -m1 '^ERRA_SYNTH_OFFICIAL_UI:' "$CACHE" 2>/dev/null | sed 's/.*=//' || true)
BUILD_TYPE=$(grep -m1 '^CMAKE_BUILD_TYPE:' "$CACHE" 2>/dev/null | sed 's/.*=//' || true)
case "${UI_RAW:-OFF}" in
  ON|1|TRUE|true) UI_TAG="_officialui"; UI_NAME="vital editor (vital's FullInterface)" ;;
  *)              UI_TAG="";            UI_NAME="ErraSynth editor (Source/ui/ErraSynthEditor)" ;;
esac
# Check the configured formats explicitly, even in a reused build directory.
PACK_VST2="${ERRA_PACK_VST2:-}"
[ "$PACK_VST2" = 0 ] || { echo "Explicit ERRA_PACK_VST2=0 required" >&2; exit 1; }
case "$PACK_VST2" in
  1) FORMAT_TAG=""; FORMATS="Standalone VST3 VST2"
     if grep -Eq '^ERRA_BUILD_VST2:BOOL=OFF[[:space:]]*$' "$CACHE"; then
       echo "VST2 disabled in CMake. Set ERRA_PACK_VST2=0." >&2; exit 1
     fi ;;
  0) FORMAT_TAG="_no-vst2"; FORMATS="Standalone VST3"
     grep -Eq '^ERRA_BUILD_VST2:BOOL=OFF[[:space:]]*$' "$CACHE" ||
       { echo "Configure a clean build with -DERRA_BUILD_VST2=OFF" >&2; exit 1; } ;;
  *) echo "ERRA_PACK_VST2 must be 0 or 1" >&2; exit 1 ;;
esac
DIR="$ROOT/releases/ErraSynth_v${VERSION}_${HASH}_${DATE}${UI_TAG}${FORMAT_TAG}${DIRTY}"

"${ERRA_BRIDGE_PYTHON:-python}" -B -X utf8 "$SRC_TREE/tools/windows_delivery.py" inputs
if [ -e "$DIR" ]; then
  echo "REFUSING to overwrite existing release folder:"
  echo "  $DIR"
  echo "(same version + commit + day built twice? delete the old folder yourself first)"
  exit 1
fi

FX_ART="${ERRA_BUILD_TREE:-C:/osb}/ErraSynthFX_artefacts/Release"
FX_EXE_SRC="$FX_ART/Standalone/ErraSynth FX.exe"
FX_VST3_SRC="$FX_ART/VST3/ErraSynth FX.vst3"
FX_VST3_BIN="$FX_VST3_SRC/Contents/x86_64-win/ErraSynth FX.vst3"
FX_VST2_SRC="$FX_ART/VST/ErraSynth FX.dll"

# auto (default) packs whatever was built. Stated rather than guessed, because a
# package that silently grows a second product the day a build tree happens to
# hold one is not a release decision this script gets to make on its own.
PACK_FX="${ERRA_PACK_FX:-auto}"
case "$PACK_FX" in
  auto)
    if [ -f "$FX_VST3_BIN" ]; then
      PACK_FX=1
    else
      PACK_FX=0
      echo "NOTE: no FX artefacts in $FX_ART - packing the synth alone."
      echo "      (build with -Target ErraSynthFX_All, or pass ERRA_PACK_FX=0 to say so)"
    fi ;;
  0|off|OFF|false|no) PACK_FX=0 ;;
  *)                  PACK_FX=1 ;;
esac

# An incremental configure can update the header without relinking the products.
# Validate every selected binary before creating the release directory.
check_artifact() {
  [ -f "$1" ] || { echo "MISSING artefact: $1" >&2; exit 1; }
  if [ "$1" -ot "$STAMP_HEADER" ]; then
    echo "REFUSING to pack: $1 predates $STAMP_HEADER. Rebuild all selected formats." >&2
    exit 1
  fi
}
check_artifact "$ART/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3"
if [ "$PACK_VST2" = 1 ]; then check_artifact "$ART/VST/ErraSynth.dll"; fi
check_artifact "$ART/Standalone/ErraSynth.exe"
INDEX_EXE="${ERRA_BUILD_TREE:-C:/osb}/ErraPresetIndex.exe"
check_artifact "$INDEX_EXE"
check_artifact "${ERRA_BUILD_TREE:-C:/osb}/ErraDraft.exe"
if [ "$PACK_FX" = "1" ]; then
  check_artifact "$FX_EXE_SRC"
  check_artifact "$FX_VST3_BIN"
  if [ "$PACK_VST2" = 1 ]; then check_artifact "$FX_VST2_SRC"; fi
fi

# ---- transcribe deps, checked before anything is written --------------------
#  TRANSCRIBE stays a dead tab without these, and a dead tab reports no error
#  anywhere - the user just sees a page that does nothing. Measured 2026-12-12:
#  this used to be a WARNING with exit 0, so a 24 MB package (instead of 37 MB)
#  shipped with no onnxruntime.dll and no model, and nothing failed.
#
#  Why it goes missing so easily: `resources/models/*.onnx` is gitignored, so
#  every worktree has its own copy of the model and a fresh worktree has none.
#  Packing from such a worktree is the normal case, not the exotic one.
#
#  Checked HERE, before the release folder is created, because exiting later
#  would leave a half-written folder behind and the next run refuses to
#  overwrite it ("same version + commit + day built twice?").
ORT_DLL="$SRC_TREE/third_party/onnxruntime/lib/onnxruntime.dll"
MODEL="$SRC_TREE/resources/models/basic_pitch.onnx"
if [ ! -f "$ORT_DLL" ] || [ ! -f "$MODEL" ]; then
  if [ "${ERRA_ALLOW_NO_TRANSCRIBE:-0}" != "1" ]; then
    echo "REFUSING to pack: TRANSCRIBE deps are missing from '$SRC_TREE'." >&2
    echo "  ort:   $ORT_DLL  $([ -f "$ORT_DLL" ] && echo '(ok)' || echo '(MISSING)')" >&2
    echo "  model: $MODEL  $([ -f "$MODEL" ] && echo '(ok)' || echo '(MISSING, gitignored)')" >&2
    echo >&2
    echo "  The model is gitignored, so each worktree has its own copy. Take one" >&2
    echo "  from a worktree that has it, then pack again:" >&2
    echo "    cp <other-worktree>/resources/models/basic_pitch.onnx resources/models/" >&2
    echo "  Expected package size with it: ~37 MB (synth). Without: ~24 MB." >&2
    echo "  To ship a knowingly crippled package anyway: ERRA_ALLOW_NO_TRANSCRIBE=1" >&2
    exit 1
  fi
  echo "WARNING: transcribe deps missing AND ERRA_ALLOW_NO_TRANSCRIBE=1 -"
  echo "         this package cannot transcribe. Product ships broken on purpose."
fi

# VST3 ships as the standard bundle, not as a bare file. A bare .vst3 is legal
# (Vital ships one) but the plugin looks for its factory Modules/ next to the
# binary it was loaded from: as a bare file in Common Files\VST3\ that lookup
# lands on Common Files\VST3\Modules\ - a folder shared with every other vendor
# on the machine. Inside a bundle the same lookup lands in
# ErraSynth.vst3\Contents\x86_64-win\Modules\ and stays ours. The bundle also
# carries moduleinfo.json, which the bare-file form silently dropped.
VST3_SRC="$ART/VST3/ErraSynth.vst3"
VST3_DST="$DIR/VST3/ErraSynth.vst3"
mkdir -p "$VST3_DST/Contents/x86_64-win" "$VST3_DST/Contents/Resources" \
         "$DIR/Standalone"
if [ "$PACK_VST2" = 1 ]; then mkdir -p "$DIR/VST"; fi
cp "$VST3_SRC/Contents/x86_64-win/ErraSynth.vst3" "$VST3_DST/Contents/x86_64-win/"
# The ErraSynth.map beside it is the linker's symbol table (~38 MB) and is not
# part of the plugin. Deliberately left behind.
if [ -f "$VST3_SRC/Contents/Resources/moduleinfo.json" ]; then
  cp "$VST3_SRC/Contents/Resources/moduleinfo.json" "$VST3_DST/Contents/Resources/"
else
  echo "WARNING: no moduleinfo.json in $VST3_SRC (hosts still load the plugin)"
fi
if [ "$PACK_VST2" = 1 ]; then cp "$ART/VST/ErraSynth.dll"       "$DIR/VST/"; fi
cp "$ART/Standalone/ErraSynth.exe" "$DIR/Standalone/"

# ---- the FX product ----------------------------------------------------------
#  One release package, two products, and deliberately two installers: the FX
#  .iss carries its own AppId (_notes/docs/FX_PLUGIN_PLAN.md §2.5, acceptance criterion
#  1 - installing FX must not uninstall the synth). Those are orthogonal: this
#  folder is the payload for both wizards.
#
#  They share the format folders here for a measured reason. The CRT runtime, the
#  factory Modules/ and the mascots/ are byte-identical between the two binaries
#  (both link the same static engine, both read the same faust/out and
#  resources/mascots), so one copy of each serves both - shipping a second set
#  would be ~120 MB that then goes stale independently.
#
#    Standalone/ErraSynth FX.exe   beside the synth's exe, sharing Modules/ mascots/ CRT
#    VST3/ErraSynth FX.vst3/       its own bundle - a bundle cannot share Contents/
#    VST/ErraSynth FX.dll          beside the synth's dll, same reasoning
#
#  FX carries no models/ and no onnxruntime.dll: TRANSCRIBE is behind
#  `#if !ERRA_FX_ONLY` in ErraSynthEditor.cpp, so the page does not exist in this
#  product and the 19 MB runtime would be loaded by nothing.
# Which format folders receive the shared payload (CRT, Modules, mascots). The
# synth's three stay first and in the same order as before, so ERRA_PACK_FX=0
# produces byte-for-byte the package this script has always produced.
SYNTH_DIRS=("VST3/ErraSynth.vst3/Contents/x86_64-win")
if [ "$PACK_VST2" = 1 ]; then SYNTH_DIRS+=("VST"); fi
SYNTH_DIRS+=("Standalone")
FORMAT_DIRS=("${SYNTH_DIRS[@]}")

if [ "$PACK_FX" = "1" ]; then
  FX_VST3_DST="$DIR/VST3/ErraSynth FX.vst3"
  mkdir -p "$FX_VST3_DST/Contents/x86_64-win" "$FX_VST3_DST/Contents/Resources"
  cp "$FX_VST3_BIN" "$FX_VST3_DST/Contents/x86_64-win/"
  if [ -f "$FX_VST3_SRC/Contents/Resources/moduleinfo.json" ]; then
    cp "$FX_VST3_SRC/Contents/Resources/moduleinfo.json" "$FX_VST3_DST/Contents/Resources/"
  else
    echo "WARNING: no moduleinfo.json in $FX_VST3_SRC"
  fi
  cp "$FX_EXE_SRC"  "$DIR/Standalone/ErraSynth FX.exe"
  if [ "$PACK_VST2" = 1 ]; then cp "$FX_VST2_SRC" "$DIR/VST/ErraSynth FX.dll"; fi
  FORMAT_DIRS+=("VST3/ErraSynth FX.vst3/Contents/x86_64-win")
  echo "FX product: $FORMATS"
fi

# Standalone and VST are shared. Each VST3 has its own module directory.
for folder in "${FORMAT_DIRS[@]}"; do
  cp "$INDEX_EXE" "$DIR/$folder/ErraPresetIndex.exe"
  cmp -s "$INDEX_EXE" "$DIR/$folder/ErraPresetIndex.exe" || exit 1
done

# ---- the MSVC runtime, travelling with the binaries --------------------------
# The three binaries link the CRT dynamically (/MD), so their import tables name
# MSVCP140.dll, VCRUNTIME140.dll and VCRUNTIME140_1.dll. A redistributable
# package normally supplies those - but a clean Windows supplies none of them,
# and on such a machine the plugin fails to load while the host reports nothing
# that points at the cause. Measured on the machine this was written on: it has
# 2010/2012/2013 installed and nothing newer, and the MSVCP140.dll sitting in
# System32 arrived with Visual Studio rather than with a redistributable. That
# is precisely the case a release handed to a stranger cannot rely on.
#
# So the three DLLs travel *beside each binary*. Windows resolves an import from
# the directory of the module being loaded before it looks in System32, so the
# local copy wins and the package needs nothing installed first. They go into
# both format folders for the same reason the factory modules do: each
# format looks next to the binary it was loaded from, so a copied VST3 bundle
# has to carry its own.
#
# The source is Visual Studio's own redist folder, not System32. That folder is
# the copy Microsoft licenses for redistribution, and it matches the toolchain
# the binaries were linked with; System32 holds whatever some other installer
# last dropped there, with no licence to pass on.
#
# The set is closed, and that was checked rather than assumed: MSVCP140.dll's
# import table names only VCRUNTIME140.dll and VCRUNTIME140_1.dll, and neither
# of those names anything further. concrt140, msvcp140_1/_2/_atomic_wait/
# _codecvt_ids and vccorlib140 are not reachable from these binaries, so they
# are deliberately not shipped - 10 files would be ~1.8 MB of dead weight.
#
# Not solved by switching to /MT instead: wasmtime.lib is a prebuilt /MD library
# (see third_party/wasmtime/README.md), so a static CRT in the main target would
# fail to link with LNK2038. Measured 2026-10-08.
CRT_SRC=""
for c in "/c/Program Files/Microsoft Visual Studio/2022/"*"/VC/Redist/MSVC/"*"/x64/Microsoft.VC143.CRT" \
         "/c/Program Files (x86)/Microsoft Visual Studio/2022/"*"/VC/Redist/MSVC/"*"/x64/Microsoft.VC143.CRT"; do
  if [ -d "$c" ]; then CRT_SRC="$c"; break; fi
done
if [ -z "$CRT_SRC" ]; then
  echo "FATAL: no Visual Studio 2022 VC143 redist folder found."
  echo "  Looked for: .../VC/Redist/MSVC/<ver>/x64/Microsoft.VC143.CRT"
  echo "  Nothing in the repo carries these - install Visual Studio 2022 with the"
  echo "  Desktop development with C++ workload, then pack again."
  exit 1
fi
CRT_DLLS="msvcp140.dll vcruntime140.dll vcruntime140_1.dll"
for dll in $CRT_DLLS; do
  [ -f "$CRT_SRC/$dll" ] || { echo "FATAL: $dll missing from $CRT_SRC"; exit 1; }
done
for d in "${FORMAT_DIRS[@]}"; do
  for dll in $CRT_DLLS; do
    cp "$CRT_SRC/$dll" "$DIR/$d/$dll"
  done
done
CRT_VER="$(printf '%s' "$CRT_SRC" | sed -n 's#.*/MSVC/\([^/]*\)/.*#\1#p')"

# Ship the kit beside each binary. Only the files listed by the packer enter it.
for d in "${FORMAT_DIRS[@]}"; do
  "${ERRA_BRIDGE_PYTHON:-python}" -B -X utf8 "$SRC_TREE/tools/pack_module_kit.py" "$DIR/$d/ModuleKit"
done

# ---- factory modules ---------------------------------------------------------
# Shipped as files beside the binary rather than compiled in (faust/README.md
# has the reasoning: a wasm module is executable content, so keeping it a file
# keeps its licence, its size and its update cycle separate from the plugin's).
#
# They go into *each* format folder, because the plugin finds them by asking the
# OS which file it was loaded from: a copied VST3 folder carries its own
# Modules/, and that is the point of the layout.
MODULES_SRC="$SRC_TREE/faust/out"
MODULE_COUNT=0
if ls -d "$MODULES_SRC"/*/ >/dev/null 2>&1; then
  # VST3's copy goes *inside* the bundle, one level under Contents/ - that is
  # where the binary sits, and the lookup follows the binary.
  for d in "${FORMAT_DIRS[@]}"; do
    mkdir -p "$DIR/$d/Modules"
    # One folder per module, copied whole: the .wasm, its .json and its .png
    # are one thing that travels together, so a new kind of sidecar file needs
    # no change here at all.  This used to be one glob per extension, which is
    # precisely how the artwork got left out of the package - right on the
    # machine it was drawn on, missing on every other one.
    for m in "$MODULES_SRC"/*/; do
      [ -d "$m" ] || continue
      cp -r "$m" "$DIR/$d/Modules/"
    done
  done
  MODULE_COUNT=$(ls -d "$MODULES_SRC"/*/ 2>/dev/null | wc -l | tr -d ' ')
else
  echo "WARNING: no factory modules in $MODULES_SRC"
  echo "         build them first:  cd faust && node build.mjs"
fi

# ---- the transcribe engine's runtime and model -------------------------------
# TRANSCRIBE hands its audio to ONNX Runtime, which runs the Basic Pitch graph:
# one 19 MB DLL and one 226 KB model. Both are reached through LoadLibrary at
# run time rather than linked, so a package that omits them still loads as a
# plug-in - the page just says "engine unavailable" and every other tab is
# unaffected. That degradation is the whole reason the loader is lazy, but it is
# not what a tester should receive: it turns a working feature into a dead tab
# that reports no error anywhere.
#
# This folder is where the search order in Source/Transcribe/TranscribePaths.cpp
# begins, so they go beside each binary, next to the CRT DLLs and for the same
# reason. VST3's copy lands inside the bundle, one level under Contents/, which
# is where its binary sits.
#
# Added 2026-10-24, the day the page started working: until then nothing here
# carried them, and a packaged build could not transcribe at all.
# $ORT_DLL and $MODEL were resolved and checked before the release folder was
# created (see "transcribe deps, checked before anything is written"). They are
# copied here because this is the point where the format folders exist.
if [ -f "$ORT_DLL" ] && [ -f "$MODEL" ]; then
  for d in "${SYNTH_DIRS[@]}"; do
    cp "$ORT_DLL" "$DIR/$d/onnxruntime.dll"
    mkdir -p "$DIR/$d/models"
    cp "$MODEL" "$DIR/$d/models/basic_pitch.onnx"
  done
  echo "transcribe deps: onnxruntime.dll + models/basic_pitch.onnx"
else
  echo "WARNING: transcribe deps vanished between the check and this copy"
  echo "         ort:   $ORT_DLL"
  echo "         model: $MODEL"
fi

# ---- factory characters ------------------------------------------------------
# Same three folders and same reasoning as the modules above: the plugin finds
# these by asking the OS which file it was loaded from, so a copied VST3 folder
# carries its own mascots/ and that is the point of the layout.
#
# Kept as files rather than compiled in like the shipped skin, because a
# character exists to be opened, copied and edited - a folder of PNGs is the
# thing the readme tells the user to work on, and it should not need a rebuild
# of the plugin to change one frame.
#
# A folder without mascot.json is not a character and is skipped loudly: copying
# it would put something in the user's Mascots folder that the loader reports as
# broken, and the report would name a character they never asked for.
MASCOTS_SRC="$SRC_TREE/resources/mascots"
MASCOT_COUNT=0
if ls -d "$MASCOTS_SRC"/*/ >/dev/null 2>&1; then
  # Counted once, before the three copies, rather than once per copy and divided
  # afterwards: the same set goes into every format folder, so the number in
  # VERSION.txt is how many characters a user gets, not how many directories were
  # written.
  for m in "$MASCOTS_SRC"/*/; do
    if [ -f "$m/mascot.json" ]; then
      MASCOT_COUNT=$((MASCOT_COUNT + 1))
    else
      echo "WARNING: $(basename "$m") has no mascot.json - not shipped"
    fi
  done

  for d in "${FORMAT_DIRS[@]}"; do
    mkdir -p "$DIR/$d/mascots"
    for m in "$MASCOTS_SRC"/*/; do
      [ -f "$m/mascot.json" ] || continue
      # The whole folder in one cp: mascot.json, active/ and idle/ travel as one
      # thing, so a character can never be half-present in the package.
      cp -r "$m" "$DIR/$d/mascots/"
    done
  done
else
  echo "WARNING: no factory characters in $MASCOTS_SRC"
  echo "         a new install will still get Default, drawn at first run"
fi

# ---- licence texts -----------------------------------------------------------
# A folder you cannot hand to a stranger is not a release. GPLv3 §6 requires the
# licence and the corresponding source to travel with the binary; OFL 1.1 and
# Apache-2.0 require the same for the six fonts baked into it. Copy them all.
LICE="$DIR/licences"
mkdir -p "$LICE"

MISSING_LICENCES=""
copy_licence() {  # <source file> <name inside licences/>
  if [ -f "$1" ]; then
    cp "$1" "$LICE/$2"
  else
    echo "WARNING: licence text not found: $1"
    MISSING_LICENCES="$MISSING_LICENCES $2"
  fi
}

copy_licence "$SRC_TREE/LICENSE"                                 "GPLv3.txt"
# The combined work is GPLv3 plus JUCE's AGPLv3, so it runs under AGPLv3 §13 as
# well; §4 wants the licence text itself to travel with the binary, and until now
# licences/JUCE-AGPLv3.md carried only JUCE's summary and a link.
copy_licence "$SRC_TREE/LICENSE-AGPL-3.0.txt"                    "AGPL-3.0.txt"
copy_licence "$SRC_TREE/NOTICE.md"                               "NOTICE.md"
copy_licence "$JUCE_DIR/LICENSE.md"                              "JUCE-AGPLv3.md"
copy_licence "$SRC_TREE/resources/fonts/OFL.txt"                 "OFL-1.1.txt"
copy_licence "$SRC_TREE/resources/fonts/Apache-2.0.txt"          "Apache-2.0.txt"

copy_licence "$SRC_TREE/third_party/wasmtime/LICENSE"            "wasmtime-Apache-2.0-LLVM-exception.txt"
# onnxruntime.dll is copied beside each format below (TRANSCRIBE loads it at
# run time, not at link time). MIT requires its notice to travel with every
# copy, and NOTICE.md only names the licence and points at this file - the
# file itself was missing from licences/ until now.
copy_licence "$SRC_TREE/third_party/onnxruntime/LICENSE"         "onnxruntime-MIT.txt"
copy_licence "$SRC_TREE/Source/third_party/zstd/LICENSE"         "zstd-BSD-Datadog.txt"
copy_licence "$SRC_TREE/Source/third_party/zstd/ZSTD_LICENSE"    "zstd-BSD-Meta.txt"

# Windows stdio MCP. Keep Python and its dependencies outside plugin scan paths.
# Use the release interpreter from a venv with PyInstaller installed.
"${ERRA_BRIDGE_PYTHON:-python}" "$SRC_TREE/tools/build_agent_bridge.py" "$DIR/AgentBridge" \
  --draft-worker "${ERRA_BUILD_TREE:-C:/osb}/ErraDraft.exe"
test -s "$DIR/AgentBridge/ErraDraft.exe"

# ---- mascot authoring tools --------------------------------------------------
# validate.py says whether a pack is legal; preview.py turns one into a single
# self-contained HTML that plays in a browser.  Neither imports anything outside
# the standard library, because the audience is someone who drew a character -
# not someone who has Pillow installed.
#
# Top level, one copy, not per-format: a tool has nothing to do with which
# binary the user runs.  Documents\ErraSynth\Mascots\README.txt points here.
TOOLS_SRC="$SRC_TREE/tools/mascot"
TOOL_COUNT=0
if [ -d "$TOOLS_SRC" ]; then
  mkdir -p "$DIR/tools/mascot"
  cp "$TOOLS_SRC"/*.py "$DIR/tools/mascot/"
  # The README explains which script does what; a folder of two .py files with no
  # sentence around them is the version an author opens once and closes.
  if [ -f "$TOOLS_SRC/README.md" ]; then
    cp "$TOOLS_SRC/README.md" "$DIR/tools/mascot/"
  fi
  TOOL_COUNT=$(ls "$DIR/tools/mascot"/*.py 2>/dev/null | wc -l | tr -d ' ')
else
  # Not fatal: an install without the mascot tools still runs, it just leaves
  # the author with no way to check their own pack.
  echo "WARNING: no mascot tools in $TOOLS_SRC"
fi

# Which products this folder holds. Said in VERSION.txt rather than inferred
# from which files exist, because the two installers are separate downloads of
# the same payload and someone unpacking this a month later needs to know at a
# glance whether the FX folder they are missing was ever here.
if [ "$PACK_FX" = "1" ]; then
  PRODUCT_LINE="synth + fx  (two products, two installers - see README)"
else
  PRODUCT_LINE="synth only"
fi

BUILD_TIME=$(date "+%Y-%m-%d %H:%M")
cat > "$DIR/VERSION.txt" <<EOF
ErraSynth release
version:    $VERSION
git commit: $HASH ($BRANCH)${DIRTY:+  [working tree had uncommitted changes]}
built:      $BUILD_TIME
products:   $PRODUCT_LINE
formats:    $FORMATS
interface:  $UI_NAME  (ERRA_SYNTH_OFFICIAL_UI=${UI_RAW:-OFF})
config:     ${BUILD_TYPE:-unknown}
source:     see SOURCE.md in this folder
licences:   see licences/ in this folder
modules:    $MODULE_COUNT factory module(s), in a Modules/ folder beside each
            format's binary - keep them together, the plugin looks next to
            itself for them
mascots:    $MASCOT_COUNT factory character(s), in a mascots/ folder beside each
            format's binary. The plugin copies them into
            Documents\\ErraSynth\\Mascots\\ the first time it runs, and keeps
            them there as ordinary files you can edit or delete.
Agent Bridge: AgentBridge/ contains the local MCP server, guide and exportable skill.
              For portable use copy this folder beside the standalone executable.
              In SETTINGS > AI AGENT copy the configuration to your MCP host.
mascot tools: $TOOL_COUNT script(s) in tools/mascot/ - check or preview a
            character you drew. Python 3, no extra packages. See
            Documents\\ErraSynth\\Mascots\\README.txt
runtime:    the MSVC runtime - MSVCP140.dll, VCRUNTIME140.dll and
            VCRUNTIME140_1.dll from Visual Studio $CRT_VER - sits beside each
            binary. Keep them there: the plugin loads them from its own folder,
            so no Visual C++ redistributable has to be installed first.
EOF

cat > "$DIR/README.txt" <<'EOF'
ErraSynth - installation
========================

1. VST3\ErraSynth.vst3\  ->  copy the WHOLE folder to:
   C:\Program Files\Common Files\VST3\
   The folder *is* the plugin. Do not pull the file out of it: it needs its
   Contents\ folder, and Contents\x86_64-win\Modules\ and \mascots\ must stay
   beside the binary or the factory effects and characters disappear.

EOF
if [ "$PACK_VST2" = 1 ]; then
  cat >> "$DIR/README.txt" <<'EOF'
2. VST\ErraSynth.dll  ->  copy the whole VST\ folder (the dll and its
   Modules\ and mascots\ together) into a folder your host scans.
   (FL Studio: Options > File settings > add the folder to the
   VST search path, then rescan)
   VST2 has no standard install location, so this one is the only part you
   have to place yourself.

EOF
else
  echo "2. No VST2 plug-ins are included. Keep previous VST2 folders for older projects." >> "$DIR/README.txt"
fi
cat >> "$DIR/README.txt" <<'EOF'
3. Standalone\ErraSynth.exe  ->  keep the folder together and double-click
   the exe. It looks for Modules\ and mascots\ beside itself too.

4. MSVCP140.dll, VCRUNTIME140.dll and VCRUNTIME140_1.dll  ->  already in place.
   These are the Visual C++ runtime, and each format folder above
   carries its own copy next to its binary. Leave them there: Windows loads
   them out of the plugin's own folder, which is what lets this build run on
   a machine that has never had a Visual C++ redistributable installed.
   Putting a format folder somewhere on its own - the dll without them, or a
   VST3 bundle with its Contents\x86_64-win\ emptied out - is the one way to
   break a copy that otherwise just works.

The second product: ErraSynth FX
--------------------------------
This folder also carries ErraSynth FX - the same effects engine as a standalone
effect: no oscillators, no voices, and four pages (FX, MODULES, MATRIX,
PRESETS). It is a separate plug-in with its own installer and its own Add/Remove
entry, so uninstalling one leaves the other alone. By hand, the destinations are
the same formats, under its own name:

  VST3\ErraSynth FX.vst3\      ->  C:\Program Files\Common Files\VST3\
EOF
if [ "$PACK_VST2" = 1 ]; then
  echo '  VST\ErraSynth FX.dll         ->  the folder your host scans for VST2' >> "$DIR/README.txt"
fi
cat >> "$DIR/README.txt" <<'EOF'
  Standalone\ErraSynth FX.exe  ->  keep the folder together, double-click it

It reads Modules\ and mascots\ beside its own binary, exactly like the synth, and
it has no TRANSCRIBE page, so it needs neither models\ nor onnxruntime.dll.
Install only what you want to use; skipping ErraSynth FX costs you nothing in the
synth, and the FX installer is the smaller download if that is all you need.

Updating from an earlier version
--------------------------------
Copy to the same destinations and let the files be replaced. Do not remove
the old one first: there is no uninstall step and no upgrade step, and the
file names have not changed. Close your DAW before overwriting, or Windows
will not let go of a plug-in that is currently loaded. Then rescan in the
host, exactly as after a first install.

Nothing of yours is in these folders, so an update cannot touch your work.
Documents\ErraSynth and %APPDATA%\ErraSynth are not part of any copy step.

First launch creates your content folders automatically. There is no
installer step for these - loading the plugin once is enough.

  %APPDATA%\ErraSynth\      machine state: settings, logs. Nothing here is
                            worth keeping if you move to another machine.

  Documents\ErraSynth\      your content. This is the folder to back up;
                            it is the only one holding material you made.

    Presets\                your preset library. Scanned recursively, so
                            subfolders are fine and are shown as part of
                            the preset name.
    Wavetables\             wavetables.
    Modules\                your own DSP effects, one <name>.wasm plus a
                            same-named <name>.json beside it. Six factory
                            modules ship in a Modules\ folder next to the
                            plugin binary; a module of the same name here
                            takes precedence.
    Mascots\                the little character on the desktop. One folder
                            per character: mascot.json plus active\ and idle\
                            PNGs. Seeded from the mascots\ folder next to the
                            plugin binary the first time it runs, and left
                            alone afterwards - deleting one is a real
                            deletion. README.txt in this folder explains the
                            frame format.
    Agent\skills\           plain .md files that steer the built-in AI:
                            your own skills and notes. Edit them in any
                            text editor; they take effect on the next
                            message. This folder starts empty on purpose.
    Generated\              audio the AI wrote for you. Created the first
                            time it writes any.
    Skins\                  reserved. Not read by this version yet.

Everything the synth reads or writes for you stays inside those two trees.

Optional: SETUP > LIBRARY lets you point at your Serum 1 / Serum 2 /
Vital preset folders so the AI page can browse and import from them.

AI page (bring your own key): any OpenAI-compatible endpoint works.
Enter the endpoint / model / API key on the AI tab; keys stay on your
machine. Everything the AI changes is applied immediately.


Licensing
---------
ErraSynth is free software under the GNU GPL version 3. It embeds JUCE 8
(AGPLv3) and is built on a fork of vital (GPLv3), plus the fonts and
libraries listed in licences/. See:
  licences/GPLv3.txt      ErraSynth itself
  licences/NOTICE.md      everything else, component by component
  SOURCE.md               where the source for this exact build comes from
Distributing this folder means distributing those licences with it - leave
the licences/ folder where it is.
EOF

# ---- SOURCE.md ---------------------------------------------------------------
# GPLv3 §6 and AGPLv3 both say the recipient of a binary must be able to get the
# source. Say where, and say honestly what is missing when a bare tarball cannot
# be rebuilt on its own.
SOURCE_URL="${ERRA_SOURCE_URL:-}"
if [ -n "$SOURCE_URL" ]; then
  SOURCE_HOW="This build was published from $SOURCE_URL. Get the exact revision with:

    git clone $SOURCE_URL
    git checkout $FULL_HASH"
else
  SOURCE_HOW="No public download URL was recorded for this build (pass
ERRA_SOURCE_URL=<url> to pack-release.sh to embed one next time). If you were
handed this folder without the source, then whoever gave it to you is required
by the GPLv3 to make the corresponding source available to you - ask them, or
use the contact that came with the folder."
fi

# vital is the one dependency a recipient cannot reconstruct from instructions:
# it publishes no tags and no releases, so "upstream plus our patch" names no
# revision anyone can fetch. When the release carries the archive built by
# scripts/pack-vital-source.sh, point at it instead of at a patch with no tree.
VITAL_HOW="the vital project by Matt Tytel, plus \`patches/vital-errasynth.patch\` from this repo (apply with \`scripts/setup-vital.sh\`)"
if [ -n "${ERRA_VITAL_SOURCE_URL:-}" ]; then
  VITAL_HOW="attached to this release: \`$ERRA_VITAL_SOURCE_URL\` — the unmodified
vital snapshot, the fork patch and the setup script, i.e. the exact tree this
build compiled (built by \`scripts/pack-vital-source.sh\`)"
fi

cat > "$DIR/SOURCE.md" <<EOF
# Source for this build

ErraSynth is GPLv3, and JUCE 8 is AGPLv3. Both licences say that whoever gets
these binaries must also be able to get the source they were built from. This
file records which revision this is and how to rebuild it.

## Exact revision

| | |
|---|---|
| project | ErraSynth $VERSION |
| branch | $BRANCH |
| commit | $FULL_HASH (\`$HASH\`) |
| built | $BUILD_TIME |
| interface | $UI_NAME |
| config | ${BUILD_TYPE:-unknown} (ERRA_SYNTH_OFFICIAL_UI=${UI_RAW:-OFF}) |

## How to get it

$SOURCE_HOW

## What a bare copy of the source still needs

The project's own source is not enough to reproduce these binaries. The build
also needs the components below, which are deliberately not committed here:

| Component | Why it is missing | Where to get it |
|---|---|---|
| vital (engine) | upstream, GPLv3 | $VITAL_HOW |
| JUCE 8.0.6 | vendored next to the project, not inside it | the JUCE repository, tag 8.0.6 |
| wasmtime 49.0.1 static lib | \`*.lib\` is gitignored, 84 MB | see \`third_party/wasmtime/README.md\` for the exact upstream zip |
| VST2 SDK headers | Steinberg forbids redistribution | supply your own; only needed for the VST2 format |

See \`README.md\` in the source tree for the full build instructions.
EOF

# Optional: attach the project's own source as a tarball. Off by default because
# it is large and, as the table above says, not sufficient on its own - turning it
# on is a convenience, not a compliance substitute.
if [ "${ERRA_RELEASE_SOURCE:-0}" = "1" ]; then
  mkdir -p "$DIR/source"
  git -C "$SRC_TREE" archive --format=tar.gz \
      --prefix="ErraSynth-${HASH}/" -o "$DIR/source/ErraSynth-${HASH}-source.tar.gz" HEAD
  echo "source archive attached: $(du -h "$DIR/source/ErraSynth-${HASH}-source.tar.gz" | cut -f1)"
fi

if [ "$PACK_VST2" = 0 ]; then
  "${ERRA_BRIDGE_PYTHON:-python}" -B "$ROOT/tools/check_no_vst2.py" "$DIR"
fi
"${ERRA_BRIDGE_PYTHON:-python}" -B -X utf8 "$SRC_TREE/tools/windows_delivery.py" assemble "$DIR"
echo "Packed: $DIR"
ls -lR "$DIR"

if [ -n "$MISSING_LICENCES" ]; then
  echo
  echo "*** INCOMPLETE: these licence texts were not found and are NOT in the package:"
  for m in $MISSING_LICENCES; do echo "      licences/$m"; done
  echo "    Ship it anyway only if you know why they are absent."
  exit 2
fi

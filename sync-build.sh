#!/usr/bin/env bash
# Sync fresh OpenSynth build artefacts to every install location.
#
# Run after `ninja` in C:/osb. Copies VST3 / VST2 / Standalone and verifies
# each destination is byte-identical to the build output via md5.
#
# Usage:  bash sync-build.sh
#
# NOTE: the Standalone exe cannot be overwritten while it is running.
#       Close OpenSynth first, or that one file is skipped with a warning.

set -u

SRC="C:/osb/OpenSynth_artefacts/Release"
VST3_SRC="$SRC/VST3/OpenSynth.vst3/Contents/x86_64-win/OpenSynth.vst3"
VST2_SRC="$SRC/VST/OpenSynth.dll"
EXE_SRC="$SRC/Standalone/OpenSynth.exe"

# Destination 1+2 are "flat" folders: dll/vst3/exe sitting side by side,
# which is the layout the user's other products use.
FLAT_DIRS=(
  "D:/errasynth"
  "D:/Plugins/Erraticer/OpenSynth"
)
# Destination 3 is the standard VST3 bundle form.
BUNDLE_DIR="C:/Users/weixi/AppData/Local/Programs/Common/VST3/OpenSynth.vst3/Contents/x86_64-win"

for f in "$VST3_SRC" "$VST2_SRC" "$EXE_SRC"; do
  if [ ! -f "$f" ]; then
    echo "ERROR: missing build artefact: $f" >&2
    echo "       build first:  cd /c/osb && ninja OpenSynth_All" >&2
    exit 1
  fi
done

copy_flat() {
  local dir="$1"
  mkdir -p "$dir"
  cp -f "$VST3_SRC" "$dir/OpenSynth.vst3"
  cp -f "$VST2_SRC" "$dir/OpenSynth.dll"
  if cp -f "$EXE_SRC" "$dir/OpenSynth.exe" 2>/dev/null; then
    :
  else
    echo "  WARN: $dir/OpenSynth.exe is locked (Standalone still running?) - skipped"
  fi
  echo "  -> $dir"
}

echo "syncing from $SRC"
for d in "${FLAT_DIRS[@]}"; do copy_flat "$d"; done
mkdir -p "$BUNDLE_DIR"
cp -f "$VST3_SRC" "$BUNDLE_DIR/OpenSynth.vst3"
echo "  -> $BUNDLE_DIR (VST3 bundle)"

echo
echo "verify (build output vs installed):"
fail=0
check() { # src dst
  local a b
  a=$(md5sum "$1" | cut -d' ' -f1)
  b=$(md5sum "$2" 2>/dev/null | cut -d' ' -f1)
  if [ "$a" = "$b" ]; then
    printf '  OK   %s  %s\n' "${a:0:12}" "$2"
  else
    printf '  FAIL %s != %s  %s\n' "${a:0:12}" "${b:0:12}" "$2"
    fail=1
  fi
}

for d in "${FLAT_DIRS[@]}"; do
  check "$VST3_SRC" "$d/OpenSynth.vst3"
  check "$VST2_SRC" "$d/OpenSynth.dll"
  [ -f "$d/OpenSynth.exe" ] && check "$EXE_SRC" "$d/OpenSynth.exe"
done
check "$VST3_SRC" "$BUNDLE_DIR/OpenSynth.vst3"

echo
if [ "$fail" -eq 0 ]; then echo "all destinations match the build output"; else echo "MISMATCH - see FAIL lines above"; fi
exit "$fail"

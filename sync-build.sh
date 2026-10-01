#!/usr/bin/env bash
# Sync fresh ErraSynth build artefacts to every install location.
#
# Run after `ninja` in C:/osb. Copies VST3 / VST2 / Standalone and verifies
# each destination is byte-identical to the build output via md5.
#
# Usage:  bash sync-build.sh
#
# NOTE: the Standalone exe cannot be overwritten while it is running.
#       Close ErraSynth first, or that one file is skipped with a warning.

set -u

# Build tree: override with ERRA_BUILD_TREE env var for per-line worktrees
# (e.g. ERRA_BUILD_TREE="D:/osb-agent-preset"). Default remains C:/osb (main).
SRC="${ERRA_BUILD_TREE:-C:/osb}/ErraSynth_artefacts/Release"
VST3_BUNDLE_SRC="$SRC/VST3/ErraSynth.vst3"
VST3_SRC="$VST3_BUNDLE_SRC/Contents/x86_64-win/ErraSynth.vst3"
# The bundle's descriptor. juce_vst3_helper writes it next to the binary, and
# a host that finds no moduleinfo.json has to instantiate the module to learn
# what it is - so it belongs in the installed bundle, not only in the build
# tree. It was silently left behind until 2026-10-01 because BUNDLE_DIR below
# names the x86_64-win subfolder and only ever copied the binary into it.
MODULEINFO_SRC="$VST3_BUNDLE_SRC/Contents/Resources/moduleinfo.json"
VST2_SRC="$SRC/VST/ErraSynth.dll"
EXE_SRC="$SRC/Standalone/ErraSynth.exe"

# Single flat folder: dll/vst3/exe sitting side by side, which is the layout
# the user's other products use.
# NOTE 2026-10-01: "D:/Plugins/Erraticer/ErraSynth" was a byte-identical
# duplicate of this one, so FL listed the plugin twice (ErraSynth +
# ErraSynth_2). It has been removed; do not add it back.
FLAT_DIRS=(
  "D:/errasynth"
)
# Destination 3 is the standard VST3 bundle form.
BUNDLE_DIR="C:/Users/weixi/AppData/Local/Programs/Common/VST3/ErraSynth.vst3/Contents/x86_64-win"

for f in "$VST3_SRC" "$MODULEINFO_SRC" "$VST2_SRC" "$EXE_SRC"; do
  if [ ! -f "$f" ]; then
    echo "ERROR: missing build artefact: $f" >&2
      echo "       build first:  cd /c/osb && ninja ErraSynth_All" >&2
      echo "       (or: powershell -File scripts/build-line.ps1 -BuildTree C:\\osb)" >&2
      echo "       NOTE: never invoke bare ninja - the MSVC env (INCLUDE/LIB/PATH)" >&2
      echo "             must be set first, otherwise every file dies with" >&2
      echo "             C1083 cannot open include file 'algorithm'." >&2
    exit 1
  fi
done

copy_flat() {
  local dir="$1"
  mkdir -p "$dir"
  cp -f "$VST3_SRC" "$dir/ErraSynth.vst3"
  cp -f "$VST2_SRC" "$dir/ErraSynth.dll"
  if cp -f "$EXE_SRC" "$dir/ErraSynth.exe" 2>/dev/null; then
    :
  else
    echo "  WARN: $dir/ErraSynth.exe is locked (Standalone still running?) - skipped"
  fi
  echo "  -> $dir"
}

echo "syncing from $SRC"

# --- back up whatever is installed right now ---------------------------------
# Rolling back a bad build means copying these back, so keep the previous
# generation with a timestamp. Never overwritten: one folder per install run.
BACKUP_ROOT="D:/errasynth-archive/installed-backups"
STAMP="$(date +%Y%m%d-%H%M%S)"
BACKUP_DIR="$BACKUP_ROOT/$STAMP"
mkdir -p "$BACKUP_DIR"
backed_up=0
backup() { # src -> keeps filename, flattened with a dir tag
  local src="$1" tag="$2"
  [ -f "$src" ] || return 0
  cp -f "$src" "$BACKUP_DIR/${tag}_$(basename "$src")" && backed_up=$((backed_up+1))
}
for d in "${FLAT_DIRS[@]}"; do
  tag=$(echo "$d" | sed 's#^[A-Za-z]:/##; s#/#_#g')
  backup "$d/ErraSynth.vst3" "$tag"
  backup "$d/ErraSynth.dll"  "$tag"
  backup "$d/ErraSynth.exe"  "$tag"
done
backup "$BUNDLE_DIR/ErraSynth.vst3" "appdata-vst3bundle"
backup "$(dirname "$BUNDLE_DIR")/Resources/moduleinfo.json" "appdata-vst3bundle"
if [ "$backed_up" -gt 0 ]; then
  echo "  backup -> $BACKUP_DIR  ($backed_up files; rollback = copy back by name)"
else
  echo "  backup -> (nothing installed yet, skipped)"
fi

for d in "${FLAT_DIRS[@]}"; do copy_flat "$d"; done
mkdir -p "$BUNDLE_DIR"
cp -f "$VST3_SRC" "$BUNDLE_DIR/ErraSynth.vst3"
# The descriptor goes one level up, beside x86_64-win, where the VST3 bundle
# spec puts it - not into the binary folder with the .vst3.
BUNDLE_RES_DIR="$(dirname "$BUNDLE_DIR")/Resources"
mkdir -p "$BUNDLE_RES_DIR"
cp -f "$MODULEINFO_SRC" "$BUNDLE_RES_DIR/moduleinfo.json"
echo "  -> $BUNDLE_DIR (VST3 bundle)"
echo "  -> $BUNDLE_RES_DIR/moduleinfo.json (bundle descriptor)"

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
  check "$VST3_SRC" "$d/ErraSynth.vst3"
  check "$VST2_SRC" "$d/ErraSynth.dll"
  [ -f "$d/ErraSynth.exe" ] && check "$EXE_SRC" "$d/ErraSynth.exe"
done
check "$VST3_SRC" "$BUNDLE_DIR/ErraSynth.vst3"
check "$MODULEINFO_SRC" "$BUNDLE_RES_DIR/moduleinfo.json"

echo
if [ "$fail" -eq 0 ]; then echo "all destinations match the build output"; else echo "MISMATCH - see FAIL lines above"; fi
exit "$fail"

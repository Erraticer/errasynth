#!/usr/bin/env bash
# Sync fresh ErraSynth build artefacts to every install location.
#
# Run after `ninja` in C:/osb. Copies VST3 / VST2 / Standalone and verifies
# each destination is byte-identical to the build output via md5.
#
# Usage:
#   bash sync-build.sh                 install (refuses if another line owns the slot)
#   bash sync-build.sh --who           report who owns the slot; install nothing
#   bash sync-build.sh --help          this text
#
# Env:
#   ERRA_BUILD_TREE            build tree to copy from    (default C:/osb)
#   ERRA_SOURCE_TREE           source tree of this line   (default: this script's folder)
#   ERRA_LINE                  line name override         (default: current branch)
#   ERRA_INSTALL_SLOT          own slot name              (default: the shared slot)
#   ERRA_OVERWRITE_FOREIGN=1   allow taking a slot held by another line
#
# ---------------------------------------------------------------------------
# WHY THE OWNERSHIP CHECK EXISTS  (added 2026-10-02)
#
# Five worktrees (main + four ws/* lines) share one .git but not their build
# outputs. They did share one *install slot* - D:/errasynth plus the AppData
# VST3 bundle - and nothing recorded who had put what there. So any line's
# sync silently replaced another line's install, and the md5 verify below still
# printed "all destinations match", because it only ever re-checks the
# destinations it just wrote itself. On 2026-10-02 that cost the Muse line
# (ws/agent-preset) its installed build, which survived only because the backup
# folder below happens to keep the previous generation.
#
# Three things now hold:
#   1. a successful install writes INSTALLED.json into the slot, naming the
#      line, branch, HEAD, source tree and build tree that produced it
#   2. a sync refuses to overwrite a slot held by ANOTHER line; the refusal
#      names the holder and both ways forward
#   3. a slot with no manifest (filled before this existed) is fingerprinted
#      against every build tree the worktree list knows about, so its occupant
#      is named rather than guessed
#
# ERRA_INSTALL_SLOT=<name> moves a line into its own slot - D:/errasynth-<name>
# and ErraSynth-<name>.vst3 - which lets two lines stay installed at once
# instead of taking turns.
# ---------------------------------------------------------------------------
#
# NOTE: the Standalone exe cannot be overwritten while it is running.
#       Close ErraSynth first, or that one file is skipped with a warning.

set -u

# VST3 installs into the per-user shared bundle folder, which is where hosts scan
# on Windows. Written as $LOCALAPPDATA rather than one machine's home directory so
# the script is not tied to whoever ran it; the expansion turns the back-slash form
# Windows exports into the forward-slash form the comparisons below use.
LOCAL_APP_DATA="${LOCALAPPDATA//\\//}"

usage() {
  sed -n '2,17p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

# --- identity of the line doing the installing ------------------------------
# The script lives at the root of its worktree, so its own location normally
# answers "which line am I" without being told.
SOURCE_TREE="${ERRA_SOURCE_TREE:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)}"
LINE_BRANCH="$(git -C "$SOURCE_TREE" rev-parse --abbrev-ref HEAD 2>/dev/null || echo '(unknown)')"
LINE_NAME="${ERRA_LINE:-$LINE_BRANCH}"
LINE_HEAD="$(git -C "$SOURCE_TREE" rev-parse --short HEAD 2>/dev/null || echo '(unknown)')"
LINE_DIRTY=false
[ -n "$(git -C "$SOURCE_TREE" status --porcelain 2>/dev/null)" ] && LINE_DIRTY=true

# --- the slot ---------------------------------------------------------------
# Default: the shared slot every line used to fight over. ERRA_INSTALL_SLOT
# gives a line a slot of its own; the bundle name carries the tag too, so a
# host sees ErraSynth and ErraSynth-<tag> as two plugins rather than one that
# keeps changing shape.
SLOT="${ERRA_INSTALL_SLOT:-}"
if [ -n "$SLOT" ] && ! printf '%s' "$SLOT" | grep -Eq '^[A-Za-z0-9_-]+$'; then
  echo "ERROR: ERRA_INSTALL_SLOT must be [A-Za-z0-9_-]+ (got '$SLOT')" >&2
  exit 2
fi
if [ -z "$SLOT" ]; then
  SLOT_LABEL="shared"
  # NOTE 2026-10-01: "D:/Plugins/Erraticer/ErraSynth" was a byte-identical
  # duplicate of this folder, so FL listed the plugin twice (ErraSynth +
  # ErraSynth_2). It has been removed; do not add it back.
  FLAT_DIRS=( "D:/errasynth" )
  BUNDLE_DIR="$LOCAL_APP_DATA/Programs/Common/VST3/ErraSynth.vst3/Contents/x86_64-win"
else
  SLOT_LABEL="$SLOT"
  FLAT_DIRS=( "D:/errasynth-$SLOT" )
  BUNDLE_DIR="$LOCAL_APP_DATA/Programs/Common/VST3/ErraSynth-$SLOT.vst3/Contents/x86_64-win"
fi
MANIFEST="${FLAT_DIRS[0]}/INSTALLED.json"

# --- who owns this slot right now -------------------------------------------
# The manifest is the answer when it exists. When it does not, the slot was
# filled before 2026-10-02 and there is no record - so identify the occupant by
# content: md5 the installed binary against the artefact of every build tree
# the worktree list knows about. Slower than reading a file and worth it, since
# getting this wrong is exactly the bug the check exists to prevent.
installed_line() {
  [ -f "$MANIFEST" ] || return 0
  sed -n 's/.*"line"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$MANIFEST" | head -1
}

build_tree_for() { # branch -> the per-line build tree convention
  if [ "$1" = "main" ]; then printf 'C:/osb'
  else printf 'D:/osb-%s' "$(printf '%s' "$1" | sed 's#/#_#g')"; fi
}

fingerprint_slot() { # installed-binary -> "branch|build tree", or nothing
  local installed="$1"
  [ -f "$installed" ] || return 0
  local want; want="$(md5sum "$installed" | cut -d' ' -f1)"
  local src branch bt cand
  git -C "$SOURCE_TREE" worktree list --porcelain 2>/dev/null | awk '
      /^worktree / { p = substr($0, 10) }
      /^branch /   { b = substr($0, 8); sub("^refs/heads/", "", b); print p "|" b }
    ' | while IFS='|' read -r src branch; do
    [ -n "$branch" ] || continue
    bt="$(build_tree_for "$branch")"
    cand="$bt/ErraSynth_artefacts/Release/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3"
    [ -f "$cand" ] || continue
    if [ "$(md5sum "$cand" | cut -d' ' -f1)" = "$want" ]; then
      printf '%s|%s' "$branch" "$bt"; return
    fi
  done
}

report_who() {
  echo "slot      : $SLOT_LABEL"
  echo "flat dirs : ${FLAT_DIRS[*]}"
  echo "bundle    : $(dirname "$BUNDLE_DIR")"
  local line fp installed
  installed="${FLAT_DIRS[0]}/ErraSynth.vst3"
  line="$(installed_line)"
  if [ -n "$line" ]; then
    echo "occupant  : $line   (from INSTALLED.json)"
    sed 's/^/            /' "$MANIFEST"
  else
    fp="$(fingerprint_slot "$installed")"
    if [ -n "$fp" ]; then
      echo "occupant  : ${fp%%|*}   (fingerprinted, no INSTALLED.json)"
      echo "            build tree ${fp##*|}"
    elif [ -f "$installed" ]; then
      echo "occupant  : UNKNOWN - installed binary matches no known build tree"
    else
      echo "occupant  : (slot empty)"
    fi
  fi
  echo
  echo "this line : $LINE_NAME  ($LINE_BRANCH @ $LINE_HEAD$([ "$LINE_DIRTY" = true ] && echo ' + uncommitted'))"
  echo "source    : $SOURCE_TREE"
  echo "build tree: ${ERRA_BUILD_TREE:-C:/osb}"

  # Protection only works where this script version has landed. A line still
  # running the old sync-build.sh will overwrite any slot without asking, so
  # the rollout state is worth printing next to the occupant.
  echo
  echo "ownership check, per line:"
  git -C "$SOURCE_TREE" worktree list --porcelain 2>/dev/null | awk '
      /^worktree / { p = substr($0, 10) }
      /^branch /   { b = substr($0, 8); sub("^refs/heads/", "", b); print p "\t" b }
    ' | while IFS="$(printf '\t')" read -r src branch; do
    f="$src/sync-build.sh"
    if [ ! -f "$f" ]; then
      st="(no sync-build.sh)"
    elif grep -q 'ERRA_OVERWRITE_FOREIGN' "$f" 2>/dev/null; then
      st="yes"
    else
      st="NO - still overwrites any slot"
    fi
    printf '  %-16s %s\n' "$branch" "$st"
  done
}

case "${1:-}" in
  --help|-h) usage; exit 0 ;;
  --who)     report_who; exit 0 ;;
  "")        ;;
  *)         echo "ERROR: unknown argument '$1' (try --help)" >&2; exit 2 ;;
esac

# --- build outputs ----------------------------------------------------------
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
INDEX_SRC="${VST3_SRC%/*}/ErraPresetIndex.exe"
# Destination 3 is the standard VST3 bundle form.

# ---- factory modules -------------------------------------------------------
#  What this build ships, as files *beside* the binary rather than compiled in
#  (faust/README.md has the reasoning).  They come from the source tree, not the
#  build tree: faust/build.mjs makes them, ninja knows nothing about them.
#
#  Every installed format needs its own copy.  The plugin locates them by asking
#  the OS which file it was loaded from, and the standalone exe, the VST2 dll
#  and the VST3 bundle are three different answers - so three Modules folders.
MODULES_SRC="$SOURCE_TREE/faust/out"
#  One folder per module, and the whole folder is what ships:
#
#      out/color_motion/color_motion.wasm + color_motion.json + color_motion.png
#
#  Nothing here enumerates file types any more.  It used to - a list of
#  extensions read by the backup, the clear and the copy, written on 2026-10-07
#  because .png artwork was being left behind and modules arrived without a
#  face.  Copying the folder retires that whole class of bug instead of fixing
#  one instance of it: the next sidecar type needs no change in this file.
#
#  The layout is a contract with the host (Source/ui/UserModulesPage.h scans one
#  level of folders, and a folder is a module only if it holds a wasm of its own
#  name), so a module installed here is a module the host will find.

for f in "$VST3_SRC" "$MODULEINFO_SRC" "$VST2_SRC" "$EXE_SRC" "$INDEX_SRC"; do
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

# Factory modules are not a build artefact - ninja never sees them - so a missing
# folder means "not built yet", not "something is broken".  Warn and install
# without them rather than refusing the whole sync: everything else is fine, and
# a build with no factory modules is a valid build.
MODULES_AVAILABLE=0
if ls -d "$MODULES_SRC"/*/ >/dev/null 2>&1; then
  MODULES_AVAILABLE=1
else
  echo "WARN: no factory modules in $MODULES_SRC - installing without them." >&2
  echo "      build them first:  cd faust && node build.mjs" >&2
fi

# --- ownership gate ---------------------------------------------------------
# Before anything is written. A slot is "foreign" when the occupant is a
# different line than the one asking to install.
OCCUPANT="$(installed_line)"
OCCUPANT_SRC="INSTALLED.json"
if [ -z "$OCCUPANT" ]; then
  FP="$(fingerprint_slot "${FLAT_DIRS[0]}/ErraSynth.vst3")"
  OCCUPANT="${FP%%|*}"
  [ -n "$FP" ] && OCCUPANT_SRC="fingerprint of the installed binary"
fi

FOREIGN=false
[ -n "$OCCUPANT" ] && [ "$OCCUPANT" != "$LINE_NAME" ] && FOREIGN=true

if [ "$FOREIGN" = true ] && [ "${ERRA_OVERWRITE_FOREIGN:-0}" != "1" ]; then
  echo "REFUSING TO OVERWRITE: slot '$SLOT_LABEL' is held by another line."
  echo
  echo "  held by    : $OCCUPANT        (identified by $OCCUPANT_SRC)"
  echo "  this line  : $LINE_NAME  ($LINE_BRANCH @ $LINE_HEAD)"
  echo "  slot       : ${FLAT_DIRS[0]}  +  $(dirname "$BUNDLE_DIR")"
  echo
  echo "  This is the check that exists because main's sync wiped the Muse"
  echo "  line's install on 2026-10-02 (see the header comment). Nothing has"
  echo "  been written. Two ways forward:"
  echo
  echo "  a) take the slot on purpose, e.g. to look at $LINE_NAME in a host -"
  echo "       ERRA_OVERWRITE_FOREIGN=1 bash sync-build.sh"
  echo "     (the current occupant is backed up first, as always)"
  echo
  echo "  b) stop sharing the slot, so both lines stay installed at once -"
  echo "       ERRA_INSTALL_SLOT=$LINE_NAME bash sync-build.sh"
  echo "     which installs to D:/errasynth-$LINE_NAME and shows up in a host as"
  echo "     a second plugin, ErraSynth-$LINE_NAME, next to the existing one."
  echo
  echo "  Run 'bash sync-build.sh --who' at any time to see the occupant."
  exit 3
fi
if [ "$FOREIGN" = true ]; then
  echo "taking slot '$SLOT_LABEL' from $OCCUPANT (ERRA_OVERWRITE_FOREIGN=1)"
fi

echo "syncing from $SRC"
echo "  line: $LINE_NAME  ($LINE_BRANCH @ $LINE_HEAD$([ "$LINE_DIRTY" = true ] && echo ' + uncommitted'))"

# --- back up whatever is installed right now ---------------------------------
# Rolling back a bad build means copying these back, so keep the previous
# generation with a timestamp. Never overwritten: one folder per install run.
# The manifest is backed up too, so a rollback also restores the record of who
# owned the slot.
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
# Factory modules are a tree of folders, so the file-level helper above cannot
# see them.  Copied folder by folder, which keeps a module's .wasm, .json and
# .png together in the backup exactly as they were installed.
backup_modules() { # dir + tag -> the dated backup keeps the folder as <tag>_Modules
  local dir="$1" tag="$2" m
  [ -d "$dir/Modules" ] || return 0
  mkdir -p "$BACKUP_DIR/${tag}_Modules"
  for m in "$dir/Modules"/*/; do
    [ -d "$m" ] || continue
    cp -r "$m" "$BACKUP_DIR/${tag}_Modules/"
  done
  # The flat generation that predates the folders, if this install still has it.
  cp -f "$dir/Modules/"*.wasm "$dir/Modules/"*.json "$dir/Modules/"*.png \
        "$BACKUP_DIR/${tag}_Modules/" 2>/dev/null || true
  backed_up=$((backed_up+1))
}
copy_flat() {
  local dir="$1"
  mkdir -p "$dir"
  cp -f "$VST3_SRC" "$dir/ErraSynth.vst3"
  cp -f "$INDEX_SRC" "$dir/ErraPresetIndex.exe"
  cp -f "$VST2_SRC" "$dir/ErraSynth.dll"
  if cp -f "$EXE_SRC" "$dir/ErraSynth.exe" 2>/dev/null; then
    :
  else
    echo "  WARN: $dir/ErraSynth.exe is locked (Standalone still running?) - skipped"
  fi
  echo "  -> $dir"
}

# Factory modules are a tree of folders, so the destination is built the same
# way: every folder that looks like a module is removed, then every module in
# the source is copied in whole.
#
# Two things are deliberately narrow.  The previous generation is cleared by the
# same rule the host uses (a folder holding a wasm of its own name), so a folder
# someone else put in there - notes, a scratch copy - is left alone rather than
# deleted as collateral.  And the flat files of the generation before the folders
# are removed explicitly, because otherwise they would stay loadable forever and
# a user would see each module twice.
install_modules() { # destination folder
  local dir="$1" m n
  mkdir -p "$dir"

  for m in "$dir"/*/; do
    [ -d "$m" ] || continue
    n=$(basename "$m")
    [ -f "$m$n.wasm" ] || continue          # not a module by the host's rule
    rm -rf "$m"
  done
  rm -f "$dir"/*.wasm "$dir"/*.json "$dir"/*.png

  for m in "$MODULES_SRC"/*/; do
    [ -d "$m" ] || continue
    cp -r "$m" "$dir"/
  done

  echo "  -> $dir ($(ls -d "$dir"/*/ 2>/dev/null | wc -l | tr -d ' ') factory modules)"
}

for d in "${FLAT_DIRS[@]}"; do
  tag=$(echo "$d" | sed 's#^[A-Za-z]:/##; s#/#_#g')
  backup "$d/ErraSynth.vst3" "$tag"
  backup "$d/ErraSynth.dll"  "$tag"
  backup "$d/ErraSynth.exe"  "$tag"
  backup "$d/ErraPresetIndex.exe" "$tag"
  backup "$d/INSTALLED.json" "$tag"
  backup_modules "$d" "$tag"
done
# The bundle tag carries the slot: backups from two slots live in one archive
# folder, and a bare "appdata-vst3bundle" would not say which one it came from.
BUNDLE_TAG="appdata-vst3bundle"
[ -n "$SLOT" ] && BUNDLE_TAG="appdata-vst3bundle-$SLOT"
backup "$BUNDLE_DIR/ErraSynth.vst3" "$BUNDLE_TAG"
backup "$BUNDLE_DIR/ErraPresetIndex.exe" "$BUNDLE_TAG"
backup "$(dirname "$BUNDLE_DIR")/Resources/moduleinfo.json" "$BUNDLE_TAG"
backup_modules "$BUNDLE_DIR" "$BUNDLE_TAG"
if [ "$backed_up" -gt 0 ]; then
  echo "  backup -> $BACKUP_DIR  ($backed_up files; rollback = copy back by name)"
else
  # Nothing was installed, so the folder the backup would have used is empty.
  # Remove it rather than leave a dated stub that says nothing.
  rmdir "$BACKUP_DIR" 2>/dev/null || true
  echo "  backup -> (nothing installed yet, skipped)"
fi

for d in "${FLAT_DIRS[@]}"; do copy_flat "$d"; done
mkdir -p "$BUNDLE_DIR"
cp -f "$VST3_SRC" "$BUNDLE_DIR/ErraSynth.vst3"
cp -f "$INDEX_SRC" "$BUNDLE_DIR/ErraPresetIndex.exe"
# The descriptor goes one level up, beside x86_64-win, where the VST3 bundle
# spec puts it - not into the binary folder with the .vst3.
BUNDLE_RES_DIR="$(dirname "$BUNDLE_DIR")/Resources"
mkdir -p "$BUNDLE_RES_DIR"
cp -f "$MODULEINFO_SRC" "$BUNDLE_RES_DIR/moduleinfo.json"
echo "  -> $BUNDLE_DIR (VST3 bundle)"
echo "  -> $BUNDLE_RES_DIR/moduleinfo.json (bundle descriptor)"

# Factory modules, one folder per installed format (see MODULES_SRC above).
if [ "$MODULES_AVAILABLE" = 1 ]; then
  for d in "${FLAT_DIRS[@]}"; do install_modules "$d/Modules"; done
  install_modules "$BUNDLE_DIR/Modules"
fi

# --- record the new occupant -------------------------------------------------
# Written last, after the copy, so a failed install never claims the slot. This
# is the file the next line's sync reads instead of guessing.
{
  printf '{\n'
  printf '  "line": "%s",\n'         "$LINE_NAME"
  printf '  "branch": "%s",\n'       "$LINE_BRANCH"
  printf '  "head": "%s",\n'         "$LINE_HEAD"
  printf '  "dirty": %s,\n'          "$LINE_DIRTY"
  printf '  "slot": "%s",\n'         "$SLOT_LABEL"
  printf '  "source_tree": "%s",\n'  "$SOURCE_TREE"
  printf '  "build_tree": "%s",\n'   "${ERRA_BUILD_TREE:-C:/osb}"
  printf '  "vst3_md5": "%s",\n'     "$(md5sum "$VST3_SRC" | cut -d' ' -f1)"
  # How many factory modules this install carries - the number a bug report
  # about "the modules tab is empty" needs first.  One per folder, which is the
  # same thing the host counts when it lists them.
  printf '  "factory_modules": %s,\n' "$(ls -d "$MODULES_SRC"/*/ 2>/dev/null | wc -l | tr -d ' ')"
  # Who held the slot before this run, if anyone. Lets a later reader see that
  # an install displaced another line rather than being the first one in.
  if [ -n "$OCCUPANT" ] && [ "$OCCUPANT" != "$LINE_NAME" ]; then
    printf '  "took_over_from": "%s",\n' "$OCCUPANT"
  else
    printf '  "took_over_from": null,\n'
  fi
  printf '  "installed_at": "%s"\n'  "$(date +%Y-%m-%dT%H:%M:%S%z)"
  printf '}\n'
} > "$MANIFEST"
echo "  -> $MANIFEST (slot owner: $LINE_NAME)"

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
  check "$INDEX_SRC" "$d/ErraPresetIndex.exe"
  check "$VST2_SRC" "$d/ErraSynth.dll"
  [ -f "$d/ErraSynth.exe" ] && check "$EXE_SRC" "$d/ErraSynth.exe"
done
check "$VST3_SRC" "$BUNDLE_DIR/ErraSynth.vst3"
check "$INDEX_SRC" "$BUNDLE_DIR/ErraPresetIndex.exe"
check "$MODULEINFO_SRC" "$BUNDLE_RES_DIR/moduleinfo.json"
if [ "$MODULES_AVAILABLE" = 1 ]; then
  # Read the layout the copy read: every file under every module folder, named
  # by its folder and its own name - not a list of extensions.  A file that
  # installs but goes unchecked here is precisely the one that goes missing
  # silently, which is what the artwork did the first time round.
  for d in "${FLAT_DIRS[@]}"; do
    for m in "$MODULES_SRC"/*/*; do
      [ -f "$m" ] || continue
      check "$m" "$d/Modules/$(basename "$(dirname "$m")")/$(basename "$m")"
    done
  done
  for m in "$MODULES_SRC"/*/*; do
    [ -f "$m" ] || continue
    check "$m" "$BUNDLE_DIR/Modules/$(basename "$(dirname "$m")")/$(basename "$m")"
  done
fi

echo
if [ "$fail" -eq 0 ]; then
  echo "all destinations match the build output"
  echo "slot '$SLOT_LABEL' now holds: $LINE_NAME ($LINE_BRANCH @ $LINE_HEAD)"
else
  echo "MISMATCH - see FAIL lines above"
fi
exit "$fail"

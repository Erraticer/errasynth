#!/usr/bin/env bash
# Put this line's plugin binaries where the hosts actually load them from.
#
# Why this exists instead of "just run sync-build.sh":
#
#   sync-build.sh installs every format and refuses to run unless all of them
#   exist *and* it is installing into a slot it owns. During UI work the thing
#   that needs to land is one or two files, in two directories, right now - and
#   a build that stops on "missing artefact: VST/ErraSynth.dll" is a build that
#   never reaches the DAW. This script installs what exists and says what it
#   skipped.
#
# What "the hosts actually load" means, measured on this machine (2026-10-17):
#
#   FL Studio scans  C:/Users/weixi/AppData/Local/Programs/Common/VST3
#                    -> ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3
#   and also has       D:/errasynth on its VST folders, which holds a flat copy
#                    -> if those two disagree, which one a project loads
#                       depends on the project, not on the build.
#   So both are written, every time. A build that only reaches one of them is
#   the "I rebuilt but the plugin looks old" bug.
#
#   ⚠ And a project may be running the VST2 dll, not the VST3 at all. That is
#   exactly what happened here: the VST3 was installed and reinstalled while FL
#   kept drawing an eighteen-dial compressor, because the open project had
#   D:/errasynth/ErraSynth.dll loaded (Get-Process FL64 | %{ $_.Modules }).
#   Both formats are therefore installed whenever both exist - a UI change that
#   only reaches one of them is invisible in half the projects on the machine.
#
#   VST2 needs third_party/vst2sdk/pluginterfaces, which is gitignored and so
#   is NOT copied into a new worktree. Copy it from the master worktree once:
#     cp -r <master>/third_party/vst2sdk/pluginterfaces third_party/vst2sdk/
#   and reconfigure (the format list is decided at configure time).
#
# Usage:
#   bash scripts/install-vst.sh            # build must already exist
#   bash scripts/install-vst.sh --who      # report what is installed, copy nothing
#   ERRA_BUILD_TREE=D:/osb-ws_fx-ui bash scripts/install-vst.sh
#
# Ownership: a successful run writes INSTALLED.json into D:/errasynth naming the
# line that put it there, exactly like sync-build.sh. The shared slot is taken
# over silently from `main` (that is the normal case - main is what everybody
# runs), but a *different ws/* line holding it is refused unless
# ERRA_OVERWRITE_FOREIGN=1, because that is how the Muse line lost its install
# on 2026-10-02.
#
# The previous generation is always copied to
#   D:/errasynth-archive/installed-backups/<stamp>/
# before anything is overwritten. Rollback = copy the files back by name.
#
# NOTE (measured 2026-10-17): the copy succeeds even while FL Studio has the
#       dll mapped - Windows let the .dll be replaced under a running host, and
#       the md5 check confirmed it - but the *running instance keeps the old
#       code in memory*. Replacing the file is therefore not the end of the
#       job: the plugin has to be re-instantiated (close the project or restart
#       FL). If a host ever does refuse the write, the script names the locked
#       file.

set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BRANCH="$(git -C "$REPO" rev-parse --abbrev-ref HEAD 2>/dev/null || echo '(unknown)')"
HEAD_SHA="$(git -C "$REPO" rev-parse --short HEAD 2>/dev/null || echo '(unknown)')"
DIRTY=false
[ -n "$(git -C "$REPO" status --porcelain 2>/dev/null)" ] && DIRTY=true

# Build tree: the same convention build-line.ps1 uses (main -> C:/osb,
# ws/x -> D:/osb-ws_x), overridable so a one-off tree can be installed.
if [ -n "${ERRA_BUILD_TREE:-}" ]; then
  BUILD_TREE="$ERRA_BUILD_TREE"
elif [ "$BRANCH" = "main" ]; then
  BUILD_TREE="C:/osb"
else
  BUILD_TREE="D:/osb-$(printf '%s' "$BRANCH" | sed 's#/#_#g')"
fi

REL="$BUILD_TREE/ErraSynth_artefacts/Release"
VST3_SRC="$REL/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3"
INFO_SRC="$REL/VST3/ErraSynth.vst3/Contents/Resources/moduleinfo.json"
EXE_SRC="$REL/Standalone/ErraSynth.exe"
VST2_SRC="$REL/VST/ErraSynth.dll"

# --- which slot --------------------------------------------------------------
#  The shared slot (D:/errasynth + .../Common/VST3/ErraSynth.vst3) is what every
#  line installs into, which means main and this line overwrite each other on
#  every build. Measured 2026-10-17: this line installed at 15:25:07 and main
#  installed over it at 15:26:57, so a host started at 15:30 opened main's code
#  no matter what had just been built here.
#
#  ERRA_INSTALL_SLOT gives the line its own pair of files - D:/errasynth-<slot>,
#  .../VST3/ErraSynth-<slot>.vst3 and ErraSynth-<slot>.dll - so both stay
#  installed and a host lists them as two plugins. Nothing of main's is touched.
SLOT="${ERRA_INSTALL_SLOT:-}"
if [ -n "$SLOT" ] && ! printf '%s' "$SLOT" | grep -Eq '^[A-Za-z0-9_-]+$'; then
  echo "ERROR: ERRA_INSTALL_SLOT must be [A-Za-z0-9_-]+ (got '$SLOT')" >&2
  exit 2
fi

# What the host sees. The name carries the slot, because a host that lists two
# plugins with one name is a host where the wrong one gets loaded half the time.
if [ -z "$SLOT" ]; then
  SLOT_LABEL="shared"
  PLUGIN_NAME="ErraSynth"
  FLAT_DIR="D:/errasynth"
else
  SLOT_LABEL="$SLOT"
  PLUGIN_NAME="ErraSynth-$SLOT"
  FLAT_DIR="D:/errasynth-$SLOT"
fi
BUNDLE_DIR="C:/Users/weixi/AppData/Local/Programs/Common/VST3/$PLUGIN_NAME.vst3/Contents/x86_64-win"
BUNDLE_RES="$(dirname "$BUNDLE_DIR")/Resources"
MANIFEST="$FLAT_DIR/INSTALLED.json"
MODULES_SRC="$REPO/faust/out"

occupant() {
  [ -f "$MANIFEST" ] || return 0
  sed -n 's/.*"line"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$MANIFEST" | head -1
}

if [ "${1:-}" = "--who" ] || [ "${1:-}" = "--help" ] || [ "${1:-}" = "-h" ]; then
  echo "this line : $BRANCH @ $HEAD_SHA$([ "$DIRTY" = true ] && echo ' + uncommitted')"
  echo "build tree: $BUILD_TREE"
  echo "plugin    : $PLUGIN_NAME   (slot: $SLOT_LABEL)"
  echo "installed : $(occupant || echo '(none)')"
  [ -f "$MANIFEST" ] && sed 's/^/            /' "$MANIFEST"
  echo "host dirs : $FLAT_DIR  +  $(dirname "$BUNDLE_DIR")"
  exit 0
fi

[ -f "$VST3_SRC" ] || { echo "ERROR: no VST3 in $VST3_SRC" >&2
  echo "       build it: powershell -File scripts/build-line.ps1 -Target ErraSynth_VST3" >&2; exit 1; }

OCC="$(occupant)"
case "$OCC" in
  ""|"main"|"$BRANCH") ;;
  *)
    if [ "${ERRA_OVERWRITE_FOREIGN:-0}" != "1" ]; then
      echo "REFUSING: the shared slot is held by '$OCC', this line is '$BRANCH'."
      echo "  $MANIFEST names it. Take it on purpose with"
      echo "    ERRA_OVERWRITE_FOREIGN=1 bash scripts/install-vst.sh"
      exit 3
    fi
    echo "taking the slot from '$OCC' (ERRA_OVERWRITE_FOREIGN=1)"
    ;;
esac

# --- backup the generation being replaced -----------------------------------
STAMP="$(date +%Y%m%d-%H%M%S)"
BACKUP="D:/errasynth-archive/installed-backups/$STAMP"
mkdir -p "$BACKUP"
n=0
for f in "$FLAT_DIR/$PLUGIN_NAME.vst3" "$FLAT_DIR/$PLUGIN_NAME.dll" \
         "$FLAT_DIR/$PLUGIN_NAME.exe" "$MANIFEST" \
         "$BUNDLE_DIR/$PLUGIN_NAME.vst3" "$BUNDLE_RES/moduleinfo.json"; do
  [ -f "$f" ] || continue
  cp -f "$f" "$BACKUP/$(echo "${f#*/}" | tr '/' '_')" 2>/dev/null && n=$((n+1))
done
echo "backup -> $BACKUP ($n files)"

# --- copy -------------------------------------------------------------------
fail=0
put() { # src dst label
  if cp -f "$1" "$2" 2>/dev/null; then
    printf '  %-28s -> %s\n' "$3" "$2"
  else
    printf '  %-28s LOCKED (%s)\n' "$3" "$2"
    fail=1
  fi
}

mkdir -p "$BUNDLE_DIR" "$BUNDLE_RES" "$FLAT_DIR"
put "$VST3_SRC" "$BUNDLE_DIR/$PLUGIN_NAME.vst3"          "VST3 (host bundle)"
[ -f "$INFO_SRC" ] && put "$INFO_SRC" "$BUNDLE_RES/moduleinfo.json" "moduleinfo.json"
put "$VST3_SRC" "$FLAT_DIR/$PLUGIN_NAME.vst3"            "VST3 (flat copy)"
[ -f "$VST2_SRC" ] && put "$VST2_SRC" "$FLAT_DIR/$PLUGIN_NAME.dll" "VST2"
[ -f "$EXE_SRC" ]  && put "$EXE_SRC"  "$FLAT_DIR/$PLUGIN_NAME.exe" "Standalone"

# Factory modules, one folder each, only when this line has built them. The
# previous generation is cleared by the host's own rule (a folder holding a wasm
# of its own name), so anything else in there is left alone.
if ls -d "$MODULES_SRC"/*/ >/dev/null 2>&1; then
  for dest in "$FLAT_DIR/Modules" "$BUNDLE_DIR/Modules"; do
    mkdir -p "$dest"
    for m in "$dest"/*/; do
      [ -d "$m" ] || continue
      [ -f "$m$(basename "$m").wasm" ] && rm -rf "$m"
    done
    for m in "$MODULES_SRC"/*/; do cp -r "$m" "$dest/"; done
    printf '  %-28s -> %s (%s modules)\n' "factory modules" "$dest" \
           "$(ls -d "$dest"/*/ 2>/dev/null | wc -l | tr -d ' ')"
  done
fi

# --- shadow check: a stale copy in the user folder wins over everything above -
# The plugin resolves a module name **user folder first**
# (erraSynthModulesDir() is tried before erraSynthFactoryModulesDir()), so a copy
# of a factory module sitting in Documents/ErraSynth/Modules silently shadows the
# one just installed.  That is not hypothetical: on 2026-11-17 the DuckShape card
# kept drawing the previous generation through a full rebuild + install, because
# the user folder still held a two-hour-old duck_shape.  The install said OK and
# was telling the truth about the files it wrote - the problem was a file it did
# not write.
#
# Overwriting somebody's user folder by default is not this script's call, so the
# default is a loud warning; ERRA_SYNC_USER_MODULES=1 makes it do the copy (the
# old files go into the same per-install backup folder).
USER_MODULES="${ERRA_SYNTH_CONTENT_DIR:-${USERPROFILE:-$HOME}/Documents/ErraSynth}/Modules"
if [ -d "$USER_MODULES" ]; then
  for m in "$MODULES_SRC"/*/; do
    name="$(basename "$m")"
    [ -f "$USER_MODULES/$name/$name.wasm" ] || continue
    #  ★ 比较**整个模块目录**，不是只有 .wasm。
    #    2026-11-21 踩到：这一轮只改了侧车（`duck_shape.ui.json` 加 `reads`），
    #    wasm 一个字节没变 ⇒ 只比 wasm 就判定"一样"，用户目录里那份旧侧车
    #    继续生效，卡片底部那根读数条照样在那儿。装出来的和想让用户看到的是
    #    两回事，而脚本一路 OK。
    stale=0
    for f in "$m"*; do
      base="$(basename "$f")"
      if ! cmp -s "$f" "$USER_MODULES/$name/$base"; then
        stale=1
        break
      fi
    done
    [ "$stale" -eq 0 ] && continue
    if [ "${ERRA_SYNC_USER_MODULES:-0}" = "1" ] && [ -d "$BACKUP" ]; then
      mkdir -p "$BACKUP/shadow-$name"
      cp -f "$USER_MODULES/$name/"* "$BACKUP/shadow-$name/" 2>/dev/null
      cp -f "$m"* "$USER_MODULES/$name/"
      echo "  user copy of $name was stale -> replaced (backup: $BACKUP/shadow-$name)"
    else
      echo "  WARNING: $name is shadowed by a stale copy in the user folder"
      echo "           $USER_MODULES/$name"
      echo "           the plugin resolves user-first, so the OLD one loads. Either delete"
      echo "           that folder or re-run with ERRA_SYNC_USER_MODULES=1."
    fi
  done
fi

[ "$fail" -ne 0 ] && { echo; echo "Incomplete: a host has the plugin loaded. Close it and re-run." >&2; exit 4; }

# --- record the occupant ----------------------------------------------------
{
  printf '{\n'
  printf '  "line": "%s",\n'        "$BRANCH"
  printf '  "branch": "%s",\n'      "$BRANCH"
  printf '  "head": "%s",\n'        "$HEAD_SHA"
  printf '  "dirty": %s,\n'         "$DIRTY"
  printf '  "slot": "%s",\n'        "$SLOT_LABEL"
  printf '  "source_tree": "%s",\n' "$REPO"
  printf '  "build_tree": "%s",\n'  "$BUILD_TREE"
  printf '  "vst3_md5": "%s",\n'    "$(md5sum "$VST3_SRC" | cut -d' ' -f1)"
  printf '  "factory_modules": %s,\n' "$(ls -d "$MODULES_SRC"/*/ 2>/dev/null | wc -l | tr -d ' ')"
  printf '  "took_over_from": %s,\n' "$([ -n "$OCC" ] && [ "$OCC" != "$BRANCH" ] && printf '"%s"' "$OCC" || printf 'null')"
  printf '  "installed_at": "%s"\n' "$(date +%Y-%m-%dT%H:%M:%S%z)"
  printf '}\n'
} > "$MANIFEST"
echo "  -> $MANIFEST (slot holds: $BRANCH @ $HEAD_SHA)"

echo
echo "verify (build output vs both copies):"
#  Compared, not just printed. On 2026-10-17 this section printed three
#  different md5s for what was supposed to be one file, because main's install
#  ran between the copy and the check - a mismatch here means another process
#  owns the destination right now, and the plugin the host loads next is not
#  the one just built.
mismatch=0
check() {
  local want got
  want="$(md5sum "$1" | cut -d' ' -f1)"
  got="$(md5sum "$2" 2>/dev/null | cut -d' ' -f1)"
  if [ "$want" = "$got" ]; then
    printf '  OK   %s  %s\n' "${want:0:12}" "$2"
  else
    printf '  FAIL %s != %s  %s\n' "${want:0:12}" "${got:0:12}" "$2"
    mismatch=1
  fi
}
check "$VST3_SRC" "$BUNDLE_DIR/$PLUGIN_NAME.vst3"
check "$VST3_SRC" "$FLAT_DIR/$PLUGIN_NAME.vst3"
[ -f "$VST2_SRC" ] && check "$VST2_SRC" "$FLAT_DIR/$PLUGIN_NAME.dll"
if [ "$mismatch" -ne 0 ]; then
  echo
  echo "MISMATCH: something else is writing these files (another line installing"
  echo "into the same slot). Use a slot of this line's own:"
  echo "  ERRA_INSTALL_SLOT=$BRANCH bash scripts/install-vst.sh"
  exit 5
fi
echo
echo "Installed as '$PLUGIN_NAME' (slot: $SLOT_LABEL)."

# --- and once more into this line's own slot --------------------------------
#  A shared-slot install is what an already-open project loads, and it is also
#  what main overwrites on its next build - measured twice on 2026-10-17. So a
#  line that installs into the shared slot also drops a copy under its own name,
#  which nothing else writes. Two entries in the host, one of them always this
#  line's newest build.
if [ -z "$SLOT" ] && [ "$BRANCH" != "main" ]; then
  LINE_SLOT="$(printf '%s' "$BRANCH" | sed 's#^ws/##; s#[^A-Za-z0-9_-]#-#g')"
  echo
  echo "also installing this build as '$PLUGIN_NAME-$LINE_SLOT' (its own slot, cannot be overwritten)..."
  ERRA_INSTALL_SLOT="$LINE_SLOT" ERRA_BUILD_TREE="$BUILD_TREE" bash "$0" | sed 's/^/  /'
fi

echo
echo "A host that already has the plugin loaded keeps the old code until the"
echo "plugin is re-instantiated (FL Studio: close the project or restart)."

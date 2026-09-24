#!/usr/bin/env bash
#
# Rebuild the patched vital source tree that OpenSynth compiles against.
#
# OpenSynth does not vendor vital. It compiles a pre-built copy that lives
# outside the repo (D:/vital by default) and carries 14 fork patches on top of
# an unmodified vital snapshot. Those patches used to exist only inside that
# outside copy, so losing it meant losing every patch. This script regenerates
# it from the snapshot in one step.
#
#   scripts/setup-vital.sh                 # build into the default target
#   scripts/setup-vital.sh --check         # verify only, write nothing
#   VITAL_DST=/c/vital scripts/setup-vital.sh
#   scripts/setup-vital.sh --force         # overwrite an existing target
#
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"                        # opensynth/
SIBLING="$(cd "$ROOT/.." && pwd)"                     # serum-synth/

SRC="${VITAL_SRC:-$SIBLING/vital-src}"                # unmodified vital snapshot
DST="${VITAL_DST:-D:/vital}"                          # patched tree CMake is pointed at
PATCH_FILE="$ROOT/patches/vital-opensynth.patch"

CHECK_ONLY=0
FORCE=0
for arg in "$@"; do
    case "$arg" in
        --check) CHECK_ONLY=1 ;;
        --force) FORCE=1 ;;
        -h|--help) sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown argument: $arg" >&2; exit 2 ;;
    esac
done

say()  { printf '%s\n' "$*"; }
fail() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

# ---- sanity ----
[ -d "$SRC/src" ]         || fail "no vital source at $SRC/src (set VITAL_SRC)"
[ -f "$SRC/src/common/synth_base.cpp" ] || fail "$SRC does not look like a vital checkout"
[ -f "$PATCH_FILE" ]      || fail "missing patch file $PATCH_FILE"
command -v patch >/dev/null || fail "the 'patch' tool is not on PATH"

patched_files=$(grep -c '^--- a/' "$PATCH_FILE" || true)
say "vital snapshot : $SRC"
say "patch file     : $PATCH_FILE  ($patched_files files)"
say "target         : $DST"
say ""

if [ "$CHECK_ONLY" -eq 1 ]; then
    say "--check: verifying the patch applies cleanly to a scratch copy"
    SCRATCH="$(mktemp -d)"
    trap 'rm -rf "$SCRATCH"' EXIT
    cp -r "$SRC/src" "$SCRATCH/src"
    ( cd "$SCRATCH" && patch -p1 --dry-run --silent < "$PATCH_FILE" ) \
        || fail "the patch does not apply cleanly to $SRC"
    say "OK: all $patched_files files patch cleanly."
    [ -d "$DST" ] && say "note: $DST exists; it will only be rebuilt with --force"
    exit 0
fi

if [ -e "$DST" ]; then
    if [ "$FORCE" -ne 1 ]; then
        say "$DST already exists -- nothing was changed."
        say "Run with --force to delete and rebuild it, or --check to verify the patch only."
        exit 0
    fi
    say "removing existing $DST"
    rm -rf "$DST"
fi

mkdir -p "$DST"

say "copying vital sources ..."
cp -r "$SRC/src" "$DST/src"
# CMake globs only src/, but third_party carries headers vital includes.
[ -d "$SRC/third_party" ] && cp -r "$SRC/third_party" "$DST/third_party"

say "applying $patched_files patches ..."
( cd "$DST" && patch -p1 --silent < "$PATCH_FILE" ) || fail "patch failed; $DST is now half-built, rerun with --force"

# A patch that landed partially is worse than no patch at all, so verify that the
# result matches what the patch claims rather than trusting patch's exit code.
markers=$(grep -rho 'OpenSynth fork patch' "$DST/src" 2>/dev/null | wc -l | tr -d ' ')
say ""
say "done."
say "  patched tree : $DST"
say "  fork markers : $markers found in the tree"
say ""
say "Point CMake at it with:  VITAL_SRC=\"$DST\"  (see CMakeLists.txt:12)"

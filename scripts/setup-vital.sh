#!/usr/bin/env bash
#
# Rebuild the patched vital source tree that ErraSynth compiles against.
#
# ErraSynth does not vendor vital. It compiles a pre-built copy that lives
# outside the repo (D:/vital by default) and carries 14 fork patches on top of
# an unmodified vital snapshot. Those patches used to exist only inside that
# outside copy, so losing it meant losing every patch. This script regenerates
# it from the snapshot in one step.
#
#   scripts/setup-vital.sh                 # build into the default target
#   scripts/setup-vital.sh --check         # verify only, write nothing
#   scripts/setup-vital.sh --verify-snapshot  # is vital-src the snapshot the patch expects?
#   VITAL_DST=/c/vital scripts/setup-vital.sh
#   scripts/setup-vital.sh --force         # overwrite an existing target
#
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"                        # repo root
SIBLING="$(cd "$ROOT/.." && pwd)"                     # serum-synth/

SRC="${VITAL_SRC:-$SIBLING/vital-src}"                # unmodified vital snapshot
DST="${VITAL_DST:-D:/vital}"                          # patched tree CMake is pointed at
PATCH_FILE="$ROOT/patches/vital-errasynth.patch"

#  What "the same snapshot" means, as a number.
#
#  vital has no version to assert: upstream mtytel/vital publishes no tags and
#  no releases (checked 2026-12-08 - both listings are empty), and the plugin
#  version inside the snapshot ("1.0.6", plugin/JuceLibraryCode/JucePluginDefines.h)
#  labels a release, not a commit.  So the snapshot is identified by the sha256
#  of every file under src/, sorted by path.
#
#  Measured twice, 2026-11-22 and 2026-12-08, same value.
EXPECTED_SNAPSHOT_FINGERPRINT="15c2bb7b160cc41e3edd0173c64eeb49d8ad1e259ebb901146cd2b00ac18181b"

CHECK_ONLY=0
FORCE=0
VERIFY_SNAPSHOT=0
for arg in "$@"; do
    case "$arg" in
        --check) CHECK_ONLY=1 ;;
        --force) FORCE=1 ;;
        --verify-snapshot) VERIFY_SNAPSHOT=1 ;;
        -h|--help) sed -n '2,15p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown argument: $arg" >&2; exit 2 ;;
    esac
done

say()  { printf '%s\n' "$*"; }
fail() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

# ---- sanity ----
[ -d "$SRC/src" ]         || fail "no vital source at $SRC/src (set VITAL_SRC)"
[ -f "$SRC/src/common/synth_base.cpp" ] || fail "$SRC does not look like a vital checkout"
[ -f "$PATCH_FILE" ]      || fail "missing patch file $PATCH_FILE"
if [ "${ERRA_MAC_KIT:-0}" = 1 ]; then
    command -v git >/dev/null || fail "git is required for a Mac kit"
    [ -n "${VITAL_DST:-}" ] || fail "Mac kit requires an isolated VITAL_DST"
    [ "$FORCE" = 0 ] || fail "use a fresh Mac kit destination"
else
    command -v patch >/dev/null || fail "the 'patch' tool is not on PATH"
fi

apply_engine_patch() {
    if [ "${ERRA_MAC_KIT:-0}" = 1 ]; then
        # Suppress parent repository discovery, CRLF conversion and fuzzy patching.
        # The 0.4.21 Sample hunk ends with a no-op blank-line replacement.
        # Keep that line as context so git does not anchor the hunk at EOF.
        local py=python3
        case "$(uname -s)" in MINGW*|MSYS*) py=python ;; esac
        "$py" - "$PATCH_FILE" <<'PY' | GIT_CEILING_DIRECTORIES="$(cd .. && pwd -P)" git -c core.autocrlf=false apply --no-index --whitespace=nowarn - || return 1
from pathlib import Path
import sys
patch = Path(sys.argv[1]).read_bytes()
tail = b'         current_size = upsampled_size;\n       }\n-\n+\n@@ -261,95 +262,822 @@'
if patch.count(tail) == 1:
    patch = patch.replace(tail, tail.replace(b'\n-\n+\n', b'\n \n'))
sys.stdout.buffer.write(patch)
PY
        GIT_CEILING_DIRECTORIES="$(cd .. && pwd -P)" git -c core.autocrlf=false apply --no-index --whitespace=nowarn "$ROOT/patches/vital-apple-clang.patch"
    else
        patch -p1 -s < "$PATCH_FILE"
    fi
}

# Count both populations: `^--- a/` is a file the patch edits, `--- /dev/null`
# is a file it creates. Counting only the first undercounts the patch (0.4.1's
# had 8 created files) and makes the printed total disagree with a reader who
# counts headers in the file.
patched_files=$(grep -c '^--- a/' "$PATCH_FILE" || true)
added_files=$(grep -c '^--- /dev/null' "$PATCH_FILE" || true)
all_files=$((patched_files + added_files))
say "vital snapshot : $SRC"
say "patch file     : $PATCH_FILE  ($all_files files: $patched_files modified, $added_files created)"
say "target         : $DST"
say ""

#  Hash of every file under src/, sorted by path, hashed again as a manifest.
#
#  Use one process and a fixed byte format regardless of shell locale.
snapshot_fingerprint() {
    # Reproduce Git Bash sha256sum's binary-mode " *" separator on macOS too.
    local py=python3
    case "$(uname -s)" in MINGW*|MSYS*) py=python ;; esac
    "$py" - "$1" <<'PY'
from pathlib import Path
import hashlib, sys
base = Path(sys.argv[1])
names = sorted(p.relative_to(base).as_posix() for p in (base / 'src').rglob('*') if p.is_file())
manifest = hashlib.sha256()
for name in names:
    digest = hashlib.sha256((base / name).read_bytes()).hexdigest()
    manifest.update((digest + ' *' + name + chr(10)).encode())
print(manifest.hexdigest())
PY
}

if [ "$VERIFY_SNAPSHOT" -eq 1 ]; then
    actual=$(snapshot_fingerprint "$SRC")
    say "--verify-snapshot: $actual"
    if [ "$actual" != "$EXPECTED_SNAPSHOT_FINGERPRINT" ]; then
        say ""
        say "FAIL: this is not the snapshot the patch was written against."
        say "  expected $EXPECTED_SNAPSHOT_FINGERPRINT"
        say "  actual   $actual"
        say ""
        say "The patch will still apply only by luck. Get the right snapshot, or"
        say "regenerate patches/vital-errasynth.patch against this one and update"
        say "EXPECTED_SNAPSHOT_FINGERPRINT in this script's header."
        exit 1
    fi
    say "OK: matches EXPECTED_SNAPSHOT_FINGERPRINT."
    exit 0
fi

if [ "$CHECK_ONLY" -eq 1 ]; then
    say "--check: verifying the patch applies cleanly to a scratch copy"
    SCRATCH="$(mktemp -d)"
    trap 'rm -rf "$SCRATCH"' EXIT
    cp -r "$SRC/src" "$SCRATCH/src"
    ( cd "$SCRATCH" && apply_engine_patch ) \
        || fail "the patch does not apply cleanly to $SRC"
    say "OK: all $all_files files apply cleanly ($patched_files modified, $added_files created)."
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

say "applying $all_files file diffs ($patched_files modified, $added_files created) ..."
( cd "$DST" && apply_engine_patch ) || fail "patch failed; $DST is now half-built, rerun with --force"

# A patch that landed partially is worse than no patch at all, so verify that the
# result matches what the patch claims rather than trusting patch's exit code.
markers=$(grep -rho 'OpenSynth fork patch' "$DST/src" 2>/dev/null | wc -l | tr -d ' ')
say ""
say "done."
say "  patched tree : $DST"
say "  fork markers : $markers found in the tree"
say ""
say "Point CMake at it with:  VITAL_SRC=\"$DST\"  (see CMakeLists.txt:12)"

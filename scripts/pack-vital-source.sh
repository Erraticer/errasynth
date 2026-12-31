#!/usr/bin/env bash
#
# Build the GPLv3 §6 "corresponding source" archive for the vital engine that is
# compiled into ErraSynth.
#
# Why this exists: the release package's SOURCE.md tells a recipient that vital
# is "upstream plus patches/vital-errasynth.patch". That is not enough to rebuild
# anything. vital publishes no tags and no releases (checked 2026-12-08), so
# "upstream" names no revision a stranger can fetch - the snapshot is only
# identifiable by the content fingerprint scripts/setup-vital.sh checks. Without
# this archive the recipient has a patch that applies to an unnameable tree.
#
#   scripts/pack-vital-source.sh                  # -> ./dist/errasynth-vital-source-<ver>.tar.gz
#   scripts/pack-vital-source.sh --out D:/bld     # choose the target directory
#   scripts/pack-vital-source.sh --verify-only    # rebuild+compare, write nothing
#   VITAL_SRC=/path/to/vital-src scripts/pack-vital-source.sh
#
# Self-verifying: after writing the tarball it extracts it to a temp directory,
# checks the snapshot fingerprint, replays the patch and (when the tree the build
# actually compiles is present) compares the result file by file. A tarball that
# fails any step is deleted rather than shipped.
#
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
SIBLING="$(cd "$ROOT/.." && pwd)"

SRC="${VITAL_SRC:-$SIBLING/vital-src}"
PATCH_FILE="$ROOT/patches/vital-errasynth.patch"
SETUP="$ROOT/scripts/setup-vital.sh"
COMPILED_TREE="${VITAL_DST:-D:/vital}"      # what CMake actually compiles against

OUT_DIR="$ROOT/dist"
VERIFY_ONLY=0
KEEP_FIREBASE=0

while [ $# -gt 0 ]; do
    case "$1" in
        --out) OUT_DIR="$2"; shift ;;
        --verify-only) VERIFY_ONLY=1 ;;
        --with-firebase-binaries) KEEP_FIREBASE=1 ;;
        -h|--help) sed -n '2,22p' "${BASH_SOURCE[0]}"; exit 0 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
    shift
done

say() { printf '%s\n' "$*"; }
fail() { printf '\nFAIL: %s\n' "$*" >&2; exit 1; }

# tar reads the colon in `D:/bld/x.tgz` as a host spec and tries to open an rsh
# connection to a machine called "D". Anything with a drive prefix is converted
# to the POSIX form this shell actually uses.
case "$OUT_DIR" in
    [A-Za-z]:[\\/]*)
        if command -v cygpath >/dev/null 2>&1; then
            OUT_DIR=$(cygpath -u "$OUT_DIR")
        fi
        ;;
esac

[ -d "$SRC/src" ]         || fail "no vital source at $SRC/src (set VITAL_SRC)"
[ -f "$PATCH_FILE" ]      || fail "no patch at $PATCH_FILE"
[ -f "$SETUP" ]           || fail "no $SETUP"

# Version and commit come from the repo, not from a hardcoded string, so the
# archive can never claim the wrong release.
VERSION=$(grep -m1 -E '^project\(ErraSynth VERSION' "$ROOT/CMakeLists.txt" \
          | sed -E 's/.*VERSION ([0-9][^ )]*).*/\1/')
[ -n "$VERSION" ] || fail "cannot read the version from CMakeLists.txt"
# The commit named in the archive must be the one the BINARIES were built from,
# not whatever HEAD happens to be when the archive is packed. Those coincided by
# luck on 0.4.1 (packing happened before the next commit); the moment a docs
# commit lands first, HEAD names a tree no binary ever came from. Override it.
COMMIT="${ERRA_SOURCE_COMMIT:-$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)}"
PATCH_SHA=$(sha256sum "$PATCH_FILE" | cut -d' ' -f1)
# Two populations, and the difference bit: a plain `grep -c '^--- a/'` counts
# only the files the patch edits, silently dropping the ones it CREATES
# (`--- /dev/null`). 0.4.1's patch had 8 such files and the archive said
# "74 files", so a recipient counting headers found 82 and could not tell which
# number was wrong.
PATCH_CHANGED=$(grep -c '^--- a/' "$PATCH_FILE" || true)
PATCH_ADDED=$(grep -c '^--- /dev/null' "$PATCH_FILE" || true)
PATCH_FILES=$((PATCH_CHANGED + PATCH_ADDED))

# Same algorithm as setup-vital.sh: every file under src/, sorted by path,
# hashed into a manifest, manifest hashed again. Kept in step by construction -
# this runs setup-vital.sh --verify-snapshot immediately afterwards and the two
# numbers must agree.
fingerprint() {
    ( cd "$1" && find src -type f | LC_ALL=C sort | while IFS= read -r f; do sha256sum -b "$f"; done | sha256sum ) \
        | cut -d' ' -f1
}

say "vital snapshot : $SRC"
say "patch          : $PATCH_FILE ($PATCH_FILES files = $PATCH_CHANGED modified + $PATCH_ADDED added, sha256 ${PATCH_SHA:0:12}...)"
say "errasynth      : $VERSION @ $COMMIT"

FINGERPRINT=$(fingerprint "$SRC")
say "fingerprint    : $FINGERPRINT"

VITAL_SRC="$SRC" bash "$SETUP" --verify-snapshot >/dev/null 2>&1 \
    || fail "the snapshot at $SRC is not the one the patch was written against"

# ---- stage ---------------------------------------------------------------
# Deliberately not `mktemp -d`: on this platform mktemp hands back a
# `C:\Users\...` path, and the shell's delete guard then refuses to clean up a
# path that carries an embedded drive prefix, leaving staging directories
# behind. A known directory next to the output is predictable and removable.
STAGE="${VITAL_PACK_STAGE:-$OUT_DIR/.pack-stage}"
rm -rf "$STAGE" || true
trap 'rm -rf "$STAGE" || true' EXIT
PKG="$STAGE/errasynth-vital-source-$VERSION"
mkdir -p "$PKG/patches" "$PKG/scripts" "$PKG/vital-src"

say ""
say "staging ..."

# Excluded at copy time rather than deleted afterwards: the snapshot has no
# .git, and the two firebase directories are prebuilt binaries for platforms
# (Android/iOS/macOS/Windows x86) that ErraSynth never links. Excluding them
# here is what keeps the archive ~50 MB instead of ~185 MB.
TAR_EXCLUDES=(--exclude=./.git)
if [ "$KEEP_FIREBASE" -eq 1 ]; then
    say "  firebase prebuilt libs : kept (--with-firebase-binaries)"
else
    TAR_EXCLUDES+=(--exclude=./third_party/firebase_cpp_sdk/libs
                   --exclude=./third_party/firebase_cpp_sdk/frameworks)
    say "  firebase prebuilt libs : dropped (not linked into ErraSynth, 136 MB)"
fi

( cd "$SRC" && tar cf - "${TAR_EXCLUDES[@]}" . ) | ( cd "$PKG/vital-src" && tar xf - )

cp "$PATCH_FILE" "$PKG/patches/"
cp "$SETUP"      "$PKG/scripts/"

# The fingerprint must survive staging; a copy that silently changed would make
# the archive useless in exactly the way this script exists to prevent.
[ "$(fingerprint "$PKG/vital-src")" = "$FINGERPRINT" ] \
    || fail "staged snapshot no longer matches the fingerprint"

cat > "$PKG/README-SOURCE.md" <<EOF
# ErraSynth — corresponding source for the embedded vital engine

This archive is the **complete corresponding source** for the vital engine
compiled into ErraSynth **$VERSION** (source commit \`$COMMIT\`). It is published
to satisfy GPLv3 §6: whoever receives an ErraSynth binary can rebuild exactly the
vital code that binary contains.

ErraSynth itself is GPLv3; its own source lives at
<https://github.com/Erraticer/errasynth>.

## What is inside

| Path | What it is |
|---|---|
| \`vital-src/\` | Unmodified upstream **mtytel/vital** snapshot that ErraSynth patches at build time. A plain tree, not a git checkout. |
| \`patches/vital-errasynth.patch\` | The ErraSynth fork patch: **$PATCH_FILES files** ($PATCH_CHANGED modified, $PATCH_ADDED created), applies with \`patch -p1\` against the snapshot. sha256 \`$PATCH_SHA\`. |
| \`scripts/setup-vital.sh\` | The single command that turns \`vital-src/\` + patch into the tree the build compiles. |
| \`vital-src/LICENSE\` | vital's own licence (GNU GPL v3). |

### Snapshot identity

vital publishes no tags and no releases, so the snapshot is identified by a
content fingerprint instead of a version number: every file under \`src/\`,
sorted by path, sha256'd, and the manifest hashed again.

\`\`\`
$FINGERPRINT
\`\`\`

\`setup-vital.sh --verify-snapshot\` recomputes this and refuses to run when it
does not match. A different number means the wrong snapshot.

## Rebuild the patched tree

\`\`\`sh
tar xzf errasynth-vital-source-$VERSION.tar.gz
cd errasynth-vital-source-$VERSION

export VITAL_SRC="\$PWD/vital-src"      # the script defaults to ../vital-src

bash scripts/setup-vital.sh --verify-snapshot   # expect: OK
bash scripts/setup-vital.sh --force            # writes D:/vital by default
\`\`\`

\`setup-vital.sh\` copies \`src/\` and \`third_party/\`, applies the patch and counts
the fork markers, so a half-applied patch cannot pass silently. Point the target
elsewhere with \`VITAL_DST=<path>\`; on Windows keep it **short** — the build
overflows MAX_PATH with the deep object names these sources generate.

## Build ErraSynth against it

\`\`\`sh
cmake -B build -DJUCE_PATH=<path to JUCE 8> -DVITAL_SRC=<the tree built above>
cmake --build build
\`\`\`

## What was left out, and why

$(if [ "$KEEP_FIREBASE" -eq 1 ]; then
echo "Nothing. The whole upstream snapshot is here, including firebase_cpp_sdk's"
echo "prebuilt platform libraries (~136 MB) that only vital's own standalone app uses."
else
echo "The upstream snapshot carries \`third_party/firebase_cpp_sdk/libs/\` and"
echo "\`.../frameworks/\` — **prebuilt platform binaries** used only by vital's own"
echo "standalone app for usage statistics. ErraSynth builds the *plugin* and never"
echo "links them, so they are not part of the corresponding source for any"
echo "ErraSynth binary; they are omitted to keep the archive ~50 MB instead of"
echo "~185 MB. firebase's \`include/\` headers are here. The omitted binaries come"
echo "from <https://github.com/firebase/firebase-cpp-sdk>."
fi)

Everything else is byte-identical to the snapshot. Nothing was added or edited.
EOF

# ---- pack ----------------------------------------------------------------
TARBALL="$OUT_DIR/errasynth-vital-source-$VERSION.tar.gz"
if [ "$VERIFY_ONLY" -eq 1 ]; then
    TARBALL="$STAGE/errasynth-vital-source-$VERSION.tar.gz"
else
    mkdir -p "$OUT_DIR"
fi

say ""
say "packing ..."
( cd "$STAGE" && tar czf "$TARBALL" "errasynth-vital-source-$VERSION" )
say "  $TARBALL ($(du -h "$TARBALL" | cut -f1))"

# ---- self-verify ---------------------------------------------------------
say ""
say "verifying the archive ..."
CHECK="$STAGE/check"
mkdir -p "$CHECK"
tar xzf "$TARBALL" -C "$CHECK"
UNPACKED="$CHECK/errasynth-vital-source-$VERSION"

[ "$(fingerprint "$UNPACKED/vital-src")" = "$FINGERPRINT" ] \
    || { rm -f "$TARBALL"; fail "the unpacked snapshot does not match the fingerprint"; }
say "  fingerprint matches"

VITAL_SRC="$UNPACKED/vital-src" bash "$UNPACKED/scripts/setup-vital.sh" --verify-snapshot >/dev/null 2>&1 \
    || { rm -f "$TARBALL"; fail "setup-vital.sh rejects the packaged snapshot"; }
say "  setup-vital.sh --verify-snapshot: OK"

VITAL_SRC="$UNPACKED/vital-src" VITAL_DST="$CHECK/patched" \
    bash "$UNPACKED/scripts/setup-vital.sh" --force >/dev/null 2>&1 \
    || { rm -f "$TARBALL"; fail "the patch does not apply to the packaged snapshot"; }
say "  patch applies: $(grep -rho 'OpenSynth fork patch' "$CHECK/patched/src" | wc -l | tr -d ' ') fork markers"

# The strongest check available: does the archive rebuild the exact tree CMake
# compiles? Line endings are compared away on purpose - the compiled tree is
# CRLF on Windows while patch keeps the snapshot's LF, and that difference is
# invisible to the compiler.
if [ -d "$COMPILED_TREE/src" ]; then
    real=0; crlf=0; list=""
    while IFS= read -r rel; do
        a="$CHECK/patched/$rel"; b="$COMPILED_TREE/$rel"
        if ! cmp -s "$a" "$b"; then
            if diff -q <(tr -d '\r' < "$a") <(tr -d '\r' < "$b") >/dev/null 2>&1; then
                crlf=$((crlf + 1))
            else
                real=$((real + 1)); list="$list $rel"
            fi
        fi
    done < <(cd "$CHECK/patched" && find src -type f | sort)
    if [ "$real" -eq 0 ]; then
        say "  content matches $COMPILED_TREE ($crlf file(s) differ only in CRLF)"
    else
        say ""
        say "WARNING: $real file(s) differ in content from $COMPILED_TREE:"
        for f in $list; do say "  $f"; done
        say "  The patch is not the whole story - $COMPILED_TREE carries edits that"
        say "  patches/vital-errasynth.patch does not reproduce. Fix that before"
        say "  shipping this archive; a recipient cannot rebuild the binary from it."
        rm -f "$TARBALL"
        fail "archive does not reproduce the compiled tree"
    fi
else
    say "  note: $COMPILED_TREE not found, skipped the comparison against the build"
fi

if [ "$VERIFY_ONLY" -eq 0 ]; then
    sha256sum "$TARBALL" > "$TARBALL.sha256"
    say ""
    say "done."
    say "  archive : $TARBALL"
    say "  checksum: $(cut -d' ' -f1 "$TARBALL.sha256")"
    say ""
    say "Attach both files to the GitHub release. The release notes should name the"
    say "fingerprint above so the archive can be matched to the binary it belongs to."
fi

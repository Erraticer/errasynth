#!/usr/bin/env bash
#
# Assemble the tree that build-macos.sh expects, and tar it up.
#
# Run this on the machine that holds the sources (this Windows box, in Git Bash).
# It produces ONE .tar.gz holding everything a Mac needs to build the plugin,
# and nothing it does not:
#
#   errasynth-macbuild/
#       BUILD-ON-MAC.txt      what to do, in plain language
#       build-macos.sh        the one-command build (copied from opensynth/)
#       opensynth/            the project, without build outputs
#       JUCE/                 JUCE 8.0.6 + our fork fix
#       vital-src/            the unmodified vital snapshot
#
#   ./pack-macos-source.sh
#   ./pack-macos-source.sh --opensynth-only     update package, see below
#   ./pack-macos-source.sh --out=/d/somewhere/else
#   ./pack-macos-source.sh --from-worktree      pack what is on disk, not HEAD
#
# Two sizes, because they answer two different questions:
#
#   (default)         the first handover: ~68 MB, sent once.  Three quarters of
#                     it is the 287 MB of JUCE + vital-src that never change.
#   --opensynth-only  the answer to "here is what changed, re-run it": ~2.7 MB,
#                     holding opensynth/ plus the build script and the revision
#                     file, and nothing else.  Whoever gets it must ALREADY have
#                     a full package unpacked - it cannot build anything on its
#                     own.  A port that has never been compiled is expected to
#                     take two to four rounds, and this is what makes rounds two
#                     to four cheap: 2.7 MB instead of 68 MB over a chat app.
#
# opensynth/ comes out of the COMMIT, not off the disk (git archive HEAD).
# That is the point, not a detail: this tree is shared with other sessions, so
# a working-tree copy would ship their half-finished edits to the friend while
# .revision.txt still claimed to name a commit.  Exporting the commit makes the
# archive reproducible, and it also means .git and every gitignored path
# (build/, releases/, _ws/, third_party/wasmtime/lib/) are left out for free.
# --from-worktree exists for the rare case where you want the dirty tree, and
# says so in the revision file.
#
# What is deliberately NOT in it:
#   vst3sdk/ (498 MB)   nothing references it - JUCE 8 carries its own VST3 SDK
#   opensynth/site, opensynth/third_party/vst2sdk   tracked, but neither is part
#                       of a macOS build (excluded by pathspec, not --exclude)
#   opensynth/build*, _ws, _zt_scratch, _refactor_baseline, releases
#                       (6.6 GB of local scratch - build-ninja alone is 633 MB)
#   any .git            so no history travels with it.  ⚠️ Author paths still
#                       do: dozens of tracked files name the maintainer's
#                       machine (username,
#                       D:/vital, D:/errasynth) - CMakeLists.txt, docs/,
#                       faust/AUTHORING.md, patches/README.md.  The densest
#                       batch (guides/, WS_E_*) moved to gitignored _notes/ in
#                       Dec 2026; the rest are build-time truths.  patches/
#                       cannot be dropped, setup-vital.sh needs it.  Harmless
#                       for a test build between us; it does NOT clear the tree for
#                       public release.
#   wasmtime's windows .lib (84 MB)   the Mac build fetches the .a itself
#
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"     # .../opensynth
PARENT="$(cd "$HERE/.." && pwd)"                          # .../serum-synth

OUT_DIR="${HOME}/Desktop"
FROM_WORKTREE=0
SOURCE_ONLY=0
for arg in "$@"; do
    case "$arg" in
        --out=*)           OUT_DIR="${arg#*=}" ;;
        --from-worktree)   FROM_WORKTREE=1 ;;
        --opensynth-only)  SOURCE_ONLY=1 ;;
        -h|--help) awk 'NR>1 && /^#/ { sub(/^# ?/, ""); print; next } NR>1 { exit }' \
                       "${BASH_SOURCE[0]}"; exit 0 ;;
        *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done

say() { printf '\n\033[1m==> %s\033[0m\n' "$*"; }
ok()  { printf '    %s\n' "$*"; }
die() { printf '\n\033[1;31mERROR: %s\033[0m\n' "$*" >&2; exit 1; }

[ -f "$HERE/build-macos.sh" ] || die "build-macos.sh not found in $HERE"
# Only the full package carries them, so only the full package needs them here.
if [ "$SOURCE_ONLY" = 0 ]; then
    [ -d "$PARENT/JUCE" ]      || die "JUCE not found in $PARENT/JUCE"
    [ -d "$PARENT/vital-src" ] || die "vital-src not found in $PARENT/vital-src"
fi

HASH="$(git -C "$HERE" rev-parse --short HEAD 2>/dev/null || echo unknown)"
DATE="$(date +%Y-%m-%d)"
# Not `$( [ ... ] && echo x )`: with set -e the failed test inside the
# substitution becomes the assignment's exit status and kills the script.
SUFFIX=""
SOURCE_NOTE="git archive of HEAD (clean)"
if [ "$FROM_WORKTREE" = 1 ]; then
    SUFFIX="-worktree"
    SOURCE_NOTE="working tree (NOT a clean commit)"
fi
if [ "$SOURCE_ONLY" = 1 ]; then
    NAME="errasynth-src-${HASH}${SUFFIX}-${DATE}"
else
    NAME="errasynth-macbuild-${HASH}${SUFFIX}-${DATE}"
fi
OUT="$OUT_DIR/$NAME.tar.gz"

# Say out loud what is being left behind, so nobody has to guess later why the
# friend's build failed on a file that "works here". site/ is filtered out on
# purpose: it is another workstream's, and it is not in the archive either.
DIRTY="$(git -C "$HERE" status --porcelain 2>/dev/null | grep -v '^.. site/' || true)"
if [ -n "$DIRTY" ] && [ "$FROM_WORKTREE" = 0 ]; then
    say "Uncommitted changes that are NOT in this archive"
    while IFS= read -r line; do printf '    %s\n' "$line"; done <<< "$DIRTY"
    printf '    (that is the intended behaviour - commit them first if they belong in the build)\n'
fi

# A fresh temp directory per run, not a fixed path under the repo: the staging
# tree is ~10k files, and both the start and the end of this script would then
# depend on wiping it.  A unique directory means the script never has to delete
# anything it did not just create, and a run that dies half way cannot poison
# the next one.
WORK="$(mktemp -d "${TMPDIR:-/tmp}/errasynth-macstage.XXXXXX")" \
    || die "could not create a staging directory"
STAGE="$WORK/$NAME"
say "Staging into $STAGE"
mkdir -p "$STAGE"

# --------------------------------------------------------------- helpers
# Both packages ship opensynth/, and it is the only part that changes between
# rounds, so it lives in one function: the exclusion rules below are the part
# that has silently gone wrong before - a `--exclude` pattern carrying a './'
# prefix matched nothing, and 6.5 GB rode along unnoticed.  Two copies would be
# two chances to get that wrong again.
stage_opensynth() {   # <destination directory>
    local dst="$1"
    if [ "$FROM_WORKTREE" = 1 ]; then
        ok "source: working tree - uncommitted edits ARE included"
        # tar through a pipe rather than cp -r so the exclusions are exact paths, not
        # name patterns that could also catch something JUCE needs.  The patterns
        # carry no leading './' because the member is named as `opensynth', so that
        # is how tar spells every path it stores.
        tar -cf - -C "$PARENT" \
            --exclude='opensynth/.git' \
            --exclude='opensynth/build' \
            --exclude='opensynth/build-*' \
            --exclude='opensynth/_ws' \
            --exclude='opensynth/_zt_scratch' \
            --exclude='opensynth/_refactor_baseline' \
            --exclude='opensynth/releases' \
            --exclude='opensynth/site' \
            --exclude='opensynth/dist' \
            --exclude='opensynth/backup_*' \
            --exclude='opensynth/*.log' \
            --exclude='opensynth/*.map' \
            --exclude='opensynth/_ui_pid.txt' \
            --exclude='opensynth/faust/node_modules' \
            --exclude='opensynth/faust/work' \
            --exclude='opensynth/third_party/vst2sdk' \
            --exclude='opensynth/third_party/wasmtime/lib/*.lib' \
            --exclude='opensynth/third_party/wasmtime/lib/*.dll' \
            opensynth | tar -xf - -C "$dst"
        # The build-* exclusion also matches the source entry point.
        cp "$HERE/build-macos.sh" "$dst/opensynth/build-macos.sh"
    else
        ok "source: commit $HASH - disk edits and gitignored paths excluded"
        # Pathspec exclusions, because git archive has no --exclude and both of these
        # are TRACKED:
        #   site/                the product web page, not part of the plugin
        #   third_party/vst2sdk/ Windows-only.  Only its .gitignore and README are in
        #                        the repository (Steinberg's headers are gitignored),
        #                        so this is not about shipping them - it is that a Mac
        #                        never asks for VST2 and a distributed archive should
        #                        not carry the folder at all.
        # The checks further down fail loudly if either stops being excluded.
        git -C "$HERE" archive --format=tar --prefix="opensynth/" HEAD \
            ':!site' ':!third_party/vst2sdk' | tar -xf - -C "$dst"
    fi
    ok "$(du -sh "$dst/opensynth" | cut -f1)"
}

# The two things in either archive that are written rather than copied.
# .revision.txt exists because no .git travels: build-macos.sh reads it back for
# its VERSION.txt and would otherwise stamp the build "unknown".
write_meta() {        # <destination directory>
    local dst="$1"
    # Use the staged revision for both launchers and for the bridge check.
    local tool
    for tool in pack_agent_bridge.py errasynth_mcp.py; do
        [ -s "$dst/opensynth/tools/$tool" ] || die "Missing opensynth/tools/$tool in staged source"
    done
    cp "$dst/opensynth/build-macos.sh" "$dst/build-macos.sh"
    chmod +x "$dst/build-macos.sh"
    cat > "$dst/.revision.txt" <<EOF
commit: $HASH
source: $SOURCE_NOTE
packed: $DATE
from:   $(git -C "$HERE" rev-parse --abbrev-ref HEAD 2>/dev/null || echo -)
EOF
}

# "in the archive" means the exact entry, or the directory it names.
in_archive() {
    awk -v p="$1" '$0==p {f=1; exit} index($0, p "/")==1 {f=1; exit} END{exit !f}' "$LIST"
}

# Compress, then read the archive back before declaring victory.  It travels to
# another machine and a truncated tar.gz looks exactly like a good one until
# somebody opens it, and the file list is the cheapest proof of what is actually
# in there.  Leaves the listing in $LIST for the caller's own checks.
pack_and_readback() {
    say "Compressing"
    mkdir -p "$OUT_DIR"
    rm -f "$OUT"
    tar -czf "$OUT" -C "$(dirname "$STAGE")" "$NAME" || die "tar failed"
    ok "$(du -h "$OUT" | cut -f1)  ->  $OUT"

    say "Verifying"
    LIST="$WORK/list.txt"
    tar -tzf "$OUT" | sed 's:/$::' > "$LIST" \
        || die "archive does not read back - it is truncated"
}

summarise_and_finish() {
    say "Contents"
    awk -F/ 'NF>2 {print $2}' "$LIST" | sort | uniq -c | sort -rn | while read -r c top; do
        printf '    %-14s %6s files\n' "$top" "$c"
    done

    # Failures here are not worth stopping for: the archive is already written, and
    # a leftover directory under the system temp is the OS's problem, not the
    # recipient's.  So this is the one deletion in the script that may fail quietly.
    rm -rf "$WORK" 2>/dev/null || printf '\n    (staging left in %s)\n' "$WORK"

    say "Done"
    printf '    %s\n' "$OUT"
    printf '\n    Send that one file. Nothing else is needed.\n'
}

# ============================================ update package: opensynth only
if [ "$SOURCE_ONLY" = 1 ]; then
    say "Update package - opensynth/ only"
    ok "for someone who already has a full errasynth-macbuild tree unpacked"
    stage_opensynth "$STAGE"
    write_meta "$STAGE"

    cat > "$STAGE/UPDATE-ON-MAC.txt" <<EOF
ErraSynth - source update
=========================

commit $HASH, packed $DATE

This is NOT a complete build tree, and it cannot build anything on its own.  It
replaces the project sources in a tree you already unpacked, and it only exists
so that a fix reaches you as a 3 MB file instead of a 68 MB one.

WHERE TO UNPACK IT
------------------

Inside your existing errasynth-macbuild folder - the one that already has JUCE/
and vital-src/ sitting next to opensynth/.  Not beside it, not inside opensynth/.

    cd errasynth-macbuild
    rm -rf opensynth
    tar -xzf ~/Downloads/<the file you just got>

The rm -rf is not optional.  If the new revision deleted a file, unpacking on
top of the old directory would leave that file behind, and you would be building
a mixture of two revisions without any sign of it.

WHAT THIS DOES NOT TOUCH
------------------------

    JUCE/          unchanged, do not unpack this over it
    vital-src/     unchanged
    build-macos/   your compiled objects.  Deliberately left alone: the rebuild
                   after this is incremental, not another 20-40 minutes.

THEN
----

    ./build-macos.sh

Same command as before.  Nothing else changed.
EOF

    pack_and_readback
    for f in \
        "$NAME/UPDATE-ON-MAC.txt" \
        "$NAME/build-macos.sh" \
        "$NAME/.revision.txt" \
        "$NAME/opensynth/CMakeLists.txt" \
        "$NAME/opensynth/faust/out/color_machine" \
        "$NAME/opensynth/third_party/wasmtime/include/wasmtime.h"
    do
        in_archive "$f" || die "missing from the update archive: $f"
    done
    ok "required paths present, $(wc -l < "$LIST" | tr -d ' ') entries readable"

    for f in \
        "$NAME/JUCE" \
        "$NAME/vital-src" \
        "$NAME/BUILD-ON-MAC.txt" \
        "$NAME/opensynth/.git" \
        "$NAME/opensynth/build" \
        "$NAME/opensynth/build-ninja" \
        "$NAME/opensynth/site" \
        "$NAME/opensynth/third_party/vst2sdk" \
        "$NAME/opensynth/third_party/wasmtime/lib" \
        "$NAME/opensynth/releases"
    do
        if in_archive "$f"; then die "must not be in the update archive: $f"; fi
    done
    ok "opensynth only - no JUCE, no vital-src, no .git, no build tree, no site/"

    summarise_and_finish
    printf '    Unpack it INSIDE an existing errasynth-macbuild tree, over opensynth/.\n'
    exit 0
fi

# ============================================================ full handover
say "opensynth"
stage_opensynth "$STAGE"

say "JUCE (fork revision, without .git)"
tar -cf - -C "$PARENT" --exclude='JUCE/.git' JUCE | tar -xf - -C "$STAGE"
ok "$(du -sh "$STAGE/JUCE" | cut -f1)"

say "vital-src (the unpatched snapshot the setup script needs)"
tar -cf - -C "$PARENT" vital-src | tar -xf - -C "$STAGE"
ok "$(du -sh "$STAGE/vital-src" | cut -f1)"

write_meta "$STAGE"

cat > "$STAGE/BUILD-ON-MAC.txt" <<EOF
ErraSynth - build it on a Mac
=============================

You need a Mac. There is nothing to install beyond two tools, and no Apple
developer account is involved: this produces an unsigned build on purpose.

--------------------------------------------------------------------------
STEP 1 - one-time setup (about 5-10 minutes, mostly downloading)
--------------------------------------------------------------------------

Open Terminal (Applications > Utilities > Terminal) and paste these two lines.

  xcode-select --install

A dialog appears; click Install and wait. This is Apple's compiler and SDK, and
it is a few GB - the only slow part.

  /bin/bash -c "\$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

That installs Homebrew. At the end it prints two lines starting with
\`echo ... >> ~/.zprofile\` - paste those too, then close and reopen Terminal.

  brew install cmake ninja

--------------------------------------------------------------------------
STEP 2 - build (20-40 minutes, unattended)
--------------------------------------------------------------------------

Unpack this archive somewhere with room to spare (about 3 GB free), then:

  cd errasynth-macbuild
  ./build-macos.sh

That is the whole build. It compiles JUCE, the vital engine and the plugin from
scratch, then packs the result into out/.

WHEN YOU ARE ASKED FOR THE FX PRODUCT TOO, add the flag on a later run:

  ./build-macos.sh --fx

That builds both products from the same tree in one pass and puts the effect
version in an "ErraSynth FX/" folder inside the same zip. Do NOT start with it:
the synth alone is the thing being proved to compile here, and a second target's
worth of errors on top of that helps nobody. The second run reuses the build
tree, so it is minutes, not the full 20-40.

RUN IT AGAIN IF IT STOPS. The macOS port is new and this is the first time it
has been built outside the machine it was written on, so it may stop with a
compiler error. Please send back:

  - the last ~100 lines of the terminal, and
  - out/ if it got that far

Nothing needs cleaning up in between - re-running is safe and reuses whatever
was already compiled.

--------------------------------------------------------------------------
STEP 3 - send back
--------------------------------------------------------------------------

  out/ErraSynth-macOS-<arch>.zip

That is the build. If you want to try it yourself, out/ also has a folder with
the .vst3, the .component and the .app in it - README.txt inside explains where
each one goes and the one-line command macOS needs before it will load them
(it refuses unsigned plug-ins until you clear a flag; that is normal and the
command is in the file). If this run was the --fx one, the effect version is in
the "ErraSynth FX/" folder of that same zip, and the README covers it too.

--------------------------------------------------------------------------
WHY IT NEEDS THE NETWORK ONCE
--------------------------------------------------------------------------

wasmtime's static library is 80 MB and cannot live in a git repository. The
script downloads it from GitHub. If GitHub is blocked on your network, use a
mirror:

  ERRA_WASMTIME_MIRROR=https://ghfast.top/ ./build-macos.sh

--------------------------------------------------------------------------
WHAT IS IN HERE
--------------------------------------------------------------------------

  opensynth/       the project - commit $HASH
  JUCE/            JUCE 8.0.6 with one fork fix (this exact copy is required;
                   upstream JUCE will not do)
  vital-src/       the unmodified vital snapshot, which setup-vital.sh patches
  build-macos.sh   the build
  .revision.txt    which commit this is

Nothing here is signed, and nothing here installs anything system-wide. The
build tree it creates (build-macos/) can be deleted at any time.
EOF

pack_and_readback

# The four things the build cannot do without are actually in there - and nothing
# gitignored crept in.
for f in \
    "$NAME/BUILD-ON-MAC.txt" \
    "$NAME/build-macos.sh" \
    "$NAME/.revision.txt" \
    "$NAME/opensynth/CMakeLists.txt" \
    "$NAME/opensynth/build-macos.sh" \
    "$NAME/opensynth/faust/out/color_machine" \
    "$NAME/opensynth/third_party/wasmtime/include/wasmtime.h" \
    "$NAME/JUCE/CMakeLists.txt" \
    "$NAME/vital-src/src"
do
    in_archive "$f" || die "missing from the archive: $f"
done
ok "required paths present, $(wc -l < "$LIST" | tr -d ' ') entries readable"

for f in \
    "$NAME/opensynth/.git" \
    "$NAME/JUCE/.git" \
    "$NAME/opensynth/build" \
    "$NAME/opensynth/build-ninja" \
    "$NAME/opensynth/site" \
    "$NAME/opensynth/third_party/vst2sdk" \
    "$NAME/opensynth/third_party/wasmtime/lib" \
    "$NAME/opensynth/releases"
do
    if in_archive "$f"; then die "must not be in the archive: $f"; fi
done
ok "no .git, no build tree, no site/, no vst2sdk, no wasmtime .lib, no releases/"

summarise_and_finish

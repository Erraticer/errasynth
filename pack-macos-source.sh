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
#   ./pack-macos-source.sh --out=/d/somewhere/else
#   ./pack-macos-source.sh --from-worktree      pack what is on disk, not HEAD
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
#   opensynth/build, _ws, _zt_scratch, releases   (6.5 GB of local scratch)
#   any .git            so no history and no author paths travel with it
#   wasmtime's windows .lib (84 MB)   the Mac build fetches the .a itself
#
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"     # .../opensynth
PARENT="$(cd "$HERE/.." && pwd)"                          # .../serum-synth

OUT_DIR="${HOME}/Desktop"
FROM_WORKTREE=0
for arg in "$@"; do
    case "$arg" in
        --out=*)         OUT_DIR="${arg#*=}" ;;
        --from-worktree) FROM_WORKTREE=1 ;;
        -h|--help) awk 'NR>1 && /^#/ { sub(/^# ?/, ""); print; next } NR>1 { exit }' \
                       "${BASH_SOURCE[0]}"; exit 0 ;;
        *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done

say() { printf '\n\033[1m==> %s\033[0m\n' "$*"; }
ok()  { printf '    %s\n' "$*"; }
die() { printf '\n\033[1;31mERROR: %s\033[0m\n' "$*" >&2; exit 1; }

[ -f "$HERE/build-macos.sh" ]  || die "build-macos.sh not found in $HERE"
[ -d "$PARENT/JUCE" ]          || die "JUCE not found in $PARENT/JUCE"
[ -d "$PARENT/vital-src" ]     || die "vital-src not found in $PARENT/vital-src"

HASH="$(git -C "$HERE" rev-parse --short HEAD 2>/dev/null || echo unknown)"
DATE="$(date +%Y-%m-%d)"
NAME="errasynth-macbuild-${HASH}$([ "$FROM_WORKTREE" = 1 ] && echo -worktree)-${DATE}"
STAGE="$PARENT/.macstage/$NAME"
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

say "Staging into $STAGE"
rm -rf "$PARENT/.macstage"
mkdir -p "$STAGE"

say "opensynth"
if [ "$FROM_WORKTREE" = 1 ]; then
    ok "source: working tree - uncommitted edits ARE included"
    # tar through a pipe rather than cp -r so the exclusions are exact paths, not
    # name patterns that could also catch something JUCE needs.
    tar -cf - -C "$PARENT" \
        --exclude='./opensynth/.git' \
        --exclude='./opensynth/build' \
        --exclude='./opensynth/_ws' \
        --exclude='./opensynth/_zt_scratch' \
        --exclude='./opensynth/releases' \
        --exclude='./opensynth/site' \
        --exclude='./opensynth/dist' \
        --exclude='./opensynth/backup_*' \
        --exclude='./opensynth/*.log' \
        --exclude='./opensynth/*.map' \
        --exclude='./opensynth/_ui_pid.txt' \
        --exclude='./opensynth/faust/node_modules' \
        --exclude='./opensynth/third_party/wasmtime/lib/*.lib' \
        --exclude='./opensynth/third_party/wasmtime/lib/*.dll' \
        opensynth | tar -xf - -C "$STAGE"
else
    ok "source: commit $HASH - disk edits and gitignored paths excluded"
    git -C "$HERE" archive --format=tar --prefix=opensynth/ HEAD | tar -xf - -C "$STAGE"
fi
ok "$(du -sh "$STAGE/opensynth" | cut -f1)"

say "JUCE (fork revision, without .git)"
tar -cf - -C "$PARENT" --exclude='./JUCE/.git' JUCE | tar -xf - -C "$STAGE"
ok "$(du -sh "$STAGE/JUCE" | cut -f1)"

say "vital-src (the unpatched snapshot the setup script needs)"
tar -cf - -C "$PARENT" vital-src | tar -xf - -C "$STAGE"
ok "$(du -sh "$STAGE/vital-src" | cut -f1)"

cp "$HERE/build-macos.sh" "$STAGE/build-macos.sh"
chmod +x "$STAGE/build-macos.sh"

# No .git travels, so record the revision deliberately - build-macos.sh reads it
# back for its VERSION.txt and falls back to "unknown" without it.
cat > "$STAGE/.revision.txt" <<EOF
commit: $HASH
source: $([ "$FROM_WORKTREE" = 1 ] && echo "working tree (NOT a clean commit)" || echo "git archive of HEAD (clean)")
packed: $DATE
from:   $(git -C "$HERE" rev-parse --abbrev-ref HEAD 2>/dev/null || echo -)
EOF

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
command is in the file).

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

say "Compressing"
mkdir -p "$OUT_DIR"
rm -f "$OUT"
tar -czf "$OUT" -C "$(dirname "$STAGE")" "$NAME" || die "tar failed"
ok "$(du -h "$OUT" | cut -f1)  ->  $OUT"

say "Contents"
tar -tzf "$OUT" | awk -F/ '{print $2}' | sort -u | grep -v '^$' | while read -r top; do
    printf '    %s\n' "$top"
done

rm -rf "$PARENT/.macstage"

say "Done"
printf '    %s\n' "$OUT"
printf '\n    Send that one file. Nothing else is needed.\n'

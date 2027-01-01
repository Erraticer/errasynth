#!/usr/bin/env bash
#
# Build ErraSynth for macOS, from a tree that has never been built.
#
#   ./build-macos.sh                # build for this Mac's own architecture, then package
#   ./build-macos.sh --fx           # also build the ErraSynth FX product (see below)
#   ./build-macos.sh --universal    # build a universal (arm64 + x86_64) package
#   ./build-macos.sh --build-only   # stop once the compile finishes
#   ./build-macos.sh --clean        # throw the build tree away first
#   ./build-macos.sh --help
#
# --fx is opt-in on purpose.  The synth is the thing being proved to compile on
# macOS at all; the FX product is the same engine with the synth half cut off,
# so it adds a second full target and a second set of bundles to whatever
# already went wrong.  Get the synth through first, then come back for FX.
#
# What it expects to find, laid out by whoever handed you this tree:
#
#   <root>/opensynth/     the project (this directory)
#   <root>/JUCE/          JUCE 8.0.6 at the fork revision the plugin needs
#   <root>/vital-src/     the unmodified vital snapshot, for scripts/setup-vital.sh
#
# Note what is NOT here: the VST3 SDK.  JUCE 8 carries its own, and the vendored
# copy some machines have in <root>/vst3sdk/ is referenced by nothing - it is
# 498 MB of dead weight.
#
# The one thing it needs the network for is wasmtime's static library, which the
# repo cannot carry (it is gitignored).  Set ERRA_WASMTIME_MIRROR to a prefix if
# GitHub is not reachable, e.g.:
#
#   ERRA_WASMTIME_MIRROR=https://ghfast.top/ ./build-macos.sh
#
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"

# The tree root is whichever directory holds opensynth/, JUCE/ and vital-src/.
# pack-macos-source.sh also drops a copy of this script at the root of the
# archive it sends, and BUILD-ON-MAC.txt points the reader at that copy - so
# step into opensynth/ rather than fail with a message about the wrong folder.
if [ ! -f "$HERE/CMakeLists.txt" ] && [ -f "$HERE/opensynth/CMakeLists.txt" ]; then
    exec bash "$HERE/opensynth/build-macos.sh" "$@"
fi

BUILD_DIR="$ROOT/build-macos"
OUT_DIR="$ROOT/out"
UNIVERSAL=0
DO_PACKAGE=1
CLEAN=0
WITH_FX=0
WT_VERSION="49.0.1"
MIRROR="${ERRA_WASMTIME_MIRROR:-}"

say()  { printf '\n\033[1m==> %s\033[0m\n' "$*"; }
ok()   { printf '    \033[32mok\033[0m   %s\n' "$*"; }
bad()  { printf '    \033[31mFAIL\033[0m %s\n' "$*"; }
die()  { printf '\n\033[1;31mERROR: %s\033[0m\n' "$*" >&2; exit 1; }

usage() {
    # Every leading comment line, whatever the header's length happens to be.
    # A hardcoded range silently drops options the next time one is added.
    awk 'NR>2 && /^#/ { sub(/^# ?/, ""); print; next } NR>2 { exit }' "${BASH_SOURCE[0]}"
    exit 0
}

for arg in "$@"; do
    case "$arg" in
        --universal)  UNIVERSAL=1 ;;
        --build-only) DO_PACKAGE=0 ;;
        --clean)      CLEAN=1 ;;
        --fx|--with-fx) WITH_FX=1 ;;
        -h|--help)    usage ;;
        *) die "unknown option: $arg  (try --help)" ;;
    esac
done

# ---------------------------------------------------------------- 0. platform
say "Platform"
[ "$(uname -s)" = "Darwin" ] || die \
"This script builds the macOS plugin and only runs on macOS (this is $(uname -s)).
On Windows use pack-release.sh + pack-installer.sh instead."
ok "$(sw_vers -productVersion 2>/dev/null || echo 'macOS') on $(uname -m)"

# ------------------------------------------------------------- 1. toolchain
say "Toolchain"
if ! xcode-select -p >/dev/null 2>&1; then
    bad "Xcode Command Line Tools are not installed"
    die "Install them first (about 5 GB, one dialog):

    xcode-select --install

Then run this script again. This is what supplies clang and the macOS SDK -
without it there is no compiler at all."
fi
ok "Xcode: $(xcode-select -p)"

command -v cmake >/dev/null 2>&1 || die \
"cmake is not installed. Install it with Homebrew:

    brew install cmake ninja

(No Homebrew either? See https://brew.sh - it is a one-line install.)"
ok "cmake: $(cmake --version | head -1)"

command -v ninja >/dev/null 2>&1 || die \
"ninja is not installed. Install it with Homebrew:

    brew install cmake ninja"
ok "ninja: $(ninja --version)"

# ------------------------------------------------------------- 2. the tree
say "Source tree"
[ -f "$HERE/CMakeLists.txt" ] || die "no CMakeLists.txt in $HERE - is this the opensynth folder?"
[ -d "$ROOT/JUCE" ] || die \
"JUCE is missing from $ROOT/JUCE.
This tree needs JUCE 8.0.6 with this revision's patches/juce-errasynth.patch
for VST3 host input tracking, MIDI mapping, UTF-8 names and teardown.
Apply the patch to a clean checkout of the tag (patches/README.md)."
ok "JUCE: $ROOT/JUCE"

[ -d "$ROOT/vital-src" ] || die \
"the vital snapshot is missing from $ROOT/vital-src.
scripts/setup-vital.sh applies patches/vital-errasynth.patch to it, and that is
what produces the engine this plugin compiles against."
ok "vital-src: $ROOT/vital-src"

if [ "$DO_PACKAGE" = 1 ]; then
    command -v python3 >/dev/null 2>&1 || die "python3 is required to package AgentBridge"
    for tool in pack_agent_bridge.py errasynth_mcp.py; do
        [ -s "$HERE/tools/$tool" ] || die "Missing tools/$tool in the packaging source"
    done
fi

ok "factory modules: $(ls -d "$HERE/faust/out/"*/ 2>/dev/null | wc -l | tr -d ' ') in faust/out/"

# ---------------------------------------------------------- 3. wasmtime lib
say "wasmtime $WT_VERSION static library"
WT_DIR="$HERE/third_party/wasmtime"
WT_TMP="$ROOT/.wasmtime-dl"
mkdir -p "$WT_DIR/lib"

fetch_wasmtime() {   # <arch tag>  ->  echoes the path of the extracted .a
    local tag="$1"
    local name="wasmtime-v${WT_VERSION}-${tag}-macos-c-api"
    local file="$name.tar.xz"
    local url="https://github.com/bytecodealliance/wasmtime/releases/download/v${WT_VERSION}/${file}"

    mkdir -p "$WT_TMP"
    [ -f "$WT_TMP/$file" ] || {
        printf '    downloading %s\n' "${MIRROR}${url}" >&2
        curl -fL --retry 3 --progress-bar -o "$WT_TMP/$file" "${MIRROR}${url}" || die \
"could not download $url

If GitHub is blocked on this network, prefix it with a mirror:

    ERRA_WASMTIME_MIRROR=https://ghfast.top/ ./build-macos.sh"
    }
    rm -rf "$WT_TMP/$name"
    tar -xJf "$WT_TMP/$file" -C "$WT_TMP" || die "could not extract $file"
    [ -f "$WT_TMP/$name/lib/libwasmtime.a" ] || die \
"$name did not contain lib/libwasmtime.a - upstream changed the layout, or the
download was truncated. Look in $WT_TMP/$name and see what is there."
    printf '%s\n' "$WT_TMP/$name/lib/libwasmtime.a"
}

if [ "$UNIVERSAL" = "1" ]; then
    WT_TAGS=(aarch64 x86_64)
else
    case "$(uname -m)" in
        arm64)  WT_TAGS=(aarch64) ;;
        x86_64) WT_TAGS=(x86_64) ;;
        *)      die "unsupported architecture: $(uname -m)" ;;
    esac
fi

WT_SLICES=()
for t in "${WT_TAGS[@]}"; do
    WT_SLICES+=("$(fetch_wasmtime "$t")")
done

if [ "${#WT_SLICES[@]}" -gt 1 ]; then
    ok "merging $(printf '%s ' "${WT_SLICES[@]##*/}")with lipo"
    lipo -create "${WT_SLICES[@]}" -output "$WT_DIR/lib/libwasmtime.a" \
        || die "lipo could not merge the two wasmtime slices"
else
    cp "${WT_SLICES[0]}" "$WT_DIR/lib/libwasmtime.a"
fi

ok "libwasmtime.a: $(du -h "$WT_DIR/lib/libwasmtime.a" | cut -f1), $(lipo -archs "$WT_DIR/lib/libwasmtime.a" 2>/dev/null || echo '?')"

# ------------------------------------------------------- 4. the vital engine
say "vital engine tree"
if [ -d "$ROOT/vital/src" ]; then
    ok "already built: $ROOT/vital"
else
    printf '    applying patches/vital-errasynth.patch to vital-src ...\n'
    VITAL_SRC="$ROOT/vital-src" VITAL_DST="$ROOT/vital" \
        bash "$HERE/scripts/setup-vital.sh" >"$ROOT/.setup-vital.log" 2>&1 \
        || die "scripts/setup-vital.sh failed. Its output:

$(tail -30 "$ROOT/.setup-vital.log")"
    ok "built: $ROOT/vital"
fi

# ------------------------------------------------------------- 5. configure
if [ "$CLEAN" = "1" ] && [ -d "$BUILD_DIR" ]; then
    say "Removing the old build tree"
    rm -rf "$BUILD_DIR"
fi

if [ "$UNIVERSAL" = "1" ]; then
    ARCHS="arm64;x86_64"
    ARCH_TAG="universal"
else
    ARCHS="$(uname -m)"
    ARCH_TAG="$(uname -m)"
fi

say "Configuring ($ARCHS, Release)"
export JUCE_PATH="$ROOT/JUCE"
# ERRA_FX_PLUGIN is passed both ways, never left to the cache.  A tree that was
# once configured with it ON would otherwise keep building the FX target (and
# keep expecting its bundles at packaging time) on a run that never asked for it.
if [ "$WITH_FX" = "1" ]; then FX_OPT="ON"; else FX_OPT="OFF"; fi
cmake -S "$HERE" -B "$BUILD_DIR" -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_OSX_ARCHITECTURES="$ARCHS" \
      -DVITAL_SRC="$ROOT/vital" \
      -DERRA_FX_PLUGIN="$FX_OPT" \
    || die "the configure step failed. Nothing has been compiled yet, and the
output above says why - usually a missing dependency or a path that moved.
Send it back as it is."
ok "configured in $BUILD_DIR (ERRA_FX_PLUGIN=$FX_OPT)"

# ----------------------------------------------------------------- 6. build
say "Compiling"
printf '    this takes 20-40 minutes the first time: JUCE, vital and the plugin\n'
printf '    are all compiled from scratch. Later runs reuse the build tree.\n\n'
# Explicit targets, not the default `all`: with the FX product configured, `all`
# also builds the probe tools, and the point here is one known artefact set.
if [ "$WITH_FX" = "1" ]; then
    BUILD_TARGETS=(ErraSynth_All ErraSynthFX_All)
else
    BUILD_TARGETS=(ErraSynth_All)
fi
cmake --build "$BUILD_DIR" --config Release --target "${BUILD_TARGETS[@]}" \
    || die "the compile failed. That is expected to happen at least once on the
first attempt - the macOS port is new and untested on real hardware.

Please send back the last 100 lines above, or the whole log. Nothing else in
this tree has been touched, and re-running is safe once it is fixed."
ok "built: ${BUILD_TARGETS[*]}"

if [ "$DO_PACKAGE" = "0" ]; then
    say "Done (--build-only)"
    printf '    artefacts are in %s\n' "$BUILD_DIR/ErraSynth_artefacts/Release"
    exit 0
fi

# --------------------------------------------------------------- 7. package
say "Packaging"
ART="$BUILD_DIR/ErraSynth_artefacts/Release"
PKG="$OUT_DIR/ErraSynth-macOS-$ARCH_TAG"
rm -rf "$PKG"
mkdir -p "$PKG"

copy_bundle() {   # <source bundle> <destination directory> <name>
    local src="$1" dest="$2" name="$3" part
    # Never substitute another product or write through a linked resource directory.
    for part in "$src" "$src/Contents" "$src/Contents/MacOS" "$src/Contents/Resources"; do
        [ ! -L "$part" ] || die "Unexpected bundle symlink: $part"
    done
    [ -s "$src/Contents/Info.plist" ] && [ -s "$src/Contents/MacOS/${name%.*}" ] \
        || die "Missing or incomplete bundle: $src"
    part="$src/Contents/Resources/AgentBridge"
    [ ! -e "$part" ] && [ ! -L "$part" ] || die "Stale AgentBridge in $src. Rebuild in a fresh tree."
    mkdir -p "$dest"
    cp -R "$src" "$dest/$name"
    ok "$name"
}

# The synth sits at the root of the package because that is what every earlier
# build of this script produced; FX goes in its own folder beside it, so nothing
# that was already there moves.  Listing four formats in one folder with two
# "ErraSynth" names in it is how people install the wrong thing.
copy_bundle "$ART/VST3/ErraSynth.vst3"       "$PKG" "ErraSynth.vst3"
copy_bundle "$ART/AU/ErraSynth.component"    "$PKG" "ErraSynth.component"
copy_bundle "$ART/Standalone/ErraSynth.app"  "$PKG" "ErraSynth.app"

SYNTH_BUNDLES=("$PKG/ErraSynth.vst3" "$PKG/ErraSynth.component" "$PKG/ErraSynth.app")
BUNDLES=("${SYNTH_BUNDLES[@]}")

FX_ART="$BUILD_DIR/ErraSynthFX_artefacts/Release"
FX_FOLDER="ErraSynth FX"
FX_BUNDLES=()
if [ "$WITH_FX" = "1" ]; then
    [ -d "$FX_ART" ] || die "--fx was asked for but the build produced no
$FX_ART.  Check the compile actually built ErraSynthFX_All, then send back what
is under $BUILD_DIR/*_artefacts/."
    copy_bundle "$FX_ART/VST3/ErraSynth FX.vst3"      "$PKG/$FX_FOLDER" "ErraSynth FX.vst3"
    # AU is only there when CMakeLists' ERRA_FX_FORMATS carries AU; the FX
    # product shipped VST3-only on the first pass, so its absence is a fact to
    # report, not a reason to fail the whole build.
    if [ -e "$FX_ART/AU/ErraSynth FX.component" ]; then
        copy_bundle "$FX_ART/AU/ErraSynth FX.component"  "$PKG/$FX_FOLDER" "ErraSynth FX.component"
        FX_BUNDLES+=("$PKG/$FX_FOLDER/ErraSynth FX.component")
    else
        bad "no AU for the FX product - Logic and GarageBand will not see it"
    fi
    copy_bundle "$FX_ART/Standalone/ErraSynth FX.app" "$PKG/$FX_FOLDER" "ErraSynth FX.app"
    FX_BUNDLES+=("$PKG/$FX_FOLDER/ErraSynth FX.vst3" "$PKG/$FX_FOLDER/ErraSynth FX.app")
    BUNDLES+=("${FX_BUNDLES[@]}")
fi

# The factory modules go beside each binary, not in the package root: the plugin
# asks the OS which file it was loaded from and looks for Modules/ next to it.
# On macOS that is Contents/MacOS/ inside every bundle.  One folder per module,
# copied whole, so a new kind of sidecar file needs no change here.
MODULE_COUNT=0
for bundle in "${BUNDLES[@]}"; do
    python3 -B "$HERE/tools/pack_module_kit.py" "$bundle/Contents/MacOS/ModuleKit"
done
if ls -d "$HERE/faust/out/"*/ >/dev/null 2>&1; then
    for bundle in "${BUNDLES[@]}"; do
        bin_dir="$bundle/Contents/MacOS"
        [ -d "$bin_dir" ] || continue
        mkdir -p "$bin_dir/Modules"
        cp -R "$HERE/faust/out/"*/ "$bin_dir/Modules/"
    done
    MODULE_COUNT="$(ls -d "$HERE/faust/out/"*/ 2>/dev/null | wc -l | tr -d ' ')"
    ok "$MODULE_COUNT factory module(s) into all ${#BUNDLES[@]} bundle(s)"
else
    printf '    note: no factory modules in faust/out/ - the build still works\n'
fi

# Stage the Python bridge on the three instrument copies only. Any final
# bundle signing must follow ALL resource writes, including this loop.
for bundle in "${SYNTH_BUNDLES[@]}"; do
    bridge="$bundle/Contents/Resources/AgentBridge"
    mkdir -p "$bundle/Contents/Resources"
    python3 -B "$HERE/tools/pack_agent_bridge.py" "$bundle/Contents/Resources/AgentBridge" \
        || die "AgentBridge packaging failed for $bundle"
    for script in errasynth_mcp.py errasynth_client.py agent_draft.py agent_feedback.py; do
        [ -s "$bridge/tools/$script" ] || die "Incomplete AgentBridge in $bundle: missing tools/$script"
    done
    ok "AgentBridge in $(basename "$bundle")"
done

mkdir -p "$PKG/licences"
copy_licence() {
    [ -f "$1" ] && cp "$1" "$PKG/licences/$2" && ok "licences/$2" \
                || printf '    missing licence: %s\n' "$1"
}
copy_licence "$HERE/LICENSE"                          "GPLv3.txt"
# Same reason as the Windows packer: JUCE's AGPLv3 text has to ship, not just a
# summary of it.
copy_licence "$HERE/LICENSE-AGPL-3.0.txt"             "AGPL-3.0.txt"
copy_licence "$HERE/NOTICE.md"                        "NOTICE.md"
copy_licence "$ROOT/JUCE/LICENSE.md"                  "JUCE-AGPLv3.md"
copy_licence "$HERE/resources/fonts/OFL.txt"          "OFL-1.1.txt"
copy_licence "$HERE/resources/fonts/Apache-2.0.txt"   "Apache-2.0.txt"
copy_licence "$HERE/third_party/wasmtime/LICENSE"     "wasmtime-Apache-2.0-LLVM-exception.txt"
copy_licence "$HERE/Source/third_party/zstd/LICENSE"  "zstd-BSD-Datadog.txt"
copy_licence "$HERE/Source/third_party/zstd/ZSTD_LICENSE" "zstd-BSD-Meta.txt"

# git is the first choice, but the archive this normally builds from carries no
# .git - pack-macos-source.sh writes .revision.txt for exactly this reason, so
# read it rather than stamping the build "unknown".
HASH="$(git -C "$HERE" rev-parse --short HEAD 2>/dev/null || true)"
if [ -z "$HASH" ] && [ -f "$ROOT/.revision.txt" ]; then
    HASH="$(awk '/^commit:/ { sub(/^commit:[[:space:]]*/, ""); print; exit }' "$ROOT/.revision.txt")"
fi
[ -n "$HASH" ] || HASH="unknown"

# awk, not `sed ... | head -1`: with `set -o pipefail` a head that closes the
# pipe early can fail the whole substitution and take the script down with it.
VERSION="$(awk '/^project\(ErraSynth VERSION/ {
                    sub(/^project\(ErraSynth VERSION[[:space:]]*/, "");
                    sub(/\).*$/, ""); print; exit }' "$HERE/CMakeLists.txt")"
[ -n "$VERSION" ] || VERSION="unknown"

if [ "$WITH_FX" = "1" ]; then
    PRODUCTS_LINE="ErraSynth + ErraSynth FX  (the FX bundles are in \"$FX_FOLDER/\")"
else
    PRODUCTS_LINE="ErraSynth only  (this build was made without --fx)"
fi

cat > "$PKG/VERSION.txt" <<EOF
ErraSynth - macOS test build
version:      $VERSION
git commit:   $HASH
built:        $(date '+%Y-%m-%d %H:%M')
architecture: $ARCH_TAG  ($(lipo -archs "$PKG/ErraSynth.vst3/Contents/MacOS/ErraSynth" 2>/dev/null || echo '?'))
products:     $PRODUCTS_LINE
signed:       NO - unsigned, unnotarised test build (see README.txt)
modules:      $MODULE_COUNT factory module(s), inside each bundle as
              Contents/MacOS/Modules/ - keep them there
AgentBridge:  instrument only, Contents/Resources/AgentBridge/tools/errasynth_mcp.py
LICENCES:     see licences/ and SOURCE.md
EOF

cat > "$PKG/README.txt" <<'EOF'
ErraSynth for macOS - how to install this
========================================

READ THIS FIRST
---------------
This build is NOT signed with an Apple developer certificate, and it is NOT
notarised. macOS will therefore refuse to load it until you clear one flag that
macOS itself put on the files when you downloaded them.

That is expected. It does not mean the build is broken, and it does not mean the
files are damaged. It is what every free plug-in that is not signed goes
through, and one command below clears it.

Note that "Open Anyway" in System Settings > Privacy & Security does NOT work
reliably for audio plug-ins - that button is for apps you double-click in
Finder, not for plug-ins a DAW loads. Use the command.

WHICH FILES GO WHERE
--------------------

ErraSynth.vst3        for Ableton Live, Reaper, Studio One, Cubase, Bitwig,
                      FL Studio and most other hosts.
                      Copy the WHOLE FOLDER (it is a bundle, not a file) to:

                          ~/Library/Audio/Plug-Ins/VST3/
                       or /Library/Audio/Plug-Ins/VST3/     (needs admin)

ErraSynth.component   for Logic Pro and GarageBand, which read Audio Units and
                      nothing else.  Copy to:

                          ~/Library/Audio/Plug-Ins/Components/
                       or /Library/Audio/Plug-Ins/Components/

ErraSynth.app         the standalone - no DAW needed.  Double-click it.
                      You can run it from anywhere, including this folder.

Tip: in Finder, use Go > Go to Folder and paste the path above. The Library
folder in your home directory is hidden by default, which is why it has to be
typed rather than clicked to.

THEN CLEAR THE QUARANTINE FLAG - ONCE PER FORMAT
-----------------------------------------------

Open Terminal (Applications > Utilities > Terminal) and paste the lines for the
formats you installed. Type your password when asked; it is not shown as you
type.

    # if you put them in /Library (all users)
    sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/VST3/ErraSynth.vst3
    sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/Components/ErraSynth.component

    # if you put them in ~/Library (just you) - no sudo, and note the leading /
    xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/ErraSynth.vst3
    xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/ErraSynth.component

    # the standalone, wherever you left it
    xattr -dr com.apple.quarantine /path/to/ErraSynth.app

Nothing inside the plug-in is modified - this removes a file-system tag that the
download added, and that is all.

FINALLY
-------

Restart your DAW (or rescan plug-ins in its preferences) and it will appear.

If it still does not show up, check that you copied the whole folder and not the
binary out of it, and that you used the folder for the right format - a .vst3 in
the Components folder will never be seen, and neither will a .component in the
VST3 folder.

EOF

# The FX product gets its own section, and only when it is actually in the zip.
# Unquoted heredoc so the AU lines can follow whether that bundle was built; the
# text has no other $ or ` in it on purpose.
if [ "$WITH_FX" = "1" ]; then
    if [ -e "$PKG/$FX_FOLDER/ErraSynth FX.component" ]; then
        FX_AU_WHERE='ErraSynth FX/ErraSynth FX.component   for Logic Pro and GarageBand.
                                       Copy to ~/Library/Audio/Plug-Ins/Components/
                                       (or /Library/Audio/Plug-Ins/Components/)'
        FX_AU_CMD='    xattr -dr com.apple.quarantine "$HOME/Library/Audio/Plug-Ins/Components/ErraSynth FX.component"'
    else
        FX_AU_WHERE='(no .component in this build - the FX product has no AU yet, so
                      Logic and GarageBand cannot load it; use the VST3)'
        FX_AU_CMD=''
    fi

cat >> "$PKG/README.txt" <<EOF

--------------------------------------------------------------------------
THIS PACKAGE ALSO CONTAINS THE FX PRODUCT
--------------------------------------------------------------------------
"$FX_FOLDER/" is the effect version: the same engine with the synth half cut
off, meant for an effect slot instead of an instrument slot. It is a separate
plug-in under its own name, so it sits beside the synth and does not replace it.
Install both, or only the one you want - they do not depend on each other.

  $FX_FOLDER/ErraSynth FX.vst3        for Live, Reaper, Cubase, Studio One,
                                      Bitwig, FL Studio. Copy to
                                      ~/Library/Audio/Plug-Ins/VST3/
                                      (or /Library/Audio/Plug-Ins/VST3/)

  $FX_AU_WHERE

  $FX_FOLDER/ErraSynth FX.app         the standalone effect - double-click it.

Then clear quarantine on it, same reasoning as above. Quoting matters here: both
paths have a space in them.

    xattr -dr com.apple.quarantine "\$HOME/Library/Audio/Plug-Ins/VST3/ErraSynth FX.vst3"
$FX_AU_CMD

EOF
fi

cat >> "$PKG/README.txt" <<'EOF'
WHERE YOUR OWN CONTENT LIVES
----------------------------

Loading the plugin once creates these, with no installer step:

  ~/Library/Application Support/ErraSynth/     settings and logs
  ~/Documents/ErraSynth/                       YOUR content - presets,
                                               wavetables, your own modules

Back up ~/Documents/ErraSynth. Nothing else here is worth keeping if you move
machine.

LICENSING
---------

ErraSynth is free software under the GNU GPL version 3. It embeds JUCE 8
(AGPLv3), is built on a fork of vital (GPLv3), and includes the fonts and
libraries listed in licences/.  See:

    licences/GPLv3.txt     ErraSynth itself
    licences/NOTICE.md     everything else, component by component
    SOURCE.md              where the source for this exact build comes from
EOF

cat > "$PKG/SOURCE.md" <<EOF
# Source for this build

ErraSynth is GPLv3 and JUCE 8 is AGPLv3. Both say that whoever receives these
binaries must also be able to get the source they were built from.

| | |
|---|---|
| project | ErraSynth $VERSION |
| commit | $HASH |
| built | $(date '+%Y-%m-%d %H:%M') |
| platform | macOS, $ARCH_TAG |

This is an **internal test build**, handed over directly rather than published.
Whoever gave it to you is required by the GPLv3 to make the corresponding source
available to you - ask them for the revision above.

## What the source alone still needs

Not committed to the repository, and needed to reproduce these binaries:

| Component | Why it is absent | Where to get it |
|---|---|---|
| vital (engine) | upstream, separate project | apply \`patches/vital-errasynth.patch\` with \`scripts/setup-vital.sh\` |
| JUCE 8.0.6 | vendored beside the project, not inside it | the project's JUCE copy - it carries a fork fix (e5c7e1a) |
| wasmtime $WT_VERSION static lib | \`*.a\` is gitignored, ~80 MB | \`third_party/wasmtime/README.md\` names the exact upstream release |
EOF

say "Packing the zip"
ZIP="$OUT_DIR/ErraSynth-macOS-$ARCH_TAG.zip"
rm -f "$ZIP"
ditto -c -k --sequesterRsrc --keepParent "$PKG" "$ZIP" \
    || die "ditto could not write $ZIP"
ok "$(basename "$ZIP"): $(du -h "$ZIP" | cut -f1)"

# ------------------------------------------------------------------ summary
say "Done"
printf '    package folder : %s\n' "$PKG"
printf '    zip to send back: %s\n\n' "$ZIP"
printf '    Both are in %s\n\n' "$OUT_DIR"
printf '\033[1mPLEASE SEND BACK\033[0m the whole out/ folder (or just the zip), and if\n'
printf 'anything in the log above looked like an error, that too.\n\n'
printf 'Nothing else on this machine was changed: the build tree is %s\n' "$BUILD_DIR"
printf 'and can be deleted at any time. Re-running this script is safe.\n'

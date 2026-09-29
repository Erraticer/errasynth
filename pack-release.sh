#!/usr/bin/env bash
# Collect release artefacts into releases/ErraSynth_v<version>_<hash>_<date>/
# Run AFTER a successful build (and optionally sync-build.sh). Never overwrites.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# Build tree: override with ERRA_BUILD_TREE for per-line worktrees, same
# convention as sync-build.sh (e.g. ERRA_BUILD_TREE="D:/osb-agent-preset").
ART="${ERRA_BUILD_TREE:-C:/osb}/ErraSynth_artefacts/Release"

VERSION=$(sed -n 's/^project(ErraSynth VERSION \(.*\))$/\1/p' "$ROOT/CMakeLists.txt" | head -1)
HASH=$(git -C "$ROOT" rev-parse --short HEAD)
BRANCH=$(git -C "$ROOT" rev-parse --abbrev-ref HEAD)
DATE=$(date +%Y-%m-%d)
# Which editor got built into these artefacts. Two builds of the same commit
# differ only by this, so the folder has to say which one it is or the two are
# indistinguishable a week later.
UI=$(grep -m1 '^ERRA_SYNTH_OFFICIAL_UI:' "$(dirname "$ART")/../CMakeCache.txt" 2>/dev/null \
     | sed 's/.*=//' || true)
case "${UI:-OFF}" in
  ON|1|TRUE|true) UI_TAG="_officialui" ;;
  *)              UI_TAG="" ;;
esac
DIR="$ROOT/releases/ErraSynth_v${VERSION}_${HASH}_${DATE}${UI_TAG}"

if [ -e "$DIR" ]; then
  echo "REFUSING to overwrite existing release folder:"
  echo "  $DIR"
  echo "(same version + commit + day built twice? delete the old folder yourself first)"
  exit 1
fi

for f in "$ART/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3" \
         "$ART/VST/ErraSynth.dll" "$ART/Standalone/ErraSynth.exe"; do
  [ -f "$f" ] || { echo "MISSING artefact: $f (build first)"; exit 1; }
done

mkdir -p "$DIR/VST3" "$DIR/VST" "$DIR/Standalone"
# VST3 ships as the bare DLL renamed (same form as the installed copy)
cp "$ART/VST3/ErraSynth.vst3/Contents/x86_64-win/ErraSynth.vst3" "$DIR/VST3/ErraSynth.vst3"
cp "$ART/VST/ErraSynth.dll"       "$DIR/VST/"
cp "$ART/Standalone/ErraSynth.exe" "$DIR/Standalone/"

BUILD_TIME=$(date "+%Y-%m-%d %H:%M")
cat > "$DIR/VERSION.txt" <<EOF
ErraSynth release
version:    $VERSION
git commit: $HASH ($BRANCH)
built:      $BUILD_TIME
EOF

cat > "$DIR/README.txt" <<'EOF'
ErraSynth - installation
========================

1. VST3/ErraSynth.vst3  ->  copy to:
   C:\Program Files\Common Files\VST3\

2. VST/ErraSynth.dll  ->  copy to your host's VST2 folder
   (FL Studio: Options > File settings > add the folder to the
   VST search path, then rescan)

3. Standalone/ErraSynth.exe  ->  run from anywhere, double-click to start.

First launch creates your content folders automatically:
  %APPDATA%\ErraSynth\     machine state (settings, logs)
  Documents\ErraSynth\     your content (Presets, Wavetables, Skins)
Saved presets and AI-browsed presets live in Documents\ErraSynth.

Optional: SETUP > LIBRARY lets you point at your Serum 1 / Serum 2 /
Vital preset folders so the AI page can browse and import from them.

AI page (bring your own key): any OpenAI-compatible endpoint works.
Enter the endpoint / model / API key on the AI tab; keys stay on your
machine. Everything the AI changes is applied immediately.
EOF

echo "Packed: $DIR"
ls -lR "$DIR"

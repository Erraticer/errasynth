#!/usr/bin/env bash
# Collect release artefacts into releases/ErraSynth_v<version>_<hash>_<date>/
# Run AFTER a successful build (and optionally sync-build.sh). Never overwrites.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ART="C:/osb/ErraSynth_artefacts/Release"

VERSION=$(sed -n 's/^project(ErraSynth VERSION \(.*\))$/\1/p' "$ROOT/CMakeLists.txt" | head -1)
HASH=$(git -C "$ROOT" rev-parse --short HEAD)
BRANCH=$(git -C "$ROOT" rev-parse --abbrev-ref HEAD)
DATE=$(date +%Y-%m-%d)
DIR="$ROOT/releases/ErraSynth_v${VERSION}_${HASH}_${DATE}"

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

AI page: any OpenAI-compatible endpoint works (a local llama.cpp
server or a cloud provider). Enter endpoint / model / API key on the
AI tab. Everything the AI changes is applied immediately.
EOF

echo "Packed: $DIR"
ls -lR "$DIR"

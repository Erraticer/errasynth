#!/usr/bin/env bash
# Use a clean repository and a fresh build directory outside it.
set -euo pipefail
umask 077
ulimit -c 0
[[ $(uname -sm) == 'Linux x86_64' && $EUID -ne 0 ]]
src=$(cd "$(dirname "$0")/../.." && pwd -P)
cd "$src"
if [[ -e .git ]]; then
    [[ -z "$(git status --porcelain --untracked-files=normal)" ]] || { echo "Use a clean checkout"; exit 2; }
    sha=$(git rev-parse HEAD)
    unset ERRA_PATCHED_SOURCE
else
    sha=$(cat SOURCE_REVISION)
    [[ "$sha" =~ ^[a-f0-9]{40}$ ]] && test -n "${ERRA_PATCHED_SOURCE:-}" || exit 2
    sha256sum --check --quiet SHA256SUMS
fi
export CC=clang CXX=clang++ CMAKE_BUILD_PARALLEL_LEVEL=2 GIT_TERMINAL_PROMPT=0
run=$(mktemp -d "${1:-/tmp}/erra-pilot.XXXXXXXX")
run=$(realpath "$run")
echo "Working directory $run"
[[ "$run/" != "$src/"* ]]
unset ERRA_MODULE_KIT_NPM_CACHE ERRA_WASMTIME_DIR JUCE_PATH VITAL_SRC
export HOME="$run/home" TMPDIR="$run/tmp" XDG_CONFIG_HOME="$run/config" XDG_CACHE_HOME="$run/cache" XDG_DATA_HOME="$run/data"
mkdir "$HOME" "$TMPDIR" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
tests=scripts/linux_smoke
python3 -I -B "$tests/kit_check.py" "$run/模块 test"
if ! xvfb-run -a python3 -I -B scripts/linux_first.py --output "$run" --jobs "${JOBS:-2}" --vst3 >"$run/build.log" 2>&1; then
    grep -E '(Stage:|error:|Error at |Error:|undefined reference|not found|Killed)' "$run/build.log" | cut -c1-340 | tail -n 14 || true
    tail -n 10 "$run/build.log" | cut -c1-300
    exit 1
fi
dirs=("$run"/erra-linux-*/)
[[ ${#dirs[@]} == 1 ]]
deps=${dirs[0]%/}
test -f "$deps/status.json"
if grep -Eq '^build (ErraPresetIndex|ErraSynth_VST|ErraSynthFX):' "$deps/build/build.ninja"; then exit 1; fi
cmake -S "$tests/tide" -B "$run/tide" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DJUCE_PATH="$deps/JUCE" -DWASMTIME_DIR="$deps/wasmtime" -DWASMTIME_LIB="$deps/wasmtime/lib/libwasmtime.a"
cmake --build "$run/tide" --target TideCheck
cmake -S "$tests/host" -B "$run/player" -G Ninja -DCMAKE_BUILD_TYPE=Release -DJUCE_PATH="$deps/JUCE"
cmake --build "$run/player" --target ErraLinuxHost
export ERRA_SMOKE_HOST="$run/player/ErraLinuxHost_artefacts/Release/ErraLinuxHost"
test -x "$ERRA_SMOKE_HOST"
bash "$tests/run-xvfb.sh" "$deps" both "$run"
python3 -I -B "$tests/candidate.py" "$run" "$sha"
check="$run/runtime"
mkdir "$check"
cp "$tests/linux_smoke.py" "$tests/portable.py" "$tests/sessions.py" "$check/"
cp "$ERRA_SMOKE_HOST" "$check/player"
cp "$run/tide/TideCheck_artefacts/Release/TideCheck" "$check/tide"
clang++ -std=c++17 -DNDEBUG -I "$deps/JUCE/modules/juce_audio_processors/format_types/VST3_SDK" \
    "$tests/vst3_load.cpp" -ldl -o "$check/vst3-load"
(
    cd "$check"
    hidden=()
    # Only the workflow's own disposable checkout and private build may be hidden.
    if [[ ${2:-} == --disposable-ci ]]; then
        [[ ${GITHUB_ACTIONS:-} == true && "$src" == "$RUNNER_TEMP"/pilot-src.* && "$run" == "$RUNNER_TEMP"/erra-pilot.* ]]
        hidden=("$src" "$deps")
        trap 'chmod 700 -- "${hidden[@]}"' EXIT
        chmod 000 -- "${hidden[@]}"
    fi
    timeout -k 15s 540s xvfb-run -a -s '-screen 0 1920x1080x24 -nolisten tcp' \
        python3 -I -B portable.py "$run/deliver" "${hidden[@]}"
)
cmake --build "$deps/build" --target ErraLinuxIndex ErraLiveDemoTest ErraAgentProbe ErraUpdateCheckProbe
printf '%s\n' '{"platform":"linux-x86_64","version":"0.4.32"}' > "$run/linux.json"
timeout -k 5s 40s xvfb-run -a "$deps/build/ErraUpdateCheckProbe" "$run/linux.json"
timeout -k 5s 40s xvfb-run -a "$deps/build/ErraAgentProbe" --posix-agent
timeout -k 10s 600s xvfb-run -a python3 -I -B "$tests/regression.py" "$deps/build" "$run"
echo "Verified local archive in $run/deliver"

#!/usr/bin/env bash
# Usage from the repository root: bash scripts/linux_ports/run.sh x86_64 (or aarch64).
set -euo pipefail
umask 077
arch=${1:?expected x86_64 or aarch64}
case "$arch" in x86_64|aarch64) ;; *) exit 2 ;; esac
test "$(uname -sm)" = "Linux $arch"
test "$(getconf LONG_BIT)" = 64
root=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d "${RUNNER_TEMP:-/tmp}/erra-linux.XXXXXXXX")
echo "Temporary build: $scratch"
cd "$scratch"
export HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_CACHE_HOME="$scratch/cache"
export XDG_DATA_HOME="$scratch/data" XDG_STATE_HOME="$scratch/state" XDG_RUNTIME_DIR="$scratch/runtime"
mkdir "$HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"
export CC=clang CXX=clang++ CMAKE_BUILD_PARALLEL_LEVEL=2
export GIT_TERMINAL_PROMPT=0 GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null GIT_ALLOW_PROTOCOL=https
export PYTHONDONTWRITEBYTECODE=1
ulimit -c 0
ulimit -s 32768
stage=inputs
trap 'echo "FAILED stage=$stage arch=$arch line=$LINENO" >&2' ERR
ports="$root/scripts/linux_ports"
python3 -u "$ports/prepare.py" "$arch" "$scratch/deps"

stage=configure
cmake -S "$root" -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
  -DJUCE_PATH="$scratch/deps/JUCE" -DVITAL_SRC="$scratch/deps/vital" \
  -DERRA_WASMTIME_DIR="$scratch/deps/wasmtime" -DPython3_EXECUTABLE="$(command -v python3)" \
  -DERRA_FX_PLUGIN=ON -DERRA_BUILD_VST2=OFF -DERRA_FX_PROBE=OFF
stage=wasmtime
cmake --build build --target ErraPortsWasm
./build/ErraPortsWasm
stage=fxp
cmake --build build --target ErraPortsFxp
mkdir wav
(cd wav && python3 "$ports/audio.py" "$scratch/build/ErraPortsFxp")
stage=phaser
cmake --build build --target ErraSynthFilters ErraSynthDsp
test "$(find build -name phaser_filter.cpp.o -type f | wc -l)" -ge 1
test "$(find build -name phaser.cpp.o -type f | wc -l)" -ge 1
echo "PASS phaser and phaser_filter"
stage=fx-stream
cmake --build build --target ErraFxStreamTest
timeout 180s xvfb-run -a ./build/ErraFxStreamTest | tee fx.log
grep -Fxq 'PASS two-sample bypass latency across odd blocks and host resets' fx.log
grep -Fxq 'PASS FX oversampling on prepare and project reload' fx.log
grep -Fxq 'PASS FX stream reset and uninterrupted tails' fx.log
stage=products
xvfb-run -a cmake --build build --target ErraSynth_Standalone ErraSynth_VST3 ErraSynthFX_Standalone ErraSynthFX_VST3
stage=inspect
python3 "$ports/inspect_build.py" "$arch" build
echo "PASS Linux ports $arch"

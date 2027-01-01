#!/usr/bin/env bash
# From a clean Linux x86_64 GNU directory. No network or system installation.
set -euo pipefail
if [[ $# != 2 ]]; then echo 'Usage: bash rebuild-wasmtime.sh wasmtime-v49.0.1-src.tar.gz NEW_DIR' >&2; exit 2; fi
src=$(realpath -- "$1")
[[ $(uname -s) == Linux && $(uname -m) == x86_64 ]]
for cmd in rustc cargo cmake ninja cc c++ tar sha256sum ar; do command -v "$cmd" >/dev/null; done
[[ $(sha256sum < "$src" | cut -d ' ' -f1) == 147eef284463082a854138e294df5cd48aef46ee3d9b6b5adb8de482127377c3 ]]
mkdir -- "$2"
cd -- "$2"
work=$PWD
export CARGO_HOME="$work/cargo" CARGO_NET_OFFLINE=true
unset CARGO_TARGET_DIR CARGO_ENCODED_RUSTFLAGS
rustc --version --verbose | tee toolchain.txt
cargo --version >>toolchain.txt
cmake --version >>toolchain.txt
ninja --version >>toolchain.txt
tar --no-same-owner -xzf "$src"
cd wasmtime-v49.0.1-src
test -d vendor && test -f .cargo/config.toml
export CARGO_PROFILE_RELEASE_STRIP=debuginfo CARGO_PROFILE_RELEASE_PANIC=abort
export CARGO_PROFILE_RELEASE_LTO=true RUSTFLAGS='-C force-unwind-tables'
target=x86_64-unknown-linux-gnu
cargo metadata --offline --locked --format-version 1 --filter-platform "$target" > "$work/metadata.json"
cmake -G Ninja -S crates/c-api -B "$work/build" \
  -DCMAKE_BUILD_TYPE=Release -DWASMTIME_TARGET="$target" \
  -DWASMTIME_USER_CARGO_BUILD_OPTIONS:STRING=--frozen \
  -DCMAKE_INSTALL_PREFIX="$work/c-api" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build "$work/build" --target install --verbose 2>&1 | tee "$work/build.log"
cd "$work/c-api"
grep -F '#define WASMTIME_VERSION "49.0.1"' include/wasmtime.h
grep -F '#define WASMTIME_FEATURE_CRANELIFT' include/wasmtime/conf.h
ar t lib/libwasmtime.a > "$work/objects.txt"
sha256sum lib/libwasmtime.a | tee "$work/rebuilt.sha256"
echo 'Independent build. Compare the results without substituting the official archive.'

#!/usr/bin/env bash
# ErraSynth full source kit. Can run at the kit root or in opensynth/.
set -euo pipefail
cd "$(dirname "$0")"
if [ -f CMakeLists.txt ]; then cd ..; fi
root="$PWD"
mkdir -p "$root/runs"
run="$(mktemp -d "$root/runs/mac-XXXXXXXX")"
mkdir "$run/report"
finish() {
    rc=$?
    trap - EXIT
    printf 'exit=%s\n' "$rc" > "$run/report/status.txt"
    if [ ! -s "$run/report/summary.json" ]; then
        printf '{"schema":1,"result":"failed","failed_stage":"toolchain","reason":"No Python summary, see build.log","exit":%s}\n' "$rc" > "$run/report/summary.json"
    fi
    if tar -czf "$run/report.tar.gz" -C "$run" report; then
        echo "Local report (review paths before sharing): $run/report.tar.gz"
    else
        echo "Report archive failed; see $run/report/" >&2
        exit 1
    fi
    exit "$rc"
}
trap finish EXIT
(
    set -e
    uname -sm
    if [ "$(uname -s)" = Darwin ]; then
        sw_vers
        if ! command -v python3 >/dev/null; then echo 'Need Python 3.10+'; exit 2; fi
        py=python3
    else
        py=python
    fi
    "$py" -B -u opensynth/scripts/mac_build.py "$run" "$@"
) 2>&1 | tee "$run/report/build.log"

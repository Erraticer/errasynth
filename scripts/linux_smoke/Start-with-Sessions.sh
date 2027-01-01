#!/bin/sh
# ErraSynth Linux Pilot. Keep saved preferences and existing content roots.
set -eu
root=$(CDPATH= cd -P -- "$(dirname -- "$0")" && pwd)
if [ ! -d "$root/Sessions/Presets/ErraSynth Sessions" ] || [ ! -x "$root/Standalone/ErraSynth" ]; then
    printf '%s\n' 'Extract the entire ErraSynth package to a new writable folder and try again.' >&2
    exit 1
fi
export ERRA_SYNTH_CONTENT_DIR="${ERRA_SYNTH_CONTENT_DIR:-$root/Sessions}"
exec "$root/Standalone/ErraSynth" "$@"

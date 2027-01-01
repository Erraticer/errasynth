#!/usr/bin/env bash
# Build a complete, private worktree kit only. Never unpack over an old tree.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
py=python3
case "$(uname -s)" in MINGW*|MSYS*) py=python ;; esac
exec "$py" -B "$here/scripts/mac_pack.py" "$@"

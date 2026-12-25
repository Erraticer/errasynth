#!/usr/bin/env bash
set -euo pipefail
umask 077
if [[ $# -lt 1 || $# -gt 3 ]]; then
  echo 'Usage from project root: bash run-xvfb.sh BUILD_RUN [solo|both|vst3] [REPORT_PARENT]' >&2
  exit 2
fi
[[ $(uname -sm) == 'Linux x86_64' ]] || { echo 'Requires Linux x86_64' >&2; exit 2; }
scope=${2:-solo}
report_parent=${3:-"$1"}
case "$scope" in
  solo|both|vst3) ;;
  *) echo 'Choose solo, both or vst3' >&2; exit 2 ;;
esac
for tool in Xvfb xauth xvfb-run xwininfo xprop python3 timeout; do
  command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 2; }
done
here=$(cd "$(dirname "$0")" && pwd)
[[ -f "$1/status.json" && -f tools/errasynth_client.py ]] || { echo 'Check build directory and project root' >&2; exit 2; }
ulimit -c 0
export LIBGL_ALWAYS_SOFTWARE=1
export ERRA_SMOKE_NULL_PCM=1
exec timeout -k 15s 420s xvfb-run -a -s '-screen 0 1920x1080x24 -nolisten tcp' \
  python3 -I -B "$here/linux_smoke.py" "$1" --scope "$scope" --output "$report_parent"

# ErraSynth worktree environment setup — run once per machine, and again whenever
# a new task line is added under the multi-workspace layout.
#
# Why this exists
# ---------------
# CMakeLists.txt resolves two things *relative to the worktree's parent directory*:
#   ${CMAKE_CURRENT_SOURCE_DIR}/../JUCE   -> CMAKE_MODULE_PATH + the JUCE module dirs
#   $ROOT/../vital-src                    -> used by scripts/regen-vital-patch.sh
# Under git worktrees every line lives in  D:\errasynth-ws\<line>,  so the shared
# parent  D:\errasynth-ws  needs  JUCE\  and  vital-src\  junctions pointing at the
# single shared checkouts.  Miss them and cmake configure dies before it starts.
#
# Junctions (not copies) so all lines share one JUCE / vital-src, which is what
# the "vendor + patch" discipline assumes: there is exactly one upstream tree.
#
# Usage
# -----
#   powershell -ExecutionPolicy Bypass -File scripts\setup-worktree-env.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\setup-worktree-env.ps1 -Root D:\errasynth-ws
#
# Idempotent: existing junctions are left alone, only missing ones are created.
param(
  [string]$Root = "D:\errasynth-ws",
  [string]$JUCE = "",
  [string]$VitalSrc = ""
)

function New-Junction($link, $target) {
  if (Test-Path $link) {
    $item = Get-Item $link -Force -ErrorAction SilentlyContinue
    if ($item -and $item.LinkType -eq "Junction") {
      "  exists : $link"
      return
    }
    "  WARN   : $link exists but is not a junction -- left untouched, inspect manually"
    return
  }
  if (-not (Test-Path $target)) {
    "  MISSING: $target -- cannot create $link"
    return
  }
  New-Item -ItemType Junction -Path $link -Target $target | Out-Null
  "  created: $link -> $target"
}

# --- locate the shared checkout (the main worktree) --------------------------
$repo = (Resolve-Path "$PSScriptRoot\..").Path
$shared = Split-Path $repo -Parent                       # ...\serum-synth
if (-not $JUCE)     { $JUCE     = Join-Path $shared "JUCE" }
if (-not $VitalSrc) { $VitalSrc = Join-Path $shared "vital-src" }

"=== worktree env ==="
"root     = $Root"
"shared   = $shared"
if (-not (Test-Path $Root)) { New-Item -ItemType Directory -Path $Root | Out-Null }
New-Junction (Join-Path $Root "JUCE")      $JUCE
New-Junction (Join-Path $Root "vital-src") $VitalSrc
"done."

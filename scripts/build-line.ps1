# ErraSynth per-line build script (multi-workspace safe)
# Replaces the legacy workspace-local _build.ps1 (which hardcoded C:\osb and
# the 2026-09-24 workspace log path). See BRANCHES.md in the master workspace.
#
# Usage (from any worktree):
#   powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1              # build (auto-configures on first run)
#   powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1 -Configure   # force reconfigure
#   powershell -ExecutionPolicy Bypass -File scripts\build-line.ps1 -BuildTree D:\osb-mine
#
# Build tree defaults to C:\osb for main, D:\osb-<branchname> for any ws/* branch.
# Acceptance rule unchanged: tail -1 _build.txt must be exit=0, no "error C"/"LNK".
param(
  [string]$BuildTree = "",
  [string]$Log = "",
  [string]$Target = "ErraSynth_All",
  [int]$Jobs = 8,
  [switch]$Configure
)

$repo = (Resolve-Path "$PSScriptRoot\..").Path

if (-not $BuildTree) {
  $branch = & git -C $repo rev-parse --abbrev-ref HEAD 2>$null
  if (-not $branch) { $branch = "main" }
  $safe = ($branch -replace "[^A-Za-z0-9._-]", "_")
  if ($safe -eq "main") { $BuildTree = "C:\osb" } else { $BuildTree = "D:\osb-$safe" }
}
if (-not $Log) { $Log = Join-Path $repo "_build.txt" }

# --- toolchain env (identical to legacy _build.ps1; machine-wide constants) ---
$msvc = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207"
$sdk  = "C:\Program Files (x86)\Windows Kits\10"
$sdkv = "10.0.26100.0"
$env:INCLUDE = "$msvc\include;$sdk\Include\$sdkv\ucrt;$sdk\Include\$sdkv\shared;$sdk\Include\$sdkv\um;$sdk\Include\$sdkv\winrt;$sdk\Include\$sdkv\cppwinrt"
$env:LIB     = "$msvc\lib\x64;$sdk\Lib\$sdkv\ucrt\x64;$sdk\Lib\$sdkv\um\x64"
# rc.exe and mt.exe live in the SDK's bin, not MSVC's.  Without this a cold
# configure dies with
#   RC Pass 1: command "rc /fo ..." failed  --rc=rc --mt=CMAKE_MT-NOTFOUND
# which reads like a broken toolchain but is just a missing directory on PATH.
# (merged from ws/module-api a0f9a4e)
$env:PATH    = "$msvc\bin\Hostx64\x64;$sdk\bin\$sdkv\x64;$env:PATH"
# Toolchain is resolved from the current user profile so the script works on any
# Windows account. Override with ERRA_TOOLS when cmake/ninja live elsewhere.
$tools = Join-Path $env:USERPROFILE ".workbuddy\binaries\python\envs\default\Scripts"
if ($env:ERRA_TOOLS) { $tools = $env:ERRA_TOOLS }
$ninja = Join-Path $tools "ninja.exe"
$cmake = Join-Path $tools "cmake.exe"
# ninja has to be on PATH for the *first* configure of a build tree: cmake -G Ninja
# looks it up there, and -DCMAKE_MAKE_PROGRAM is only cached after a configure has
# already succeeded.  Without this, a brand-new worktree dies with
#   CMake was unable to find a build program corresponding to "Ninja"
# and then two misleading "CMAKE_CXX_COMPILER not set" lines.  Existing trees
# never hit it - their cache already holds the path - which is why it stayed
# hidden until the first line that needed a cold tree. (2026-10-24, ws/mascot)
$env:PATH    = "$tools;$env:PATH"

"=== build-line ==="    | Out-File -Encoding ascii $Log
"repo      = $repo"     | Out-File -Append -Encoding ascii $Log
"buildtree = $BuildTree" | Out-File -Append -Encoding ascii $Log
"target    = $Target"   | Out-File -Append -Encoding ascii $Log
# A build tree can be configured for two products (docs/AGENT_PITFALLS.md §19):
# ErraSynth_All and ErraSynthFX_All are independent, so the log has to say which
# cache switches were in force or a later reader cannot tell what this build
# contained. Read before configure on purpose - this is the state the build runs
# with, and a fresh tree simply has no cache yet.
$cacheFile = Join-Path $BuildTree "CMakeCache.txt"
if (Test-Path $cacheFile) {
  $fxLines = @(Select-String -LiteralPath $cacheFile -Pattern '^ERRA_FX_(PLUGIN|PROBE):BOOL=' |
               ForEach-Object { $_.Line })
  if ($fxLines.Count -eq 0) {
    "fxoptions = (absent - synth only)" | Out-File -Append -Encoding ascii $Log
  } else {
    foreach ($l in $fxLines) { "fxoptions = $l" | Out-File -Append -Encoding ascii $Log }
  }
} else {
  "fxoptions = (no cache yet - first configure)" | Out-File -Append -Encoding ascii $Log
}
"cl=" + (Get-Command cl.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source) | Out-File -Append -Encoding ascii $Log
""                      | Out-File -Append -Encoding ascii $Log

# --- stop running plugin instances (artefact files get locked) ---
# By PATH, not by image name. `ErraSynth.exe` is also the name of the copy
# installed under D:\errasynth; `Stop-Process` on the bare name takes that
# instance down with the build, while the build only needs the artefact it is
# about to relink. 2026-10-11: that killed a live installed instance twice.
# Anything whose Path cannot be read is left alone -- not killing is the safe
# direction here. Same rule on the Python side: tools/erra_procs.py.
$artefactRoot = (Join-Path $BuildTree "ErraSynth_artefacts").ToLower()
$stale = @()
foreach ($p in @(Get-Process ErraSynth -ErrorAction SilentlyContinue)) {
  $exePath = $null
  try { $exePath = $p.Path } catch { }
  if (-not $exePath) {
    "stoplk: pid=$($p.Id) kept (path unreadable)" | Out-File -Append -Encoding ascii $Log
    continue
  }
  if ($exePath.ToLower().StartsWith($artefactRoot)) {
    $stale += $p
  } else {
    "stoplk: pid=$($p.Id) kept (not in $artefactRoot): $exePath" | Out-File -Append -Encoding ascii $Log
  }
}
if ($stale.Count -eq 0) {
  "stoplk: no instance running out of $artefactRoot" | Out-File -Append -Encoding ascii $Log
} else {
  foreach ($p in $stale) { "stoplk: pid=$($p.Id) killed: $($p.Path)" | Out-File -Append -Encoding ascii $Log }
}
$stale | Stop-Process -Force
Start-Sleep -Seconds 2

# --- configure if requested or if build tree does not exist yet ---
if ($Configure -or -not (Test-Path (Join-Path $BuildTree "build.ninja"))) {
  "configure: cmake -G Ninja -S $repo -B $BuildTree -DCMAKE_BUILD_TYPE=Release" | Out-File -Append -Encoding ascii $Log
  & $cmake -G Ninja -S $repo -B $BuildTree -DCMAKE_BUILD_TYPE=Release *>&1 | Out-File -Append -Encoding ascii $Log
  if ($LASTEXITCODE -ne 0) {
    "exit=$LASTEXITCODE (configure)" | Out-File -Append -Encoding ascii $Log
    exit $LASTEXITCODE
  }
}

# --- build ---
# ErraSynthBinaryData first. This is NOT a missing-dependency workaround:
# CMakeLists.txt already declares the edge twice --
#   :386  add_dependencies(${name} ErraSynthBinaryData)   (in erra_add_engine_library)
#   :478  target_link_libraries(ErraSynth ... ErraSynthBinaryData)
# and build.ninja carries the resulting `cmake_object_order_depends_target_*`
# phony. So on a configured tree ninja builds the resource blob on its own and
# this step is a no-op. It is kept explicit because it (a) breaks the run into
# "resources" and "code" when something goes wrong, so a skin/wavetable failure
# reports `binarydata exit=N` instead of being buried among ~125 object builds,
# and (b) makes the resource step visible in the log.
& $ninja -j $Jobs -C $BuildTree ErraSynthBinaryData *>&1 | Out-File -Append -Encoding ascii $Log
$binaryDataExit = $LASTEXITCODE
"binarydata exit=$binaryDataExit" | Out-File -Append -Encoding ascii $Log
if ($binaryDataExit -ne 0) { exit $binaryDataExit }

& $ninja -j $Jobs -C $BuildTree $Target *>&1 | Out-File -Append -Encoding ascii $Log
$buildExit = $LASTEXITCODE
"exit=$buildExit" | Out-File -Append -Encoding ascii $Log
exit $buildExit

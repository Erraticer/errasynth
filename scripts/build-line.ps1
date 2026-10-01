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
# rc.exe and mt.exe live in the SDK's bin, not MSVC's.  The legacy _build.ps1 did
# not add this and only worked because the caller's shell already had it (a VS
# Developer prompt, or a session that inherited one).  Run from a plain
# PowerShell and CMake's compiler test dies with
#   RC Pass 1: command "rc /fo ..." failed  --rc=rc --mt=CMAKE_MT-NOTFOUND
# which reads like a broken toolchain but is just a missing directory on PATH.
$env:PATH    = "$msvc\bin\Hostx64\x64;$sdk\bin\$sdkv\x64;$env:PATH"
$tools = "C:\Users\weixi\.workbuddy\binaries\python\envs\default\Scripts"
$ninja = Join-Path $tools "ninja.exe"
$cmake = Join-Path $tools "cmake.exe"

"=== build-line ==="    | Out-File -Encoding ascii $Log
"repo      = $repo"     | Out-File -Append -Encoding ascii $Log
"buildtree = $BuildTree" | Out-File -Append -Encoding ascii $Log
"cl=" + (Get-Command cl.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source) | Out-File -Append -Encoding ascii $Log
""                      | Out-File -Append -Encoding ascii $Log

# --- stop running plugin instances (artefact files get locked) ---
Get-Process ErraSynth -ErrorAction SilentlyContinue | Stop-Process -Force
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
# `-j $Jobs` must keep that space.  PowerShell 5.1 passes the unquoted token
# `-j$Jobs` to a native exe with the variable swallowed, i.e. ninja receives a
# bare `-j` and answers "ninja: fatal: invalid -j parameter" -- which reads like
# a bad job count but is an argument-passing quirk.  The legacy _build.ps1 never
# hit this because it wrote the literal `-j8`; parameterizing it exposed it.
& $ninja -j $Jobs -C $BuildTree $Target *>&1 | Out-File -Append -Encoding ascii $Log
"exit=$LASTEXITCODE" | Out-File -Append -Encoding ascii $Log
exit $LASTEXITCODE

# Can continuous sound be cut into a kit anyway - and what does "anyway" give?
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\slice_force_test.ps1
#     powershell ... -File tools\slice_force_test.ps1 -BuildTree D:\osb-ws_sampler
#
# Same bargain as tools/zone_drag_test.ps1: no build tree of its own, no port, no
# running instance - it compiles the code under test against the engine's
# headers, links the archives a build has already made, and runs.
#
# It compiles Source\Slicer.cpp into the test rather than measuring the archive's
# copy, for the reason zone_table_test.ps1's header spells out: a probe that
# measures whatever was last *built* cannot see a change that has not been built.
# Slicer.cpp is juce_audio_basics + juce_dsp only - no processor, no window - so
# the detector can be measured with synthetic material alone, which is also the
# only way to get a 280-cut selection on demand.
#
# -BuildTree defaults to the same rule scripts/build-line.ps1 uses (C:\osb on
# main, D:\osb-<branch> on a ws/* branch), so the archives belong to this line.
param(
  [string]$BuildTree = ""
)

$ErrorActionPreference = 'Continue'

$root = Split-Path -Parent $PSScriptRoot          # the repo root
$log  = "$PSScriptRoot\slice_force_test.txt"
$tmp  = "$PSScriptRoot\slice_force_test_obj"
$exe  = "$PSScriptRoot\slice_force_test.exe"

if (-not $BuildTree) {
    $branch = & git -C $root rev-parse --abbrev-ref HEAD 2>$null
    if (-not $branch) { $branch = "main" }
    $safe = ($branch -replace "[^A-Za-z0-9._-]", "_")
    if ($safe -eq "main") { $BuildTree = "C:\osb" } else { $BuildTree = "D:\osb-$safe" }
}

if (-not (Test-Path (Join-Path $root 'Source\Slicer.cpp'))) {
    Write-Output "ABORT: no Source\Slicer.cpp above $PSScriptRoot"
    exit 1
}
if (-not (Test-Path (Join-Path $BuildTree 'ErraSynthData.lib'))) {
    Write-Output "ABORT: no built engine archives in $BuildTree"
    Write-Output "       this test links them rather than rebuilding; run"
    Write-Output "       scripts\build-line.ps1 -BuildTree $BuildTree once first"
    exit 1
}

$msvc = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207"
$sdk  = "C:\Program Files (x86)\Windows Kits\10"
$sdkv = "10.0.26100.0"

$env:INCLUDE = "$msvc\include;$sdk\Include\$sdkv\ucrt;$sdk\Include\$sdkv\shared;$sdk\Include\$sdkv\um;$sdk\Include\$sdkv\winrt;$sdk\Include\$sdkv\cppwinrt"
$env:LIB     = "$msvc\lib\x64;$sdk\Lib\$sdkv\ucrt\x64;$sdk\Lib\$sdkv\um\x64"
$env:PATH    = "$msvc\bin\Hostx64\x64;$sdk\bin\$sdkv\x64;$env:PATH"

if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
New-Item -ItemType Directory -Path $tmp | Out-Null
if (Test-Path $exe) { Remove-Item -Force $exe }

$juce = Join-Path $root '..\JUCE\modules'
$osb  = $BuildTree

$includes = @(
    (Join-Path $root 'Source'),
    $juce,
    "$osb\juce_binarydata_ErraSynthBinaryData\JuceLibraryCode"
) | ForEach-Object { "/I" + $_ }

$defines = @(
    'JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1',
    'JUCE_MODULE_AVAILABLE_juce_audio_basics=1',
    'JUCE_MODULE_AVAILABLE_juce_core=1',
    'JUCE_MODULE_AVAILABLE_juce_dsp=1',
    'JUCE_MODULE_AVAILABLE_juce_events=1',
    'NDEBUG=1',
    'NO_AUTH=1',
    '_NDEBUG=1',
    '__SSE2__=1'
) | ForEach-Object { "/D" + $_ }

$libs = @(
    # Same list zone_drag_test.ps1 links. The JUCE module objects live inside
    # these archives rather than in a juce_*.lib of their own, which is why a
    # probe that only named ErraSynthData.lib failed to resolve juce::String.
    "$osb\ErraSynth_artefacts\Release\ErraSynth_SharedCode.lib",
    "$osb\ErraSynthEngine.lib",
    "$osb\ErraSynthProducers.lib",
    "$osb\ErraSynthModulators.lib",
    "$osb\ErraSynthDsp.lib",
    "$osb\ErraSynthFilters.lib",
    "$osb\ErraSynthData.lib",
    "$osb\ErraSynthBinaryData.lib",
    (Join-Path $root 'third_party\wasmtime\lib\wasmtime.lib'),
    'ws2_32.lib','advapi32.lib','userenv.lib','ntdll.lib','shell32.lib','ole32.lib',
    'bcrypt.lib','sapi.lib','kernel32.lib','user32.lib','gdi32.lib','winspool.lib',
    'oleaut32.lib','uuid.lib','comdlg32.lib'
)

$src = @(
    (Resolve-Path "$PSScriptRoot\slice_force_test.cpp").Path,
    (Resolve-Path "$root\Source\Slicer.cpp").Path
)

"=== compile + link ===" | Out-File -Encoding ascii $log
# source first, then /link and everything that belongs to the linker - cl.exe
# stops parsing compiler options at /link and a source after it is a link error.
& cl.exe /nologo /std:c++17 /EHsc /O2 /Ob2 /MD /utf-8 /W3 `
    $defines $includes `
    /Fo"$tmp\" /Fe"$exe" `
    $src `
    /link /SUBSYSTEM:CONSOLE /IGNORE:4099 $libs *>&1 |
    Out-File -Append -Encoding ascii $log
"cl exit=$LASTEXITCODE" | Out-File -Append -Encoding ascii $log

if ($LASTEXITCODE -ne 0 -or -not (Test-Path $exe)) {
    Write-Output "COMPILE/LINK FAILED - see $log"
    Get-Content $log | Select-Object -Last 40
    exit 1
}

"" | Out-File -Append -Encoding ascii $log
"=== run ===" | Out-File -Append -Encoding ascii $log
& $exe *>&1 | Out-File -Append -Encoding ascii $log
$code = $LASTEXITCODE
"run exit=$code" | Out-File -Append -Encoding ascii $log

Get-Content $log | Select-Object -Last 60
exit $code

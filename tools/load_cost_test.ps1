# What does one zone cost to load - memory and time - so "would streaming help?"
# has a denominator instead of a guess.
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\load_cost_test.ps1
#     powershell ... -File tools\load_cost_test.ps1 -BuildTree D:\osb-ws_sampler
#
# Same bargain as tools/zone_test.ps1: no build tree of its own, no port, no
# running instance. It compiles the engine's sample_source.cpp into the test and
# links the archives a build has already made, so what it measures is the code
# in D:\vital rather than whatever was last archived.
#
# Output is a table per configuration: elapsed, ms/zone, MB held, MB/zone and
# the implied bytes per source frame. The last column is the one to read - the
# pyramid's cost is a property of the code, so it should come out the same at 8
# zones and at 128, and close to the 32 B/frame the structure predicts. If it
# grows with the zone count, something is copying that should not be.
param(
  [string]$BuildTree = ""
)

$ErrorActionPreference = 'Continue'

$root = Split-Path -Parent $PSScriptRoot          # the repo root
$log  = "$PSScriptRoot\load_cost_test.txt"
$tmp  = "$PSScriptRoot\load_cost_test_obj"
$exe  = "$PSScriptRoot\load_cost_test.exe"

if (-not $BuildTree) {
    $branch = & git -C $root rev-parse --abbrev-ref HEAD 2>$null
    if (-not $branch) { $branch = "main" }
    $safe = ($branch -replace "[^A-Za-z0-9._-]", "_")
    if ($safe -eq "main") { $BuildTree = "C:\osb" } else { $BuildTree = "D:\osb-$safe" }
}

if (-not (Test-Path (Join-Path $root 'docs\SAMPLER_ZONE_PLAN.md'))) {
    Write-Output "ABORT: no _notes/docs/SAMPLER_ZONE_PLAN.md above $PSScriptRoot"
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

$vital  = 'D:\vital'
$juce   = Join-Path $root '..\JUCE\modules'
$osb    = $BuildTree

$includes = @(
    (Join-Path $root 'Source'),
    (Join-Path $root 'Source\vital_compat'),
    "$vital\src",
    "$vital\src\common",
    "$vital\src\synthesis",
    "$vital\src\plugin",
    "$vital\third_party",
    "$osb\agent_knowledge",
    "$vital\src\common\wavetable",
    "$vital\src\synthesis\effects",
    "$vital\src\synthesis\effects_engine",
    "$vital\src\synthesis\filters",
    "$vital\src\synthesis\framework",
    "$vital\src\synthesis\lookups",
    "$vital\src\synthesis\modulators",
    "$vital\src\synthesis\modules",
    "$vital\src\synthesis\producers",
    "$vital\src\synthesis\synth_engine",
    "$vital\src\synthesis\utilities",
    $juce,
    "$osb\juce_binarydata_ErraSynthBinaryData\JuceLibraryCode"
) | ForEach-Object { "/I" + $_ }

$defines = @(
    'JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1',
    'JUCE_MODULE_AVAILABLE_juce_audio_basics=1',
    'JUCE_MODULE_AVAILABLE_juce_audio_devices=1',
    'JUCE_MODULE_AVAILABLE_juce_audio_formats=1',
    'JUCE_MODULE_AVAILABLE_juce_audio_processors=1',
    'JUCE_MODULE_AVAILABLE_juce_audio_utils=1',
    'JUCE_MODULE_AVAILABLE_juce_core=1',
    'JUCE_MODULE_AVAILABLE_juce_data_structures=1',
    'JUCE_MODULE_AVAILABLE_juce_dsp=1',
    'JUCE_MODULE_AVAILABLE_juce_events=1',
    'JUCE_MODULE_AVAILABLE_juce_graphics=1',
    'JUCE_MODULE_AVAILABLE_juce_gui_basics=1',
    'JUCE_MODULE_AVAILABLE_juce_gui_extra=1',
    'JUCE_MODULE_AVAILABLE_juce_opengl=1',
    'NDEBUG=1',
    'NO_AUTH=1',
    '_NDEBUG=1',
    '__SSE2__=1'
) | ForEach-Object { "/D" + $_ }

$libs = @(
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
    (Resolve-Path "$PSScriptRoot\load_cost_test.cpp").Path,
    "$vital\src\synthesis\producers\sample_source.cpp"
)

"=== compile + link ===" | Out-File -Encoding ascii $log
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

Get-Content $log | Select-Object -Last 80
exit $code

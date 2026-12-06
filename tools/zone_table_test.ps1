# Does a preset carry the whole zone table, and does an old preset still read?
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_table_test.ps1
#     powershell ... -File tools\zone_table_test.ps1 -BuildTree D:\osb-ws_sampler
#
# Same bargain as tools/zone_test.ps1: no build tree of its own, no port, no
# running instance - it compiles one .cpp against the engine's headers, links
# the archives a build has already made, and runs. The one difference, and the
# reason this script exists separately:
#
#     it compiles D:\vital\src\synthesis\producers\sample_source.cpp into the
#     test as well.
#
# zone_test.ps1 links ErraSynthProducers.lib and nothing else, so it measures
# whatever was last *built*. That is right for behaviour that has not changed
# since the build, and wrong for a change that has - 2026-10-27 the first run of
# zone_reload_test reported FAIL with the fix already applied, because the fix
# was in the source and not in the archive. Adding the TU to the compile line
# puts the obj first; the linker then has no reason to pull that member out of
# the .lib, and every other producers symbol still comes from it. If that ever
# stops being true the symptom is LNK2005 on a sample_source symbol, not a wrong
# answer.
#
# -BuildTree defaults to the same rule scripts/build-line.ps1 uses (C:\osb on
# main, D:\osb-<branch> on a ws/* branch), so the archives belong to this line.
param(
  [string]$BuildTree = ""
)

$ErrorActionPreference = 'Continue'

$root = Split-Path -Parent $PSScriptRoot          # the repo root
$log  = "$PSScriptRoot\zone_table_test.txt"
$tmp  = "$PSScriptRoot\zone_table_test_obj"
$exe  = "$PSScriptRoot\zone_table_test.exe"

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
    (Resolve-Path "$PSScriptRoot\zone_table_test.cpp").Path,
    "$vital\src\synthesis\producers\sample_source.cpp"      # see the header note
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

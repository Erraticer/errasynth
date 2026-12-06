# Compile and run the sampler zone behaviour test.
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_test.ps1
#
# No build tree, no port, no running instance: it compiles one .cpp against the
# engine's headers and links the engine archives that a build has already made,
# then runs it. That is the same bargain tools/ai_provider_test.ps1 makes, and it
# is what lets this run while another line owns C:\osb.
#
# The flags are not invented. They are the DEFINES / FLAGS / INCLUDES of the
# build.ninja statement that compiles sample_source.cpp, copied so that the
# headers this translation unit sees and the defines the archives were built with
# agree - a mismatch there is an ABI difference, not a style difference. The link
# set is the one the Standalone links. Re-extract both from build.ninja if the
# CMake ever changes; the commands are in _notes/docs/SAMPLER_ZONE_PLAN.md 13.2.
#
# It lives in tools/ (tracked) rather than the gitignored _ws/ scratch so that it
# travels with Source/ across branches and survives a worktree rebuild.
#
#  Which build tree's archives to link. C:\osb is the shared tree every line
#  reads; -BuildTree points the same test at a line's own tree, which is the only
#  way to test a change to D:/vital/src/synthesis/producers/*.cpp before it is
#  merged - the shared tree's archive still holds the old object. This block has
#  to stay the script's first statement: PowerShell only treats `param` as the
#  parameter list there, and one assignment above it turns the whole line into a
#  command it cannot find.
param([string]$BuildTree = 'C:\osb')

$ErrorActionPreference = 'Continue'

$root = Split-Path -Parent $PSScriptRoot          # the repo root
$log  = "$PSScriptRoot\zone_test.txt"
$tmp  = "$PSScriptRoot\zone_test_obj"
$exe  = "$PSScriptRoot\zone_test.exe"

if (-not (Test-Path (Join-Path $root 'docs\SAMPLER_ZONE_PLAN.md'))) {
    Write-Output "ABORT: no _notes/docs/SAMPLER_ZONE_PLAN.md beside $PSScriptRoot"
    Write-Output "       expected the worktree root at $root"
    exit 1
}
if (-not (Test-Path (Join-Path $BuildTree 'ErraSynthData.lib'))) {
    Write-Output "ABORT: no built engine archives in $BuildTree"
    Write-Output "       this test links them rather than rebuilding; run"
    Write-Output "       scripts\build-line.ps1 once first"
    exit 1
}

$msvc = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207"
$sdk  = "C:\Program Files (x86)\Windows Kits\10"
$sdkv = "10.0.26100.0"

$env:INCLUDE = "$msvc\include;$sdk\Include\$sdkv\ucrt;$sdk\Include\$sdkv\shared;$sdk\Include\$sdkv\um;$sdk\Include\$sdkv\winrt;$sdk\Include\$sdkv\cppwinrt"
$env:LIB     = "$msvc\lib\x64;$sdk\Lib\$sdkv\ucrt\x64;$sdk\Lib\$sdkv\um\x64"
$env:PATH    = "$msvc\bin\Hostx64\x64;$env:PATH"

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

$src = (Resolve-Path "$PSScriptRoot\zone_test.cpp").Path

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

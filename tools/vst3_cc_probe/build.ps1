# Build and run the VST3 MIDI-controller probe.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\vst3_cc_probe\build.ps1
#   powershell ... -File tools\vst3_cc_probe\build.ps1 -Bundle "C:\osb\ErraSynth_artefacts\Release\VST3\ErraSynth.vst3"
#
# The default target is the installed VST3 build. Point -Bundle at a build tree
# to test a binary before it is installed.
#
# Why this exists: VST3 has no pitch-bend event, so the wheel, channel pressure
# and every CC only reach the plugin as parameters mapped through IMidiMapping.
# Counting parameters is not enough - a mapping can exist and never fire - so the
# probe also plays a note, writes the pitch-bend parameter and measures the
# fundamental. Expect +200 cents (default pitch_bend_range) and a return to the
# original pitch at centre.
#
# First run configures and compiles a small JUCE console app (~2 GB peak disk in
# tools/vst3_cc_probe/build, a few minutes); later runs reuse it.

param(
    [string]$Bundle = 'D:\errasynth\ErraSynth.vst3'
)

$ErrorActionPreference = 'Continue'

$root = $PSScriptRoot
$build = Join-Path $root 'build'
$exe = Join-Path $build 'Vst3CcProbe_artefacts\Release\Vst3CcProbe.exe'
$log = Join-Path $root 'build.txt'

$repoRoot = Split-Path -Parent (Split-Path -Parent $root)
$juce = Join-Path (Split-Path -Parent $repoRoot) 'JUCE'   # JUCE is a sibling of the repo
if (-not (Test-Path (Join-Path $juce 'modules\juce_audio_processors'))) {
    Write-Output "ABORT: cannot find JUCE beside the repo (looked at $juce)"
    exit 1
}

if (-not (Test-Path $Bundle)) {
    Write-Output "ABORT: no plugin bundle at $Bundle"
    exit 1
}

$msvc = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207"
$sdk  = "C:\Program Files (x86)\Windows Kits\10"
$sdkv = "10.0.26100.0"
$tools = Join-Path $env:USERPROFILE ".workbuddy\binaries\python\envs\default\Scripts"
if ($env:ERRA_TOOLS) { $tools = $env:ERRA_TOOLS }

$env:INCLUDE = "$msvc\include;$sdk\Include\$sdkv\ucrt;$sdk\Include\$sdkv\shared;$sdk\Include\$sdkv\um;$sdk\Include\$sdkv\winrt;$sdk\Include\$sdkv\cppwinrt"
$env:LIB     = "$msvc\lib\x64;$sdk\Lib\$sdkv\ucrt\x64;$sdk\Lib\$sdkv\um\x64"
$env:PATH    = "$msvc\bin\Hostx64\x64;$sdk\bin\$sdkv\x64;$tools;$env:PATH"

"=== configure ===" | Out-File -Encoding ascii $log
& "$tools\cmake.exe" -G Ninja -S $root -B $build -DCMAKE_BUILD_TYPE=Release *>&1 |
    Out-File -Append -Encoding ascii $log
if ($LASTEXITCODE -ne 0) {
    Write-Output "CONFIGURE FAILED - see $log"
    Get-Content $log | Select-Object -Last 30
    exit 1
}

"=== build ===" | Out-File -Append -Encoding ascii $log
& "$tools\ninja.exe" -C $build -j 8 Vst3CcProbe *>&1 | Out-File -Append -Encoding ascii $log
if ($LASTEXITCODE -ne 0) {
    Write-Output "BUILD FAILED - see $log"
    Get-Content $log | Select-Object -Last 30
    exit 1
}

if (-not (Test-Path $exe)) {
    Write-Output "ABORT: built, but no exe at $exe"
    exit 1
}

"=== run against $Bundle ===" | Out-File -Append -Encoding ascii $log
& $exe $Bundle
$code = $LASTEXITCODE
"run exit=$code" | Out-File -Append -Encoding ascii $log
exit $code

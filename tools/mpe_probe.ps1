# Compile and run the MPE probe against a built ErraSynth.dll.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\mpe_probe.ps1
#   powershell ... -File tools\mpe_probe.ps1 -Dll "C:\osb\ErraSynth_artefacts\Release\VST\ErraSynth.dll"
#
# The default target is the installed VST2 build. Point -Dll at the build tree to
# test a binary before it is installed.
#
# Why a separate host at all: the MPE switch is a *control*, and a control is
# only believed to work if per-channel MIDI changes what comes out of the
# speakers. The Standalone cannot inject raw MIDI without a hardware port and
# the VST3 wrapper translates CCs, so this loads the .dll and pushes the bytes
# an MPE controller would push.
#
# It lives in tools/ (tracked) rather than the gitignored _ws/ scratch for the
# same reason as the other probes: it has to travel with the code it tests.

param(
    [string]$Dll = 'D:\errasynth\ErraSynth.dll'
)

$ErrorActionPreference = 'Continue'

$log = "$PSScriptRoot\mpe_probe_build.txt"
$tmp = "$PSScriptRoot\mpe_probe_obj"
$exe = "$PSScriptRoot\mpe_probe.exe"

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not (Test-Path (Join-Path $repoRoot 'third_party\vst2sdk\pluginterfaces\vst2.x\aeffectx.h'))) {
    Write-Output "ABORT: no vendored VST2 headers beside $PSScriptRoot"
    Write-Output "       expected the worktree root at $repoRoot"
    exit 1
}

if (-not (Test-Path $Dll)) {
    Write-Output "ABORT: no plugin at $Dll"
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

"=== compile ===" | Out-File -Encoding ascii $log
$src = (Resolve-Path "$PSScriptRoot\mpe_probe.c").Path
& cl.exe /nologo /O2 /W3 /I "$repoRoot\third_party\vst2sdk" /Fo"$tmp\" /Fe"$exe" $src *>&1 |
    Out-File -Append -Encoding ascii $log
"compile exit=$LASTEXITCODE" | Out-File -Append -Encoding ascii $log

if ($LASTEXITCODE -ne 0) {
    Write-Output "COMPILE FAILED - see $log"
    Get-Content $log | Select-Object -Last 30
    exit 1
}

"" | Out-File -Append -Encoding ascii $log
"=== run against $Dll ===" | Out-File -Append -Encoding ascii $log

# The probe writes its own report: every scenario prints as it runs, and a native
# exe piped through Out-File comes out with CRLF folded into merged lines.
$report = "$PSScriptRoot\mpe_probe.txt"
& $exe $Dll $report 2>&1 | Out-Null
$code = $LASTEXITCODE
"run exit=$code" | Out-File -Append -Encoding ascii $log

Get-Content $report
exit $code

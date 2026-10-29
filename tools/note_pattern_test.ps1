# Does a pattern long enough to hold what was written into it survive a reopen?
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\note_pattern_test.ps1
#
# The cheapest probe in the tree, deliberately: Source\NotePattern.h has no JUCE
# in it (see its header - that is the point of the file), so this compiles one
# translation unit with nothing else and runs it. No build tree, no engine, no
# archives, no window, no port. If this script ever needs -BuildTree, something
# has drifted into NotePattern.h that should not be there.
param(
  [string]$BuildTree = ""
)

$ErrorActionPreference = 'Continue'

$root = Split-Path -Parent $PSScriptRoot          # the repo root
$log  = "$PSScriptRoot\note_pattern_test.txt"
$tmp  = "$PSScriptRoot\note_pattern_test_obj"
$exe  = "$PSScriptRoot\note_pattern_test.exe"

if ($BuildTree) {
    Write-Output "NOTE: -BuildTree is accepted only so the probe scripts look alike;"
    Write-Output "      this test links nothing from a build."
}

if (-not (Test-Path (Join-Path $root 'docs\TRANSCRIBE.md'))) {
    $alt = Get-ChildItem -Path (Join-Path $root 'docs') -Filter '*TRANSCRIBE*' -ErrorAction SilentlyContinue
    if (-not $alt) {
        Write-Output "ABORT: no docs/*TRANSCRIBE* above $PSScriptRoot - wrong repo root?"
        exit 1
    }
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

"=== compile + link ===" | Out-File -Encoding ascii $log
& cl.exe /nologo /std:c++17 /EHsc /O2 /MD /utf-8 /W3 `
    "/I$(Join-Path $root 'Source')" `
    /Fo"$tmp\" /Fe"$exe" `
    (Resolve-Path "$PSScriptRoot\note_pattern_test.cpp").Path `
    /link /SUBSYSTEM:CONSOLE *>&1 |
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

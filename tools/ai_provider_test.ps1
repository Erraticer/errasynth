# Compile and run the AI provider layer's offline round-trip test.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\ai_provider_test.ps1
#
# This touches no build tree, no installed binary, no port and no API key: it
# compiles one .cpp against the vendored nlohmann header that the protocol layer
# includes, and runs it. That is deliberate - it can run while another line owns
# C:\osb, and it costs nothing.
#
# The plugin-side header (Source/ai/AIProvider.h) pulls in JUCE and is NOT part
# of this; it is covered by the real build. What is covered here is every
# provider decision that a real request depends on.
#
# It lives in tools/ (tracked) rather than the gitignored _ws/ scratch so that
# it travels with Source/ai/** across branches and survives a worktree rebuild.
$ErrorActionPreference = 'Continue'

$log = "$PSScriptRoot\ai_provider_test.txt"
$tmp = "$PSScriptRoot\ai_provider_test_obj"
$exe = "$PSScriptRoot\ai_provider_test.exe"

# The whole point of this test is the shipped documents, and they are found by
# walking two levels up from the compiled __FILE__ to Source/ai. A stale object
# file, or a copy of this script run from somewhere else, finds nothing there
# and silently skips every one of those assertions while still printing PASS.
# Fail loudly here instead.
$repoRoot = Split-Path -Parent $PSScriptRoot
$agentDir = Join-Path $repoRoot 'Source\ai'
if (-not (Test-Path (Join-Path $agentDir 'prompts\system.md'))) {
    Write-Output "ABORT: no Source/ai/prompts/system.md beside $PSScriptRoot"
    Write-Output "       expected the worktree root at $repoRoot"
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

# `json/json.h` is the nlohmann the vital tree vendors; D:/vital/third_party is
# on the plugin's include path for exactly this reason (CMakeLists.txt).
#
# The source is handed over as an absolute path on purpose: __FILE__ is whatever
# the compiler was invoked with, and repoAgentDir() walks two levels up from it
# to reach Source/ai. A relative path here makes that walk depend on the process
# working directory, which is how a stale object file ends up skipping every
# shipped-document assertion while still reporting PASS.
$src = (Resolve-Path "$PSScriptRoot\ai_provider_test.cpp").Path
& cl.exe /nologo /std:c++17 /EHsc /W3 /utf-8 `
    /I "$PSScriptRoot\..\Source" /I "D:\vital\third_party" `
    /Fo"$tmp\" /Fe"$exe" $src *>&1 |
    Out-File -Append -Encoding ascii $log
"compile exit=$LASTEXITCODE" | Out-File -Append -Encoding ascii $log

if ($LASTEXITCODE -ne 0) {
    Write-Output "COMPILE FAILED - see $log"
    Get-Content $log | Select-Object -Last 30
    exit 1
}

"" | Out-File -Append -Encoding ascii $log
"=== run ===" | Out-File -Append -Encoding ascii $log

& $exe *>&1 | Out-File -Append -Encoding ascii $log
$code = $LASTEXITCODE
"run exit=$code" | Out-File -Append -Encoding ascii $log

Get-Content $log | Select-Object -Last 8
exit $code

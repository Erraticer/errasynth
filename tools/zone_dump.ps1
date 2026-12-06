# Build and run one side of the A1 numeric no-regression.
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_dump.ps1 -Side new
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_dump.ps1 -Side old
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_compare.ps1
#
# ---------------------------------------------------------------------------
# What "one side" means
# ---------------------------------------------------------------------------
#
# The zone work touched exactly one translation unit,
# src/synthesis/producers/sample_source.{h,cpp}. Everything else in the engine is
# byte-identical across the change. So the honest way to ask "did the audio
# change?" is to compile that one file twice - once from D:\vital (the live,
# zoned tree) and once from a pre-zone copy of it - and link both against the
# *same* archives in C:\osb. The linked libraries are shared, the headers are
# shared, the driver is shared: the only input that differs between the two
# executables is that one .cpp pair.
#
# The pre-zone copy is not a guess. It is scripts/setup-vital.sh's own bargain,
# run against an older patch:
#
#     git show 8fb8457^:patches/vital-errasynth.patch > old.patch
#     mkdir -p _zt_scratch\old-engine && cp -r ..\vital-src\src _zt_scratch\old-engine\src
#     (cd _zt_scratch\old-engine && patch -p1 < old.patch)
#
# 8fb8457 is the commit that introduced zones, so its parent is the engine as it
# was. The script refuses to run if that tree is missing, rather than silently
# comparing the new tree to itself.
#
# Outputs land in tools\_zt_out\ (gitignored, and gitignored on purpose: a .bin
# of floats is 4 MB and has no business in a repo).
param(
    [ValidateSet('new', 'old')]
    [string]$Side = 'new'
)

$ErrorActionPreference = 'Continue'

$root = Split-Path -Parent $PSScriptRoot          # the repo root
$out  = "$PSScriptRoot\_zt_out"
$log  = "$out\zone_dump_$Side.txt"
$tmp  = "$out\${Side}_obj"
$exe  = "$out\zone_dump_$Side.exe"
$bin  = "$out\zone_dump_$Side.bin"
$map  = "$out\zone_dump_$Side.map"

$live  = 'D:\vital'                               # the zoned tree (what CMake points at)
$oldRt = "$root\_zt_scratch\old-engine"           # the pre-zone copy

if (-not (Test-Path (Join-Path $root 'docs\SAMPLER_ZONE_PLAN.md'))) {
    Write-Output "ABORT: no _notes/docs/SAMPLER_ZONE_PLAN.md beside $PSScriptRoot"
    exit 1
}
if (-not (Test-Path 'C:\osb\ErraSynthData.lib')) {
    Write-Output "ABORT: no built engine archives in C:\osb - run scripts\build-line.ps1 once first"
    exit 1
}
if ($Side -eq 'old' -and -not (Test-Path "$oldRt\src\synthesis\producers\sample_source.cpp")) {
    Write-Output "ABORT: no pre-zone engine at $oldRt"
    Write-Output "       build it first - see the header of this script (git show / patch)"
    exit 1
}

$msvc = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207"
$sdk  = "C:\Program Files (x86)\Windows Kits\10"
$sdkv = "10.0.26100.0"

$env:INCLUDE = "$msvc\include;$sdk\Include\$sdkv\ucrt;$sdk\Include\$sdkv\shared;$sdk\Include\$sdkv\um;$sdk\Include\$sdkv\winrt;$sdk\Include\$sdkv\cppwinrt"
$env:LIB     = "$msvc\lib\x64;$sdk\Lib\$sdkv\ucrt\x64;$sdk\Lib\$sdkv\um\x64"
$env:PATH    = "$msvc\bin\Hostx64\x64;$env:PATH"

if (-not (Test-Path $out)) { New-Item -ItemType Directory -Path $out | Out-Null }
if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
New-Item -ItemType Directory -Path $tmp | Out-Null
foreach ($f in @($exe, $bin, $map)) { if (Test-Path $f) { Remove-Item -Force $f } }

# The one difference between the two builds.
if ($Side -eq 'old') {
    $vit   = $oldRt
    $esrc  = "$oldRt\src\synthesis\producers\sample_source.cpp"
} else {
    $vit   = $live
    $esrc  = "$live\src\synthesis\producers\sample_source.cpp"
}

$juce = Join-Path $root '..\JUCE\modules'
$osb  = 'C:\osb'

# $vit owns everything under src/; third_party is never patched, so it always
# comes from the live tree.
$includes = @(
    (Join-Path $root 'Source'),
    (Join-Path $root 'Source\vital_compat'),
    "$vit\src",
    "$vit\src\common",
    "$vit\src\synthesis",
    "$vit\src\plugin",
    "$live\third_party",
    "$osb\agent_knowledge",
    "$vit\src\common\wavetable",
    "$vit\src\synthesis\effects",
    "$vit\src\synthesis\effects_engine",
    "$vit\src\synthesis\filters",
    "$vit\src\synthesis\framework",
    "$vit\src\synthesis\lookups",
    "$vit\src\synthesis\modulators",
    "$vit\src\synthesis\modules",
    "$vit\src\synthesis\producers",
    "$vit\src\synthesis\synth_engine",
    "$vit\src\synthesis\utilities",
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

$driver = (Resolve-Path "$PSScriptRoot\zone_dump.cpp").Path

# The kNote input is the enumerator this change added, so the pre-zone tree has
# no such name and the driver cannot mention it when it is compiled for that
# side. Said out loud here rather than sniffed in the .cpp, because this is the
# only place that knows which side is being built - and a define that is never
# passed silently turns the guard in the driver into dead code.
if ($Side -eq 'old') { $defines += '/DZONE_DUMP_PRE_KNOTE=1' }

"=== side=$Side ===" | Out-File -Encoding ascii $log
"engine TU : $esrc" | Out-File -Append -Encoding ascii $log
"headers   : $vit\src" | Out-File -Append -Encoding ascii $log
"" | Out-File -Append -Encoding ascii $log
"=== compile + link ===" | Out-File -Append -Encoding ascii $log

# Both sources in one cl invocation so the driver and the engine TU are compiled
# with the same header set - if they disagree, the build is meaningless.
& cl.exe /nologo /std:c++17 /EHsc /O2 /Ob2 /MD /utf-8 /W3 `
    $defines $includes `
    /Fo"$tmp\" /Fe"$exe" /Fd"$tmp\zone_dump_$Side.pdb" `
    $driver $esrc `
    /link /SUBSYSTEM:CONSOLE /IGNORE:4099 /MAP:"$map" $libs *>&1 |
    Out-File -Append -Encoding ascii $log
"cl exit=$LASTEXITCODE" | Out-File -Append -Encoding ascii $log

if ($LASTEXITCODE -ne 0 -or -not (Test-Path $exe)) {
    Write-Output "COMPILE/LINK FAILED ($Side) - see $log"
    Get-Content $log | Select-Object -Last 40
    exit 1
}

"" | Out-File -Append -Encoding ascii $log
"=== run ===" | Out-File -Append -Encoding ascii $log
& $exe $bin *>&1 | Out-File -Append -Encoding ascii $log
$code = $LASTEXITCODE
"run exit=$code" | Out-File -Append -Encoding ascii $log

Get-Content $log | Select-Object -Last 60
exit $code

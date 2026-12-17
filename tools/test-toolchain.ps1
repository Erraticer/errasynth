# Shared x64 compiler discovery for the standalone probes.
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$msvc = $env:VCToolsInstallDir
if (-not $msvc -and (Test-Path $vswhere)) {
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vs) {
        $version = (Get-Content "$vs\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt" -First 1).Trim()
        $msvc = "$vs\VC\Tools\MSVC\$version"
    }
}
$sdk = $env:WindowsSdkDir
if (-not $sdk) {
    $sdk = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots').KitsRoot10
}
$sdkv = $env:WindowsSDKVersion
if ($sdkv) { $sdkv = $sdkv.TrimEnd('\') }
elseif ($sdk) {
    $sdkv = Get-ChildItem "$sdk\Include" -Directory |
        Where-Object { $_.Name -match '^\d+\.\d+\.\d+\.\d+$' -and
            (Test-Path "$sdk\Lib\$($_.Name)\um\x64\kernel32.lib") -and
            (Test-Path "$sdk\Lib\$($_.Name)\ucrt\x64\ucrt.lib") } |
        Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1 -ExpandProperty Name
}
if (-not (Test-Path "$msvc\bin\Hostx64\x64\cl.exe") -or -not $sdkv) {
    throw 'Install Visual C++ x64 tools and Windows SDK or run in a VS developer shell.'
}

$vital = $env:VITAL_SRC
if (-not $vital) { $vital = 'D:\vital' }
$juceRoot = $env:JUCE_PATH
if (-not $juceRoot) { $juceRoot = Join-Path $PSScriptRoot '..\..\JUCE' }
$juce = Join-Path $juceRoot 'modules'

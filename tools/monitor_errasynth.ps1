[CmdletBinding()]
param(
    [ValidateRange(1,3600)][int]$Seconds = 30,
    [ValidateRange(1,65535)][int]$Port,
    [string]$Bridge
)
$ErrorActionPreference = 'Stop'
if (-not $Bridge) {
    $Bridge = Join-Path $PSScriptRoot 'ErraSynthBridge.exe'
    if (-not (Test-Path -LiteralPath $Bridge -PathType Leaf)) {
        $Bridge = Join-Path $PSScriptRoot 'AgentBridge/ErraSynthBridge.exe'
    }
}
if (-not (Test-Path -LiteralPath $Bridge -PathType Leaf)) {
    throw 'Specify -Bridge with the path to ErraSynthBridge.exe 1.8.2 or newer.'
}
$reply = & $Bridge --discover
if ($LASTEXITCODE -ne 0) { throw 'Discovery failed.' }
$discovery = $reply | ConvertFrom-Json
$choices = @($discovery.instances)
if ($choices.Count -eq 0) { throw 'Open the instrument or FX in your host first.' }
if ($Port) { $choices = @($choices | Where-Object { $_.port -eq $Port }) }
if ($choices.Count -ne 1) {
    $discovery.instances | Format-Table port,pid,preset,version | Out-Host
    throw 'Select exactly one instance with -Port.'
}
$target = $choices[0]
if (-not $target.instanceId) { throw 'Missing instance ID. Check the target version.' }
Write-Host "Monitoring port $($target.port), PID $($target.pid), $($target.version) for $Seconds seconds."
$report = & $Bridge --session $target.port $target.instanceId --monitor $Seconds
if ($LASTEXITCODE -ne 0) { throw ($report -join [Environment]::NewLine) }
$report | ConvertFrom-Json | ConvertTo-Json -Depth 6

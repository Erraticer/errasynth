# Compare the two A1 dumps byte for byte.
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File tools\zone_compare.ps1
#
# ---------------------------------------------------------------------------
# What it decides
# ---------------------------------------------------------------------------
#
# A1 is a claim of equality: with one zone covering every key and the default
# edit, the engine renders the same samples it rendered before zones existed.
# That is either true byte for byte or it is not, so this compares the two files
# SHA-256 first (the verdict), and only when they differ does it go looking:
#
#   * every case's own FNV-1a fingerprint (the driver prints one per case) is
#     diffed first, which names the failing case in one screenful;
#   * then the first differing byte is found and mapped back to the case and the
#     sample index inside it, with both sides' values printed.
#
# Reading the winner as "PASS" needs both binaries present. If one side is
# missing this exits 2 rather than reporting a pass over a single file.
#
# The report goes to stdout *and* to tools\_zt_out\zone_compare.txt: a caller
# that only sees the exit code (a build script, an agent) still gets the numbers.
$ErrorActionPreference = 'Continue'

$out = "$PSScriptRoot\_zt_out"
$reportPath = "$out\zone_compare.txt"

$script:Lines = New-Object System.Collections.Generic.List[string]
function emit($s) { $script:Lines.Add([string]$s) | Out-Null }
function finish($code) {
    if (-not (Test-Path $out)) { New-Item -ItemType Directory -Path $out | Out-Null }
    $script:Lines | Set-Content -Encoding ascii $reportPath
    $script:Lines | ForEach-Object { Write-Output $_ }
    exit $code
}

$newBin = "$out\zone_dump_new.bin"
$oldBin = "$out\zone_dump_old.bin"
$newLog = "$out\zone_dump_new.txt"
$oldLog = "$out\zone_dump_old.txt"

foreach ($f in @($newBin, $oldBin, $newLog, $oldLog)) {
    if (-not (Test-Path $f)) {
        emit "ABORT: missing $f"
        emit "       run tools\zone_dump.ps1 -Side new and -Side old first"
        finish 2
    }
}

# a fast first-difference search: 4 MB of floats is too much to walk one byte at
# a time from PowerShell.
Add-Type -TypeDefinition @'
public static class ByteDiff {
    public static long FirstDiff(byte[] a, byte[] b) {
        long n = a.LongLength < b.LongLength ? a.LongLength : b.LongLength;
        for (long i = 0; i < n; ++i)
            if (a[i] != b[i]) return i;
        return a.LongLength == b.LongLength ? -1 : n;
    }
}
'@

function Get-FnvTable($log) {
    $rows = @()
    $re = [regex]'^(?<name>\S.*?)\s+n=(?<n>\d+)\s+peak=(?<peak>\S+)\s+fnv=(?<fnv>[0-9a-f]{16})$'
    foreach ($line in Get-Content $log) {
        $m = $re.Match($line)
        if ($m.Success) {
            $rows += [pscustomobject]@{
                Name = $m.Groups['name'].Value.Trim()
                N    = [int] $m.Groups['n'].Value
                Peak = $m.Groups['peak'].Value
                Fnv  = $m.Groups['fnv'].Value
            }
        }
    }
    return $rows
}

$newRows = Get-FnvTable $newLog
$oldRows = Get-FnvTable $oldLog

if ($newRows.Count -eq 0 -or $oldRows.Count -eq 0) {
    emit "ABORT: no case fingerprints found in the logs (did the dump run?)"
    finish 2
}
if ($newRows.Count -ne $oldRows.Count) {
    emit "FAIL: the two dumps do not even have the same case list"
    emit "      new $($newRows.Count) cases, old $($oldRows.Count) cases"
    finish 1
}

$newBytes = [System.IO.File]::ReadAllBytes($newBin)
$oldBytes = [System.IO.File]::ReadAllBytes($oldBin)
$newHash = (Get-FileHash $newBin -Algorithm SHA256).Hash
$oldHash = (Get-FileHash $oldBin -Algorithm SHA256).Hash

emit "A1  the zoned engine vs the pre-zone engine, same inputs, byte for byte"
emit ""
emit ("  new  {0,10} bytes  sha256 {1}" -f $newBytes.Length, $newHash)
emit ("  old  {0,10} bytes  sha256 {1}" -f $oldBytes.Length, $oldHash)
emit ("  cases {0}, {1} samples compared" -f $newRows.Count, ($newRows | Measure-Object -Property N -Sum).Sum)
emit ""

$badCases = @()
for ($i = 0; $i -lt $newRows.Count; ++$i) {
    if ($newRows[$i].Fnv -ne $oldRows[$i].Fnv -or $newRows[$i].N -ne $oldRows[$i].N) {
        $badCases += [pscustomobject]@{ Index = $i; New = $newRows[$i]; Old = $oldRows[$i] }
    }
}

if ($badCases.Count -gt 0) {
    emit "cases whose fingerprint differs:"
    foreach ($c in $badCases) {
        emit ("  [{0,2}] {1}" -f $c.Index, $c.New.Name)
        emit ("        new n={0} peak={1} fnv={2}" -f $c.New.N, $c.New.Peak, $c.New.Fnv)
        emit ("        old n={0} peak={1} fnv={2}" -f $c.Old.N, $c.Old.Peak, $c.Old.Fnv)
    }
    emit ""
}

$diff = [ByteDiff]::FirstDiff($newBytes, $oldBytes)
if ($diff -lt 0) {
    emit "RESULT: PASS - every sample of every case is identical"
    finish 0
}

emit "first differing byte at offset $diff"
if ($diff -ge [Math]::Min($newBytes.Length, $oldBytes.Length)) {
    emit "  (the shorter file ends here; lengths $($newBytes.Length) vs $($oldBytes.Length))"
} else {
    $sampleIndex = [int] [Math]::Floor($diff / 4)
    emit "  sample $sampleIndex (byte $($diff % 4) within it)"
    emit ("  new float: {0}" -f [BitConverter]::ToSingle($newBytes, [int]($sampleIndex * 4)))
    emit ("  old float: {0}" -f [BitConverter]::ToSingle($oldBytes, [int]($sampleIndex * 4)))

    $acc = 0
    foreach ($r in $newRows) {
        if ($sampleIndex -lt $acc + $r.N) {
            emit ("  case: {0}" -f $r.Name)
            emit ("  sample {0} of that case" -f ($sampleIndex - $acc))
            break
        }
        $acc += $r.N
    }
}

emit ""
emit "RESULT: FAIL - the two engines do not render the same samples"
finish 1

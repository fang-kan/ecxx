# Regenerate the .ec fixtures in tests/fixtures/b106-module-dup.
#
# Why patching is needed: both ECL's module compiler and `ecxx ec` refuse to
# write a module that contains duplicate declarations. ECL consumers, however,
# do accept some of them (method/const) and reject others (public type/global,
# public duplicate DLL command, invalid DLL return). To gate the consumer/import
# path we therefore compile a valid module whose duplicate names differ by one
# trailing letter, then patch
# that letter so the duplicate is byte-identical in the method/decl table.
#
# The module containers carry per-segment data/header checksums; both are
# recomputed after the name patch.
#
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File generate.ps1
# Env: ECXX_EXE (default <repo>/build/ecxx.exe)

$ErrorActionPreference = 'Stop'

$fixture = $PSScriptRoot
$repo = (Resolve-Path (Join-Path $fixture '..\..\..')).Path
$ecxx = if ($env:ECXX_EXE) { $env:ECXX_EXE } else { Join-Path $repo 'build\ecxx.exe' }
if (-not (Test-Path -LiteralPath $ecxx)) { throw "missing ecxx: $ecxx" }

function Get-SegmentChecksum([byte[]]$data, [int]$offset, [int]$length) {
    [uint32]$acc = 0
    $end = $offset + $length
    $i = $offset
    while ($i + 4 -le $end) {
        $word = [BitConverter]::ToUInt32($data, $i)
        $acc = $acc -bxor $word
        $i += 4
    }
    $shift = 0
    while ($i -lt $end) {
        $acc = $acc -bxor ([uint32]$data[$i] -shl $shift)
        $i += 1
        $shift += 8
    }
    return $acc
}

function Find-Bytes([byte[]]$data, [byte[]]$needle, [int]$start = 0) {
    $limit = $data.Length - $needle.Length
    for ($i = $start; $i -le $limit; ++$i) {
        $ok = $true
        for ($j = 0; $j -lt $needle.Length; ++$j) {
            if ($data[$i + $j] -ne $needle[$j]) { $ok = $false; break }
        }
        if ($ok) { return $i }
    }
    return -1
}

function Update-SegmentChecksums([byte[]]$data) {
    $off = 8  # skip "CNWTEPRG"
    while ($off + 100 -le $data.Length) {
        $magic = [BitConverter]::ToUInt32($data, $off)
        if ($magic -ne 0x15117319) {
            throw ("bad segment magic at " + $off)
        }
        $dataLength = [int][BitConverter]::ToUInt32($data, $off + 56)
        $dataOffset = $off + 100
        $dataCheck = Get-SegmentChecksum $data $dataOffset $dataLength
        [Array]::Copy([BitConverter]::GetBytes([uint32]$dataCheck), 0,
                      $data, $off + 52, 4)
        $headerCheck = Get-SegmentChecksum $data ($off + 8) 92
        [Array]::Copy([BitConverter]::GetBytes([uint32]$headerCheck), 0,
                      $data, $off + 4, 4)
        $off = $dataOffset + $dataLength
    }
}

# Old -> new name patch per module (equal length, ASCII, unique).
$modules = @(
    @{ Name = 'mod_dup_sub';    Old = 'dupB';   New = 'dupA' },
    @{ Name = 'mod_dup_const';  Old = 'constB'; New = 'constA' },
    @{ Name = 'mod_dup_global'; Old = 'globB';  New = 'globA' },
    @{ Name = 'mod_dup_type';   Old = 'typeB';  New = 'typeA' },
    @{ Name = 'mod_dup_dll';    Old = 'dupDLLB'; New = 'dupDLLA' },
    @{ Name = 'mod_dll_ret';    Old = $null;    New = $null }
)

foreach ($module in $modules) {
    $src = Join-Path $fixture ('src\' + $module.Name)
    $dst = Join-Path $fixture ($module.Name + '.ec')
    & $ecxx ec $src $dst --force | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw ("ecxx ec failed: " + $module.Name + " rc=" + $LASTEXITCODE)
    }
    if ($null -ne $module.Old) {
        $bytes = [System.IO.File]::ReadAllBytes($dst)
        $old = [System.Text.Encoding]::ASCII.GetBytes($module.Old)
        $new = [System.Text.Encoding]::ASCII.GetBytes($module.New)
        $at = Find-Bytes $bytes $old
        if ($at -lt 0) { throw ("name not found: " + $module.Old) }
        if ((Find-Bytes $bytes $old ($at + 1)) -ge 0) {
            throw ("name is not unique: " + $module.Old)
        }
        [Array]::Copy($new, 0, $bytes, $at, $new.Length)
        Update-SegmentChecksums $bytes
        [System.IO.File]::WriteAllBytes($dst, $bytes)
        Write-Host ("patched " + $module.Name + ": " + $module.Old + " -> " +
                    $module.New + " at 0x" + $at.ToString('X'))
    } else {
        Write-Host ("generated " + $module.Name)
    }
}

Write-Host ("done: " + $fixture)

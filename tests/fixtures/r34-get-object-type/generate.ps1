# Regenerate r34-get-object-type text-project outputs (.e + modd.ec).
#
# Usage (from anywhere in the repo):
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests\fixtures\r34-get-object-type\generate.ps1
#
# Requires build\ecxx.exe from the same build. The module .ec is stored in the
# consumer .e 0x0C module record (size/time), so modd.ec and consd.e must be
# generated in the same run and committed together.
#
# The ECL goldens (golden/*.run.out, golden/p2-props.ecl.typeinfos*.bin and
# the OBJ summaries in README.md) are produced by the external ECL; they are
# not regenerated here. See README.md for the exact ECL commands.
#
# All paths are relative to this script/repo root; no external sample paths.

$ErrorActionPreference = "Stop"

$fixture = $PSScriptRoot
$root = Resolve-Path (Join-Path $fixture "..\..\..")
$ecxx = Join-Path $root "build\ecxx.exe"
$src = Join-Path $fixture "src"
$work = Join-Path $root "tmp\r34-get-object-type-fixtures"

if (-not (Test-Path $ecxx)) {
    throw "missing $ecxx; run scripts\build.ps1 first"
}

if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Path $work | Out-Null

try {
    # Module: private global `gv, 变体型`, public `取全局类型()`.
    $ec = Join-Path $work "modd.ec"
    & $ecxx ec (Join-Path $src "mod") $ec
    if ($LASTEXITCODE -ne 0) { throw "ec mod failed rc=$LASTEXITCODE" }

    $projects = [ordered]@{
        "p1-normal" = "p1-normal.e"
        "p2-props"  = "p2-props.e"
    }
    foreach ($name in $projects.Keys) {
        $out_e = Join-Path $fixture $projects[$name]
        & $ecxx t2e (Join-Path $src $name) $out_e
        if ($LASTEXITCODE -ne 0) { throw "t2e $name failed rc=$LASTEXITCODE" }
        Remove-Item -Force "$out_e.etags.json" -ErrorAction SilentlyContinue
    }

    # Consumer: direct module import, calls the module's public method.
    $consumer = Join-Path $work "consd"
    Copy-Item -Recurse (Join-Path $src "consd") $consumer
    Copy-Item $ec (Join-Path $consumer "modd.ec")
    $out_e = Join-Path $fixture "consd.e"
    & $ecxx t2e $consumer $out_e
    if ($LASTEXITCODE -ne 0) { throw "t2e consd failed rc=$LASTEXITCODE" }
    Remove-Item -Force "$out_e.etags.json" -ErrorAction SilentlyContinue

    Copy-Item $ec (Join-Path $fixture "modd.ec") -Force

    Write-Host "r34-get-object-type: generated 3 .e + 1 .ec in $fixture"
}
finally {
    if (Test-Path $work) { Remove-Item -Recurse -Force $work }
}

# Regenerate r33-diagnostics binary fixtures (.ec + .e).
#
# Usage (from anywhere in the repo):
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests\fixtures\r33-diagnostics\generate.ps1
#
# Requires build\ecxx.exe from the same build. The 0x0C module record stores
# the declaration .ec file size/time, so .ec and .e must be generated in the
# same run and committed together; regenerate all of them after changing ecxx.
# All paths are relative to this script/repo root; no external sample paths.

$ErrorActionPreference = "Stop"

$fixture = $PSScriptRoot
$root = Resolve-Path (Join-Path $fixture "..\..\..")
$ecxx = Join-Path $root "build\ecxx.exe"
$src = Join-Path $fixture "src"
$work = Join-Path $root "tmp\r33-diagnostics-fixtures"

if (-not (Test-Path $ecxx)) {
    throw "missing $ecxx; run scripts\build.ps1 first"
}

$module_src = "mod"
$ec_name = "r33_mod.ec"

# consumer source dir -> output .e name
$consumers = [ordered]@{
    "consd"     = "consd.e"
    "consm"     = "consm.e"
    "cons_bare" = "cons_bare.e"
    "cons_orig" = "cons_orig.e"
    "dup"       = "dup.e"
    "dupg"      = "dupg.e"
}

if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Path $work | Out-Null

try {
    $ec = Join-Path $work $ec_name
    & $ecxx ec (Join-Path $src $module_src) $ec
    if ($LASTEXITCODE -ne 0) { throw "ec $module_src failed rc=$LASTEXITCODE" }

    foreach ($cons in $consumers.Keys) {
        $project = Join-Path $work $cons
        Copy-Item -Recurse (Join-Path $src $cons) $project
        Copy-Item $ec (Join-Path $project $ec_name)
        $out_e = Join-Path $fixture $consumers[$cons]
        & $ecxx t2e $project $out_e
        if ($LASTEXITCODE -ne 0) { throw "t2e $cons failed rc=$LASTEXITCODE" }
        # t2e writes an editor-side .etags.json next to the output; not a fixture.
        Remove-Item -Force "$out_e.etags.json" -ErrorAction SilentlyContinue
    }

    Copy-Item $ec (Join-Path $fixture $ec_name) -Force

    Write-Host "r33-diagnostics: generated 6 .e + 1 .ec in $fixture"
}
finally {
    if (Test-Path $work) { Remove-Item -Recurse -Force $work }
}

# Regenerate r19-tag-collision binary fixtures (.ec + .e).
#
# Usage (from anywhere in the repo):
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests\fixtures\r19-tag-collision\generate.ps1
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
$work = Join-Path $root "tmp\r30-fixtures-tag-collision"

if (-not (Test-Path $ecxx)) {
    throw "missing $ecxx; run scripts\build.ps1 first"
}

# module source dir -> declaration .ec file name
$modules = [ordered]@{
    "mod_const"  = "coll_const.ec"
    "mod_type"   = "coll_type.ec"
    "mod_global" = "coll_global.ec"
    "mod_dll"    = "coll_dll.ec"
    "mod_method" = "coll_method_tags.ec"
}

# consumer source dir -> @(declaration .ec, output .e)
$consumers = [ordered]@{
    "cons_const"  = @("coll_const.ec", "const_collision.e")
    "cons_type"   = @("coll_type.ec", "type_collision.e")
    "cons_global" = @("coll_global.ec", "global_collision.e")
    "cons_dll"    = @("coll_dll.ec", "dll_collision.e")
    "cons_method" = @("coll_method_tags.ec", "method_collision.e")
}

if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Path $work | Out-Null

try {
    foreach ($mod in $modules.Keys) {
        $ec = Join-Path $work $modules[$mod]
        & $ecxx ec (Join-Path $src $mod) $ec
        if ($LASTEXITCODE -ne 0) { throw "ec $mod failed rc=$LASTEXITCODE" }
    }

    foreach ($cons in $consumers.Keys) {
        $ec_name = $consumers[$cons][0]
        $e_name = $consumers[$cons][1]
        $project = Join-Path $work $cons
        Copy-Item -Recurse (Join-Path $src $cons) $project
        Copy-Item (Join-Path $work $ec_name) (Join-Path $project $ec_name)
        $out_e = Join-Path $fixture $e_name
        & $ecxx t2e $project $out_e
        if ($LASTEXITCODE -ne 0) { throw "t2e $cons failed rc=$LASTEXITCODE" }
        # t2e writes an editor-side .etags.json next to the output; not a fixture.
        Remove-Item -Force "$out_e.etags.json" -ErrorAction SilentlyContinue
    }

    foreach ($ec_name in $modules.Values) {
        Copy-Item (Join-Path $work $ec_name) (Join-Path $fixture $ec_name) -Force
    }

    Write-Host "r19-tag-collision: generated 5 .e + 5 .ec in $fixture"
}
finally {
    if (Test-Path $work) { Remove-Item -Recurse -Force $work }
}

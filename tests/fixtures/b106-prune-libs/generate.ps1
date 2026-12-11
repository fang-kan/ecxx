# Regenerate the module .ec fixtures in tests/fixtures/b106-prune-libs.
#
# Purpose: lock the "--independent => eager module import" constraint. The
# probe module's private, never-called dead() method references rocket_support;
# the consumer only calls the public pub(). Eager import keeps dead() (and its
# library reference) in the consumer arena for the asset scan, so
# --independent must embed rocket_support. The control module's dead() has no
# third-party reference and must not pull it in.
#
# The consumer text projects reference the generated .ec by name
# ("模块": ["prunelib.ec"]) and are compiled with --module-dir <this folder>.
# The .ec files are committed (binary goldens); rerun this script after
# changing src/ or upgrading ecxx.
#
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File generate.ps1
# Env: ECXX_EXE (default <repo>/build/ecxx.exe)
# Requires: D:\e\lib\rocket_support.fne and spec.fne metadata for `ec`.

$ErrorActionPreference = 'Stop'

$fixture = $PSScriptRoot
$repo = (Resolve-Path (Join-Path $fixture '..\..\..')).Path
$ecxx = if ($env:ECXX_EXE) { $env:ECXX_EXE } else { Join-Path $repo 'build\ecxx.exe' }
if (-not (Test-Path -LiteralPath $ecxx)) { throw "missing ecxx: $ecxx" }

$modules = @(
    @{ Src = 'src\mod';      Dst = 'prunelib.ec'  },
    @{ Src = 'src\mod_ctrl'; Dst = 'prunectrl.ec' }
)

foreach ($module in $modules) {
    $src = Join-Path $fixture $module.Src
    $dst = Join-Path $fixture $module.Dst
    & $ecxx ec $src $dst --force | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw ("ecxx ec failed: " + $module.Src + " rc=" + $LASTEXITCODE)
    }
    Write-Host ("generated " + $module.Dst)
}

Write-Host ("done: " + $fixture)

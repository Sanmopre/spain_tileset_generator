# End-to-end run for one AOI: fetch -> build -> terrain / buildings / trees / water / roads / furniture -> assemble + validate.
# Usage: .\run_pipeline.ps1 [-Aoi examples\test_aoi.geojson] [-Name manzanares]
param(
    [string]$Aoi = "examples\test_aoi.geojson",
    [string]$Name = "manzanares",
    [int]$LeafLevel = 17
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$fetch = Join-Path $root ".venv\Scripts\spain-fetch.exe"
$tiler = Join-Path $root "spain-tiler\build\release\spain-tiler.exe"
$validator = Join-Path $root "tools\node_modules\.bin\3d-tiles-validator.cmd"
$ws = Join-Path $root "ws\$Name"
$out = Join-Path $root "tiles\$Name"
$env:Path = "C:\Program Files\nodejs;" + $env:Path

function Step($label, [scriptblock]$block) {
    $t = [Diagnostics.Stopwatch]::StartNew()
    Write-Host "== $label" -ForegroundColor Cyan
    & $block
    if ($LASTEXITCODE -ne 0) { throw "$label failed ($LASTEXITCODE)" }
    Write-Host ("   {0:n1}s" -f $t.Elapsed.TotalSeconds)
}

Step "init"      { & $fetch init --aoi (Join-Path $root $Aoi) --ws $ws }
Step "fetch"     { & $fetch fetch --ws $ws }
Step "status"    { & $fetch status --ws $ws }
Step "build"     { & $fetch build --ws $ws }
Step "terrain"   { & $tiler terrain --ws $ws --out $out --leaf-level $LeafLevel --tex 256 }
Step "buildings" { & $tiler buildings --ws $ws --out $out --textures (Join-Path $root "assets\textures") }
Step "trees"     { & $tiler trees --ws $ws --out $out --assets (Join-Path $root "assets\trees") }
Step "water"     { & $tiler water --ws $ws --out $out }
Step "roads"     { & $tiler roads --ws $ws --out $out --textures (Join-Path $root "assets\textures") }
Step "furniture" { & $tiler furniture --ws $ws --out $out --assets (Join-Path $root "assets\furniture") }
Step "assemble"  { & $tiler assemble --out $out --validator $validator }
Write-Host "view: python -m http.server 8000 --directory `"$out`"  ->  http://localhost:8000/viewer/"

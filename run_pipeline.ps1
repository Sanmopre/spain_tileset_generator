# End-to-end run for one AOI: fetch -> build -> terrain / buildings / trees / water / roads / furniture / airport -> assemble + validate.
# Usage: .\run_pipeline.ps1 [-Aoi examples\test_aoi.geojson] [-Name manzanares] [-LowRes [-Exclude manzanares,huelva]] [-Trees ez]
# -Trees ez: realistic trees generated with EZ-Tree (assets\trees_ez: ~2,500 triangles, photographed leaf cards;
#           made by tools\import_ez_trees.py on first use, Node.js required), drawn as textured models close up
#           (trees --textured). Default "lowpoly": the stylized assets\trees set, as low-poly proxies only.
# -LowRes: background terrain for large areas (MDT25 elevation, 4 m imagery, WorldCover land cover), no assets.
# -Exclude: high-resolution areas (workspace names under ws\) cut out of the low-resolution terrain. A full run
#           clips its terrain to its own buffered AOI, the same polygon, so the two meet without overlapping.
param(
    [string]$Aoi = "examples\test_aoi.geojson",
    [string]$Name = "manzanares",
    [int]$LeafLevel = 0,      # 0: 17 (0.5 m imagery), or 14 (~4 m imagery) with -LowRes
    [switch]$LowRes,
    [string[]]$Exclude = @(),
    [ValidateSet("lowpoly", "ez")][string]$Trees = "lowpoly"
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$fetch = Join-Path $root ".venv\Scripts\spain-fetch.exe"
$tiler = Join-Path $root "spain-tiler\build\release\spain-tiler.exe"
$validator = Join-Path $root "tools\node_modules\.bin\3d-tiles-validator.cmd"
$ws = Join-Path $root "ws\$Name"
$out = Join-Path $root "tiles\$Name"
$env:Path = "C:\Program Files\nodejs;" + $env:Path
$wsProfile = if ($LowRes) { "lowres" } else { "full" }
if ($LeafLevel -eq 0) { $LeafLevel = if ($LowRes) { 14 } else { 17 } }
$geomLevel = if ($LowRes) { 12 } else { 14 }   # mesh grid close to the DEM step: ~19 m (MDT25) or ~5 m (MDT05)
$meshError = if ($LowRes) { 2.0 } else { 0.5 }   # mesh height tolerance: 25 m DEM data does not need 0.5 m
$mask = if ($LowRes) { @($Exclude | ForEach-Object { "--exclude"; (Join-Path $root "ws\$_") }) } else { @("--clip", $ws) }

function Step($label, [scriptblock]$block) {
    $t = [Diagnostics.Stopwatch]::StartNew()
    Write-Host "== $label" -ForegroundColor Cyan
    & $block
    if ($LASTEXITCODE -ne 0) { throw "$label failed ($LASTEXITCODE)" }
    Write-Host ("   {0:n1}s" -f $t.Elapsed.TotalSeconds)
}

Step "init"      { & $fetch init --aoi (Join-Path $root $Aoi) --ws $ws --profile $wsProfile }
Step "fetch"     { & $fetch fetch --ws $ws }
Step "status"    { & $fetch status --ws $ws }
Step "build"     { & $fetch build --ws $ws }
Step "terrain"   { & $tiler terrain --ws $ws --out $out --leaf-level $LeafLevel --geom-level $geomLevel --mesh-error $meshError --tex 256 @mask }
Step "water"     { & $tiler water --ws $ws --out $out @mask }   # sea (from the OSM coastline), and OSM water in full runs
if (-not $LowRes) {
    Step "buildings" { & $tiler buildings --ws $ws --out $out --textures (Join-Path $root "assets\textures") }
    $treeArgs = @("--assets", (Join-Path $root "assets\trees"))
    if ($Trees -eq "ez") {
        $treeArgs = @("--assets", (Join-Path $root "assets\trees_ez"), "--textured")
        if (-not (Test-Path (Join-Path $root "assets\trees_ez\trees.json"))) {
            & (Join-Path $root ".venv\Scripts\python.exe") (Join-Path $root "tools\import_ez_trees.py")
            if ($LASTEXITCODE -ne 0) { throw "import_ez_trees failed ($LASTEXITCODE)" }
        }
    }
    Step "trees"     { & $tiler trees --ws $ws --out $out @treeArgs }
    Step "roads"     { & $tiler roads --ws $ws --out $out --textures (Join-Path $root "assets\textures") }
    Step "furniture" { & $tiler furniture --ws $ws --out $out --assets (Join-Path $root "assets\furniture") }
    Step "airport"   { & $tiler airport --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # nothing written without OSM aeroways
}
Step "assemble"  { & $tiler assemble --out $out --validator $validator }
Write-Host "view: python -m http.server 8000 --directory `"$out`"  ->  http://localhost:8000/viewer/"

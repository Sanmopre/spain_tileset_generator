# End-to-end run for one AOI: fetch -> build -> terrain / buildings / trees / water / roads / furniture / power / airport
# / rail / structures / barriers / greenhouses / energy -> assemble + validate.
# Usage: .\run_pipeline.ps1 [-Country es] [-Aoi regions\es\examples\test_aoi.geojson] [-Name manzanares]
#                           [-LowRes [-Exclude manzanares,huelva]] [-BuildingProfile metropolis] [-Only terrain,buildings]
#                           [-Compress] [-Trees ez] [-Resume]
# -Country: the fetcher (<country>-fetch, e.g. es -> spain-fetch) and the regional inputs (regions\<country>\: example
#           AOIs, building zones and profiles, landmarks, overrides). The tiler is the same for every country.
# -Only: run just these steps (init, upgrade, fetch, status, build, terrain, water, buildings, trees, roads, furniture, power,
#           airport, rail, structures, barriers, greenhouses, energy, landmarks, assemble), e.g. to rebuild some layers
#           of a workspace that is already fetched.
# -Compress: every layer with EXT_meshopt_compression and the terrain imagery as KTX2 / Basis (KHR_texture_basisu).
#           Smaller downloads and GPU memory; the client must support both extensions (CesiumJS and cesium-native do).
# -Sidewalks: raised sidewalks with a kerb along town streets (roads --sidewalks): on each side with buildings near
#           the road, left out at junctions. Off by default.
# -Trees ez: realistic trees generated with EZ-Tree (assets\trees_ez: ~2,500 triangles, photographed leaf cards;
#           made by tools\import_ez_trees.py on first use, Node.js required), drawn as textured models close up
#           (trees --textured). Default "lowpoly": the stylized assets\trees set, as low-poly proxies only.
# -Resume: continue a run that was stopped: the first of the steps (give the remaining ones with -Only) picks up where it
#           was. fetch always does; build goes on with its unfinished part, terrain keeps the tiles it wrote; every other
#           layer starts over. The atlas app uses it.
# -LowRes: background terrain for large areas (the fetcher's "lowres" profile: ~25 m elevation, ~4 m imagery,
#           WorldCover land cover), no assets.
# -Exclude: high-resolution areas (workspace names under ws\) cut out of the low-resolution terrain. A full run
#           clips its terrain to its own buffered AOI, the same polygon, so the two meet without overlapping.
# Buildings: the profiles in regions\<country>\zones\profiles.json (rural / town / metropolis: floors for untagged
#           buildings, city details) apply inside the polygons of regions\<country>\zones\zones.geojson;
#           -BuildingProfile sets the one everywhere else
#           (default: the file's default_profile, town).
param(
    [string]$Country = "es",
    [string]$Aoi = "",
    [string]$Name = "manzanares",
    [int]$LeafLevel = 0,      # 0: 17 (0.5 m imagery), or 14 (~4 m imagery) with -LowRes
    [switch]$LowRes,
    [string[]]$Exclude = @(),
    [string]$BuildingProfile = "",
    [string[]]$Only = @(),
    [switch]$Compress,
    [switch]$Sidewalks,
    [switch]$Resume,
    [ValidateSet("lowpoly", "ez")][string]$Trees = "lowpoly"
)
$ErrorActionPreference = "Stop"
# lists passed as one "a,b" string (powershell -File, the atlas app) are split here
$Exclude = @($Exclude | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$Only = @($Only | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$root = $PSScriptRoot
$fetchers = @{ "es" = "spain-fetch" }   # country -> fetcher executable in .venv\Scripts (add new countries here)
if (-not $fetchers.ContainsKey($Country)) { throw "no fetcher for country '$Country' (known: $($fetchers.Keys -join ', '))" }
$fetch = Join-Path $root ".venv\Scripts\$($fetchers[$Country]).exe"
$region = Join-Path $root "regions\$Country"
if (-not $Aoi) { $Aoi = "regions\$Country\examples\test_aoi.geojson" }
$tiler = Join-Path $root "tiler\build\release\tiler.exe"
$again = @(if ($Resume) { "--resume" })
$comp = if ($Compress) { @("--meshopt", "--ktx2") } else { @() }
$validator = Join-Path $root "tools\node_modules\.bin\3d-tiles-validator.cmd"
# content issues below WARNING left out: the per-tile INFO notes of ~200k tiles overflow the report's JSON string
$validator += " --optionsFile " + (Join-Path $root "tools\validator_options.json")
$ws = Join-Path $root "ws\$Name"
$out = Join-Path $root "tiles\$Name"
$env:Path = "C:\Program Files\nodejs;" + $env:Path
# the validator holds the whole tile tree: large areas (huelva50, ~200k tiles) run out of Node's default heap
if (-not $env:NODE_OPTIONS) { $env:NODE_OPTIONS = "--max-old-space-size=12288" }
$wsProfile = if ($LowRes) { "lowres" } else { "full" }
if ($LeafLevel -eq 0) { $LeafLevel = if ($LowRes) { 14 } else { 17 } }
$geomLevel = if ($LowRes) { 12 } else { 14 }   # mesh grid close to the DEM step: ~19 m (25 m DEM) or ~5 m (5 m DEM)
$meshError = if ($LowRes) { 2.0 } else { 0.5 }   # mesh height tolerance: 25 m DEM data does not need 0.5 m
$profiles = @()
if (Test-Path (Join-Path $region "zones\profiles.json")) { $profiles += @("--profiles", (Join-Path $region "zones\profiles.json")) }
if (Test-Path (Join-Path $region "zones\zones.geojson")) { $profiles += @("--zones", (Join-Path $region "zones\zones.geojson")) }
if ($BuildingProfile) { $profiles += @("--profile", $BuildingProfile) }
# low-res areas get no roads layer: no extra terrain detail kept under roads
$roadRoom = if ($LowRes) { @("--road-clearance", "0") } else { @() }
$mask = if ($LowRes) { @($Exclude | ForEach-Object { "--exclude"; (Join-Path $root "ws\$_") }) } else { @("--clip", $ws) }

function Step($label, [scriptblock]$block) {
    if ($Only.Count -and $label -notin $Only) { return }
    $t = [Diagnostics.Stopwatch]::StartNew()
    Write-Host "== $label" -ForegroundColor Cyan
    & $block
    if ($LASTEXITCODE -ne 0) { throw "$label failed ($LASTEXITCODE)" }
    $script:again = @()   # only the step that was stopped continues; the ones after it start afresh
    Write-Host ("   {0:n1}s" -f $t.Elapsed.TotalSeconds)
}

Step "init"      { & $fetch init --aoi (Join-Path $root $Aoi) --ws $ws --profile $wsProfile }
Step "upgrade"   { & $fetch upgrade --ws $ws }   # a workspace made by an older fetcher -> the current contract (no-op otherwise)
Step "fetch"     { & $fetch fetch --ws $ws }
Step "status"    { & $fetch status --ws $ws }
Step "build"     { & $fetch build --ws $ws @again }
Step "terrain"   { & $tiler @comp terrain --ws $ws --out $out --leaf-level $LeafLevel --geom-level $geomLevel --mesh-error $meshError --tex 256 @mask @roadRoom @again }
Step "water"     { & $tiler @comp water --ws $ws --out $out @mask }   # sea (from the OSM coastline); in full runs the fused OSM / national / satellite water of the build step hydro
if (-not $LowRes) {
    Step "buildings" { & $tiler @comp buildings --ws $ws --out $out --textures (Join-Path $root "assets\textures") @profiles }
    $treeArgs = @("--assets", (Join-Path $root "assets\trees"))
    if ($Trees -eq "ez" -and (-not $Only.Count -or "trees" -in $Only)) {
        $treeArgs = @("--assets", (Join-Path $root "assets\trees_ez"), "--textured")
        if (-not (Test-Path (Join-Path $root "assets\trees_ez\trees.json"))) {
            & (Join-Path $root ".venv\Scripts\python.exe") (Join-Path $root "tools\import_ez_trees.py")
            if ($LASTEXITCODE -ne 0) { throw "import_ez_trees failed ($LASTEXITCODE)" }
        }
    }
    Step "trees"     { & $tiler @comp trees --ws $ws --out $out @treeArgs }
    $sw = @()
    if ($Sidewalks) { $sw += "--sidewalks" }
    Step "roads"     { & $tiler @comp roads --ws $ws --out $out --textures (Join-Path $root "assets\textures") @sw }
    Step "furniture" { & $tiler @comp furniture --ws $ws --out $out --assets (Join-Path $root "assets\furniture") }
    Step "power"     { & $tiler @comp power --ws $ws --out $out }   # nothing written without OSM power lines
    Step "airport"   { & $tiler @comp airport --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # nothing written without OSM aeroways
    Step "rail"        { & $tiler @comp rail --ws $ws --out $out }          # OSM railways: track, overhead line, bridges, portals
    Step "structures"  { & $tiler @comp structures --ws $ws --out $out }    # road bridge piers / parapets, tunnel portals
    Step "barriers"    { & $tiler @comp barriers --ws $ws --out $out }      # walls, fences, hedges, guard rails
    Step "greenhouses" { & $tiler @comp greenhouses --ws $ws --out $out }   # greenhouses and plastic-tunnel farmland
    Step "energy"      { & $tiler @comp energy --ws $ws --out $out }        # solar fields, wind turbines, substations
}
Step "landmarks" { & $tiler @comp landmarks --ws $ws --out $out @(if ($LowRes) { $mask } else { @() }) }   # nothing written without landmarks
Step "assemble"  { & $tiler @comp assemble --out $out --validator $validator }
Write-Host "view: python -m http.server 8000 --directory `"$out`"  ->  http://localhost:8000/viewer/"

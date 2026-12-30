# End-to-end run for one AOI: fetch -> build -> terrain / buildings / trees / water / roads / furniture / power / airport
# / rail / structures / waterworks / industry / ships / barriers / plots / pools / greenhouses / energy / masts -> query layer -> assemble + validate.
# Usage: .\run_pipeline.ps1 [-Country es] [-Aoi regions\es\examples\test_aoi.geojson] [-Name manzanares]
#                           [-LowRes [-Exclude manzanares,huelva]] [-BuildingProfile metropolis] [-Only terrain,buildings]
#                           [-Compress] [-Trees ez] [-Resume]
# -Country: the fetcher (<country>-fetch, e.g. es -> spain-fetch) and the regional inputs (regions\<country>\: example
#           AOIs, building zones and profiles, landmarks, overrides). The tiler is the same for every country.
# -Only: run just these steps (init, upgrade, fetch, status, build, blender, terrain, water, buildings, trees, roads, furniture, power,
#           airport, rail, structures, waterworks, industry, ships, barriers, plots, pools, greenhouses, energy, masts, district, landmarks, query, assemble), e.g. to rebuild some layers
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
# -Buildings blender: a detailed district made with Blender (buildings, streets, street furniture) in place of the generated
#           layers inside it; the rest of the area stays as it is. Default "simple": no Blender, every building by the tiler.
#           Needs Blender 5.3; the first run downloads the textures.
# -District: files regions\<country>\districts\*.json (name, center, radius, middle, style; several: separated by commas).
#           A file with "kind": "airport" makes a whole airport (tools/airport.py; example: sevilla_airport.json).
#           A step that was stopped goes on with the blocks that are missing.
#           Default: the middle of the area. -Blender: the Blender executable (default: on the PATH, or the newest one in
#           Program Files). -PinnedGenerator: the version of the generator recorded in this repository instead of its
#           newest one. The step "blender" makes the district; without it (-Only) the one made before is used.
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
    [ValidateSet("simple", "blender")][string]$Buildings = "simple",
    [string[]]$District = @(),
    [string]$Blender = "",
    [switch]$PinnedGenerator,
    [ValidateSet("lowpoly", "ez")][string]$Trees = "lowpoly"
)
$ErrorActionPreference = "Stop"
# lists passed as one "a,b" string (powershell -File, the atlas app) are split here
$Exclude = @($Exclude | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$Only = @($Only | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$District = @($District | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$root = $PSScriptRoot
$fetchers = @{ "es" = "spain-fetch" }   # country -> fetcher executable in .venv\Scripts (add new countries here)
if (-not $fetchers.ContainsKey($Country)) { throw "no fetcher for country '$Country' (known: $($fetchers.Keys -join ', '))" }
# $IsLinux does not exist in Windows PowerShell 5: empty there
$bin = if ($IsLinux) { ".venv/bin" } else { ".venv\Scripts" }
$exe = if ($IsLinux) { "" } else { ".exe" }
$python = Join-Path $root "$bin\python$exe"
$fetch = Join-Path $root "$bin\$($fetchers[$Country])$exe"
$region = Join-Path $root "regions\$Country"
if (-not $Aoi) { $Aoi = "regions\$Country\examples\test_aoi.geojson" }
$tiler = Join-Path $root $(if ($IsLinux) { "tiler/build/linux/tiler" } else { "tiler\build\release\tiler.exe" })
$again = @(if ($Resume) { "--resume" })
$comp = if ($Compress) { @("--meshopt", "--ktx2") } else { @() }
if ($LowRes) { $Buildings = "simple" }
if ($Buildings -eq "blender") { $comp += @("--detail", "all") }   # every layer leaves the districts' ground free
$validator = Join-Path $root "tools\node_modules\.bin\3d-tiles-validator$(if (-not $IsLinux) { ".cmd" })"
# content issues below WARNING left out: the per-tile INFO notes of ~200k tiles overflow the report's JSON string
$validator += " --optionsFile " + (Join-Path $root "tools\validator_options.json")
$ws = Join-Path $root "ws\$Name"
$out = Join-Path $root "tiles\$Name"
if (-not $IsLinux) { $env:Path = "C:\Program Files\nodejs;" + $env:Path }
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
if ($Buildings -eq "blender") {
    Step "blender" {
        $zoneFile = Join-Path $region "zones\zones.geojson"
        if (-not $Blender) { $Blender = (Get-Command blender -ErrorAction SilentlyContinue).Source }
        if (-not $Blender) {
            $Blender = Get-ChildItem "C:\Program Files\Blender Foundation\*\blender.exe" -ErrorAction SilentlyContinue |
                Sort-Object { [version](($_.Directory.Name -replace "[^\d.]", "") + ".0") } | Select-Object -Last 1 -ExpandProperty FullName
        }
        if (-not $Blender) { throw "-Buildings blender needs Blender 5.3 (-Blender <blender.exe>)" }
        if (-not (Test-Path (Join-Path $root "external\blender_procedural_generation\requirements.txt"))) {
            & git -C $root submodule update --init external/blender_procedural_generation
            if ($LASTEXITCODE -ne 0) { throw "git submodule update failed ($LASTEXITCODE)" }
        }
        # what the generator needs besides Blender (quick when it is already there)
        & $python -m pip install --quiet --disable-pip-version-check -r (Join-Path $root "external\blender_procedural_generation\requirements.txt")
        if ($LASTEXITCODE -ne 0) { throw "pip install failed ($LASTEXITCODE)" }
        $common = @((Join-Path $root "tools\district.py"), "--ws", $ws, "--blender", $Blender)
        if (-not $PinnedGenerator) { $common += "--update" }
        if (Test-Path $zoneFile) { $common += @("--zones", $zoneFile) }
        # the districts of this run are the ones in the tileset
        Remove-Item (Join-Path $ws "detail\*\district.json") -ErrorAction SilentlyContinue
        if (-not $District.Count) { & $python @common }
        foreach ($d in $District) {
            & $python @common --district (Join-Path $root $d)
            if ($LASTEXITCODE -ne 0) { break }
        }
    }
}
Step "terrain"   { & $tiler @comp terrain --ws $ws --out $out --leaf-level $LeafLevel --geom-level $geomLevel --mesh-error $meshError --tex 256 @mask @roadRoom @again }
Step "water"     { & $tiler @comp water --ws $ws --out $out @mask }   # sea (from the OSM coastline); in full runs the fused OSM / national / satellite water of the build step hydro
if (-not $LowRes) {
    Step "buildings" { & $tiler @comp buildings --ws $ws --out $out --textures (Join-Path $root "assets\textures") @profiles }
    $treeArgs = @("--assets", (Join-Path $root "assets\trees"))
    if ($Trees -eq "ez" -and (-not $Only.Count -or "trees" -in $Only)) {
        $treeArgs = @("--assets", (Join-Path $root "assets\trees_ez"), "--textured")
        if (-not (Test-Path (Join-Path $root "assets\trees_ez\trees.json"))) {
            & $python (Join-Path $root "tools\import_ez_trees.py")
            if ($LASTEXITCODE -ne 0) { throw "import_ez_trees failed ($LASTEXITCODE)" }
        }
    }
    Step "trees"     { & $tiler @comp trees --ws $ws --out $out @treeArgs }
    Step "crops"     { & $tiler @comp crops --ws $ws --out $out --assets (Join-Path $root "assets\crops") }   # olive groves, vineyards, orchards, arable fields; nothing written without farmland
    $sw = @()
    if ($Sidewalks) { $sw += "--sidewalks" }
    Step "roads"     { & $tiler @comp roads --ws $ws --out $out --textures (Join-Path $root "assets\textures") @sw }
    Step "furniture" { & $tiler @comp furniture --ws $ws --out $out --assets (Join-Path $root "assets\furniture") }
    Step "power"     { & $tiler @comp power --ws $ws --out $out }   # nothing written without OSM power lines
    Step "airport"   { & $tiler @comp airport --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # nothing written without OSM aeroways
    Step "rail"        { & $tiler @comp rail --ws $ws --out $out }          # OSM railways: track, overhead line, bridges, portals
    Step "structures"  { & $tiler @comp structures --ws $ws --out $out }    # road bridge piers / parapets, tunnel portals
    Step "waterworks"  { & $tiler @comp waterworks --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # dams, weirs, piers, breakwaters
    Step "industry"    { & $tiler @comp industry --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # tanks, silos, cranes, container yards
    Step "ships"       { & $tiler @comp ships --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # at their quays, at anchor, in marinas
    Step "barriers"    { & $tiler @comp barriers --ws $ws --out $out }      # walls, fences, hedges, guard rails
    Step "plots"       { & $tiler @comp plots --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # walls, fences, hedges and gates along plot lines
    Step "pools"       { & $tiler @comp pools --ws $ws --out $out --textures (Join-Path $root "assets\textures") }   # swimming pools
    Step "greenhouses" { & $tiler @comp greenhouses --ws $ws --out $out }   # greenhouses and plastic-tunnel farmland
    Step "energy"      { & $tiler @comp energy --ws $ws --out $out }        # solar fields, wind turbines, substations
    Step "masts"       { & $tiler @comp masts --ws $ws --out $out }         # communication masts, chimneys; warning lights of tall buildings
}
if ($Buildings -eq "blender") {
    # its few hundred pictures always stay compressed on the graphics card: four times less memory
    $pack = if ($Compress) { @() } else { @("--ktx2") }
    Step "district" { & $tiler @comp @pack district --ws $ws --out $out }
} elseif (Test-Path (Join-Path $out "district")) {
    Remove-Item -Recurse -Force (Join-Path $out "district")   # of an earlier run with -Buildings blender
}
Step "landmarks" { & $tiler @comp landmarks --ws $ws --out $out @(if ($LowRes) { $mask } else { @() }) }   # nothing written without landmarks
Step "query"     { & $tiler query --out $out }   # heights and lines of sight anywhere (contract/query.md); after every change of a layer
Step "assemble"  {
    # the look of the viewer: github.com/Sanmopre/talos-style. Not worth stopping for: without it the viewer only looks bare
    $style = Join-Path $root "external\talos-style\web"
    if (-not (Test-Path (Join-Path $style "talos.css"))) { & git -C $root submodule update --init external/talos-style }
    $look = if (Test-Path (Join-Path $style "talos.css")) { @("--style", $style) } else { @() }
    & $tiler @comp assemble --out $out --validator $validator @look
}
Write-Host "view: python -m http.server 8000 --directory `"$out`"  ->  http://localhost:8000/viewer/"

# The pipeline on Windows: an area of the map -> a 3D Tiles folder. This only hands its arguments to tools\pipeline.py, where
# everything is explained; the steps are in tiler\layers.json.
#
# .\run_pipeline.ps1 [-Country es] [-Aoi regions\es\examples\test_aoi.geojson] [-Name manzanares]
#                    [-Compress] [-NoPack] [-Sidewalks] [-BuildingProfile metropolis] [-LeafLevel 17] [-PhotoRes 0.5] [-RawPhoto]
#                    [-LowRes [-Exclude manzanares,huelva]]                 background terrain for large areas
#                    [-Buildings simple]                                    no detailed districts: no Blender, much faster
#                    [-District regions\es\districts\madrid_latina.json] [-Blender blender.exe] [-UpdateGenerator]
#                                        the detailed districts (default: the zones drawn in atlas); the version of the generator
#                                        recorded in this repository, or with -UpdateGenerator the newest one
#                                        (-PinnedGenerator: the one that is checked out, whatever it is)
#                    [-Only terrain,buildings] [-Only changed]              just these layers, or those that are out of date
#                    [-Horizon 200]                                         km of land around the area, 0: none
#                    [-Around 25]                                           km of towns and woods on that land, 0: none
#                    [-Resume]                                              go on with a run that was stopped
#                    [-Jobs 2]                                              layers made at the same time
param(
    [string]$Country = "es",
    [string]$Aoi = "",
    [string]$Name = "manzanares",
    [int]$LeafLevel = 0,
    [double]$PhotoRes = 0,
    [double]$Horizon = -1,
    [double]$Around = -1,
    [switch]$LowRes,
    [string[]]$Exclude = @(),
    [string]$BuildingProfile = "",
    [string[]]$Only = @(),
    [switch]$Compress,
    [switch]$NoPack,
    [switch]$Sidewalks,
    [switch]$RawPhoto,
    [switch]$Resume,
    [ValidateSet("", "detailed", "simple", "blender")][string]$Buildings = "",
    [string[]]$District = @(),
    [string]$Blender = "",
    [switch]$PinnedGenerator,
    [switch]$UpdateGenerator,
    [int]$Jobs = 0
)
$ErrorActionPreference = "Stop"
# $IsLinux does not exist in Windows PowerShell 5: empty there
$python = Join-Path $PSScriptRoot $(if ($IsLinux) { ".venv/bin/python" } else { ".venv\Scripts\python.exe" })
if (-not (Test-Path $python)) { throw "no Python environment in .venv: see docs\getting-started.md" }
$list = @((Join-Path $PSScriptRoot "tools/pipeline.py"), "--country", $Country, "--name", $Name)
if ($Buildings) { $list += @("--buildings", $Buildings) }
if ($Aoi) { $list += @("--aoi", $Aoi) }
if ($LeafLevel) { $list += @("--leaf-level", $LeafLevel) }
if ($PhotoRes) { $list += @("--photo-res", $PhotoRes.ToString([cultureinfo]::InvariantCulture)) }
if ($BuildingProfile) { $list += @("--building-profile", $BuildingProfile) }
if ($Blender) { $list += @("--blender", $Blender) }
if ($Jobs) { $list += @("--jobs", $Jobs) }
if ($Exclude) { $list += @("--exclude", ($Exclude -join ",")) }
if ($Only) { $list += @("--only", ($Only -join ",")) }
if ($District) { $list += @("--district", ($District -join ",")) }
if ($Horizon -ge 0) { $list += @("--horizon", $Horizon.ToString([cultureinfo]::InvariantCulture)) }
if ($Around -ge 0) { $list += @("--around", $Around.ToString([cultureinfo]::InvariantCulture)) }
if ($LowRes) { $list += "--low-res" }
if ($Compress) { $list += "--compress" }
if ($NoPack) { $list += "--no-pack" }
if ($RawPhoto) { $list += "--raw-photo" }
if ($Sidewalks) { $list += "--sidewalks" }
if ($Resume) { $list += "--resume" }
if ($UpdateGenerator) { $list += @("--generator", "newest") } elseif ($PinnedGenerator) { $list += @("--generator", "as-is") }
& $python @list
if ($LASTEXITCODE -ne 0) { throw "the pipeline failed ($LASTEXITCODE)" }

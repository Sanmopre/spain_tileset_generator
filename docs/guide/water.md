# Water

Sea, rivers, lakes and reservoirs: OSM, IGN hydrography, satellites and bathymetry.

OSM alone misses water (unmapped ponds, salt pans, marsh lagoons, river stretches), draws dry stream beds as water,
and the DEM's water level is the one the LiDAR saw, often a low reservoir. Three more sources fix this:

| source | fetch | what it adds |
|---|---|---|
| IGN Hidrografía (INSPIRE HY-P, the BTN25 water), OGC API Features | `hydro` | lakes, reservoirs and ponds with name, type, permanence (permanent / seasonal / sporadic) and mapped water level; permanent and seasonal watercourses; wetlands (marshes); dams with crest height |
| JRC Global Surface Water 1984-2021 (Landsat, 30 m) | `gsw` | how often each place was water (occurrence %) |
| EMODnet Digital Bathymetry (~115 m) | `bathymetry` | the sea floor (only where the coastline download found a coast) |

The build step `hydro` (after `osm`, before `landcover`) fuses them with OSM into `water_bodies` and
`water_courses` (see [contract/workspace.md](workspace.md) and `build/hydro.py`):

* **Matching.** An OSM water polygon that overlaps an IGN body takes IGN's name (if OSM has none), type,
  permanence and level, and the crest of a dam touching it. IGN bodies OSM lacks are added.
* **Satellite water.** Places that GSW saw as water at least half the time *and* that ESA WorldCover 2021 classes
  as water, away from all mapped water, become water bodies (salt pans, marsh lagoons). Requiring both keeps out
  land reclaimed since 1984 and one-off floods. Within 40 m of the sea it is a beach that the tide wets, and is left out.
* **Permanence.** Water that is mostly not there gets `draw = 0`: OSM `intermittent=yes` / `seasonal=*`,
  IGN sporadic or seasonal bodies (unless GSW saw them wet at least 40 % of the time), and OSM streams that run
  along IGN seasonal watercourses. The land cover leaves it to SIOSE, and the water layer leaves it out
  (`--seasonal` draws it anyway).
* **Watercourses.** IGN permanent natural watercourses with no OSM water within 40 m (150 m for the same river
  name) are added as rivers, 5 m wide (IGN's class for permanent axes is 5-20 m), turned to run downhill.
* **Rivers with their real width.** A river that is only a line, and that no water area covers, becomes an area where
  WorldCover sees its water (about 14 m and wider); narrower ones stay ribbons. Stretches up to 400 m that
  bridges or trees hide keep the width beside them. Checked on 10 km of the Tajo at Toledo, which OSM also maps as an area:
  the measured river has 95 % of the mapped one's area.
* **Rivers that run downhill.** Pieces of rivers mapped as areas (`water_bodies.river = 1`) have a surface that follows the
  course: every cross-section takes a level from the DEM, never rising downstream, smoothed except at weirs and dams, where
  the water falls. They were flat like lakes before: up to 9 m wrong on the 10 km of the Tajo around Toledo.
* **Beds.** Rivers, lakes and reservoirs have a bed in the terrain, `norm/water.tif` (level, depth under the DEM, flow; see
  `fetch_core/build/waterbed.py`). The DEM keeps the water surface, and only the drawn ground goes down to the bed. The
  depths are **estimates** (`depth_source` in the metadata): of rivers from their width; of reservoirs from the height of the
  water over the valley floor behind the dam, rising to nothing at the end of every arm; of lakes from their size and the slopes
  around them. A survey replaces them: put GeoTIFFs with the height of the bed (metres above sea level, any CRS) in
  `<ws>/raw/bathymetry/inland/` and run `spain-fetch build --steps hydro` again.
* **Wetlands.** IGN wetlands are painted as wetland where SIOSE says bare ground or sand (tidal mud flats).

**The shore** (`tiler waterside`, `tiler terrain`):

* **Reeds, cattails and rushes** stand along quiet fresh water: ponds, lakes, slow stretches of rivers. Not on rock, in
  towns or at weirs, and hardly any at reservoirs, whose level goes up and down. They move in the wind like the crops.
* **Rocks** lie in the bed where a river falls (weirs, rapids), and at its banks.
* **Wet banks.** The ground up to about half a metre above the water is darker and smoother (`--no-wet-banks` leaves it as it is).
* **What stands in the water.** Bridge piers (`structures`, `rail`) and rocks carry the property `in_water`: "longitude latitude
  height radius" in degrees and metres, with a ";" after each. A viewer can draw the current around them.

**The sea's edge** (build step `shore`, after `horizon`; `fetch_core/build/shore.py`):

* **A floor that rises to the coast.** The elevation models end at the coastline and EMODnet knows nothing of the last hundred metres. Off a
  beach the floor now falls by 2 %, off rocks steeply, and quays and moles stand in the full depth. A client can lower
  the sea with the tide, and the beach lies bare.
* **Sand under the water.** The aerial photo shows water there. What lies above the lowest spring tide gets the colour of the beach
  behind it, wet, and the surf in the photo disappears.
* **The sea's own colours.** `norm/sea/colours.png` is the photo without surf, boats and glitter: sand, rock and seagrass seen through the shallows,
  and brown water off a river's mouth. Alpha says how much is known there. Around the area it is the satellite's.
* **Boats afloat.** Ships at sea and floating jetties have the motion `afloat` ([moving.md](moving.md)): they rise and fall with the
  tide, a gangway with one end.

**Floods** (fetcher `floods`, build step `floods`): the official maps of how deep the rivers flood the land once in 10, 100 and 500
years (SNCZI, 25 m grid) become the height of the water's surface in `norm/flood/`, smooth, and under the ground where the map is dry. The maps
cover the rivers that were studied; elsewhere there is no flood. Only spain-fetch has them.

Both folders go into the tileset beside the tiles, for clients that know them. Both pictures have north up and east right,
in the plane that touches the Earth at `middle` (longitude, latitude) and is `size_m` wide and high.

| file | what it holds |
|---|---|
| `sea/sea.json` | `foreshore` (true: the floor rises to the beach, so a tide can fall), `colours` (the picture's name), `far_color` (linear RGB far out) |
| `flood/flood.json` | `years`, `size` (cells), `levels`, `flow`, `fastest` (m/s), `attribution` |
| `flood/levels.bin` | zlib; little-endian float32, from the north row by row, each cell one ellipsoidal height of the water (m) per entry of `years` |
| `flood/flow.png` | the current of the 100 year flood: red east, green north, 128 is still, 127 steps are `fastest` |

An old workspace: `fetch --only floods`, `build --steps hydro,landcover,shore,floods`, then the tiler's `terrain`, `water`,
`waterworks`, `ships` and `waterside`.

In the tiler, a standing body whose IGN level is above the DEM's median, by at most `--max-level-raise` (10 m)
and not above its dam's crest, is drawn at the IGN level: the water reaches the mapped shore instead of the
drought-time one in the photo. Each water feature's metadata says `source` (osm, ign, osm+ign, gsw, coastline),
`persistence`, `level_source` (dem, ign, sea, course, channel), `occurrence_pct`, `depth_max` and `depth_source`
(survey, dam, width, shore). Vertices of water with a bed carry in `COLOR_0` alpha how much of the bed the water hides; the
flow direction in `TEXCOORD_1` is longer than 1 where the river falls (white water). Under the sea the DEM is EMODnet's
sea floor (never above -1 m) instead of a flat -5 m, so depth-based water shading has real depths there.
Workspaces built before this step still work: the tiler and the land cover fall back to the OSM layers, and without
`norm/water.tif` water is flat and has no bed (run the build steps `hydro` and `landcover` again, then the tiler's `terrain`, `water`,
`waterworks`, `structures`, `rail` and `query`).

Results (December 2026), inside each buffered AOI (what the tiles hold):

| area | before (OSM) | after |
|---|---|---|
| Manzanares | 22 standing, 4 rivers | 21 standing (+1 IGN reservoir, La Garganta; -2 OSM ponds tagged intermittent), the same 4 rivers; Santillana, La Garganta and one pond at their IGN level (Santillana 895 m instead of 892 m, dam crest 897 m). Land cover: 29 km of OSM streams that are intermittent (OSM tag) or seasonal (IGN) are no longer painted as water. The 5 IGN river pieces OSM lacks (1.7 km) lie in the chunk margin, outside the AOI |
| Huelva 10 x 10 km | 66 standing (24.1 km2), 14 rivers (98.5 km) | 92 standing: +27 satellite pieces (+6.0 km2, +25 %: the Bacuta salt pans and lagoons in the Odiel marshes, which SIOSE calls built-up or wetland), +1 IGN pond, -2 OSM ponds tagged intermittent and seen wet under 30 % of the time; 5 sporadic IGN ponds not added. 37 rivers: +23 IGN marsh channels (caños, esteros) and streams, +21.9 km. IGN wetland repaints 0.7 % of the area (mud flats SIOSE calls bare) |
| Huelva low resolution (100 km) | sea floor flat at -5 m | sea floor from EMODnet: mean -12.6 m, -4.8 m near the coast at 37.15 N to -22.7 m 10 km out |

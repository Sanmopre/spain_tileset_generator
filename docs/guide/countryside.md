# The working countryside, and its animals

Farmyards, bales, irrigation booms, quarries, firebreaks, pasture fences, huts and wells, farm tracks with ruts, and where animals live.

The build step `countryside` (after `crops` and `plots`) decides what stands where; `tiler countryside` draws it. On an existing
workspace: `spain-fetch build --ws <ws> --steps countryside`, then `tiler countryside`, and `tiler trees` (firebreaks) and
`tiler roads` (ruts) once.

| what | where it comes from | what is drawn |
|---|---|---|
| Farmyards | OSM `landuse=farmyard`, farm buildings in the open | tractors, trailers, balers, harrows, stacks of bales, silos, fuel tanks |
| Bales | two in five fields of stubble (step `crops`) | round or square ones in the rows the baler leaves |
| Irrigation booms | round fields among those that SIGPAC declares as irrigated | a centre, spans of 48 m on wheels, an end arm, cut to the length of the field |
| Quarries | OSM `landuse=quarry` | heaps of sand, grit, gravel and rock, an excavator, a loader, dump trucks, a crusher with its belt where there is room |
| Firebreaks | OSM `man_made=cutline`, `cutline=firebreak` | a bare strip without trees |
| Pastures | declared to SIGPAC (62 to 65); where it has none, OSM `landuse=meadow`, `animal_keeping`, `natural=grassland` | cattle fence, sheep net or dry-stone wall with gates; troughs and feeders |
| Huts, wells, hives | OSM `man_made=water_well`, `amenity=watering_place`, `man_made=beehive`, else a few in the pastures | stone huts, round shepherds' huts, wells, troughs, beehives |
| Tracks | `highway=track` on earth, 2.2 m and wider | two worn ruts with a grassy middle, in place of an even strip |

Yards, quarries, booms, firebreaks, pastures and mapped wells are data. **What stands in a yard, the bales, the fence of a pasture and
its herd are in no source: they are estimated**, always the same way for the same place. Nothing overlaps: a thing is only put where its
footprint is free of buildings, streets, water, trees, fences and everything put before it (`Ground` in
`fetch_core/build/countryside.py`). Tables: `rural_things`, `rural_lines`, `firebreaks`, `animal_paths`, `bird_places`. They can be
corrected by hand; the tiler draws what they say.

## Animals

Animals move, so the tiles hold none. `tiler countryside` writes `countryside/animals.json`, and `assemble` names it in the root
tileset (`asset.extras.digital_twin.animals`). [Iris](https://github.com/Sanmopre/Iris) draws and moves them; other clients can ignore it.

```json
{"herds": [{"species": "pig", "ref": "334815,4258336", "paths": [[[-4.89485, 38.45778, 641.91], [-4.89470, 38.45790, 641.70]]]}],
 "birds": [{"species": "swift", "ref": "...", "count": 25, "middle": [-1.727, 38.918, 700.1], "radius": 120, "outline": [[-1.727, 38.918]]}]}
```

* `paths`: one line per animal, the places where it grazes (longitude, latitude, ellipsoidal height). At each stop the animals keep apart,
  and all lines stay inside the pasture, clear of trees, walls and water.
* Iberian pigs live under oaks (declared pasture with trees, or more than five trees per hectare; stubble and fallow land under oaks
  counts too), as do cattle and sheep. On open pastures there are sheep, cattle and now and then goats.
* Pigeons live on mapped squares, storks on churches, swifts over dense parts of towns, gulls over harbours.

The models of the things are drawn by `tools/models/farm.py` (`tools/make_model_assets.py --only farm`).

Examples: `regions/es/examples/pozoblanco_dehesa_aoi.geojson` (oaks, pigs, sheep), `albacete_pivots_aoi.geojson` (irrigation booms),
`albacete_quarry_aoi.geojson` (quarry, farms, a village with storks).

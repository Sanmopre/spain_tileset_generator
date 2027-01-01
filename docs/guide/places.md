# Cemeteries, beaches, salt pans, landfills, windmills and lifts

Places that have things of their own, which no other layer draws.

The build step `places` (after `countryside`) decides what stands where; `tiler places` draws it. On an existing workspace: run the steps
`osm` and `places` of `spain-fetch build`, then `tiler places`, and `tiler buildings`, `tiler trees` and `tiler water` once (they leave out what
the places replace).

| what | where it comes from | what is drawn |
|---|---|---|
| Cemeteries | OSM `landuse=cemetery`, `amenity=grave_yard`; the long narrow buildings in them | those buildings become walls of niches; a white wall (unless the map has one) with a gate where the path comes in, rows of tombs, family vaults, a cross, cypresses along the main paths |
| Beaches | OSM `natural=beach` by the sea or a large lake | with a town behind them: blocks of straw parasols with beds, coloured umbrellas, a beach bar with its wooden walk every 200 to 300 m, showers, lifeguard towers, pedal boats. Elsewhere a few umbrellas |
| Salt pans | OSM `landuse=salt_pond` | every pond in the colour that it has in the aerial photo, or dry as the photo has it, a crust of salt along its edge, sluices, heaps of salt |
| Landfills | OSM `landuse=landfill` | one open face of waste, where the photo shows it (else on flat bare ground), with the compactor, a lorry and a net against the wind, pressed bales, gas wells on the finished part |
| Windmills | OSM `man_made=windmill`, or a name that says so; else three or more round buildings of 5 to 10 m in a row on a ridge | a white mill with its cap, sails and tail pole in place of the building, all of a ridge facing about the same way |
| Lifts and cable cars | OSM `aerialway=chair_lift`, `gondola`, `cable_car`, `drag_lift` and the like, with their mapped pylons and stations | masts with their wheels, two sagging ropes, chairs (as wide as the map says), cabins or T-bars, a station at each end; no trees under it |

Outlines, pylons, stations, mills and the colour of the ponds are data. **What fills a cemetery, a beach or a landfill is estimated**, always
the same way for the same place, and nothing overlaps (`Ground` in `fetch_core/build/countryside.py`). On a beach things start where the
ground is 0.7 m over the sea, because the coast of the map can lie some metres off the one in the photo. Where the sea has tides they start above
the highest one: 2.1 to 2.6 m on the Atlantic coast, 1.7 m in the Canary Islands (`dry_above` in `fetch_core/build/places.py`).

Where no pylons are mapped, a lift gets one at every bend and every 90 m. The rope is as high as it must be for a chair or cabin to clear the
ground. A cable car can hang on a landmark: give that entry of `landmarks.yaml` the height of the rope, `rope_m: 69`, as the two
towers in the port of Barcelona have.

Tables: `place_things`, `place_lines` (walls, nets and lifts; `heights` has the height of the rope over the ground at each support), `place_areas`
(its `drop` names the layers that leave out what they have there) and `place_trees`. They can be corrected by hand; the tiler draws what they say.

The models are drawn by `tools/models/places.py` (`tools/make_model_assets.py --only places`).

Examples: `regions/es/examples/consuegra_mills_aoi.geojson` (12 windmills), `nevada_lifts_aoi.geojson` (9 lifts),
`barceloneta_aoi.geojson` (beaches, a gondola and the cable car of the port), `santapola_salt_aoi.geojson` (64 salt ponds).

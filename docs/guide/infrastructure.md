# Infrastructure

Power lines, railways, bridges and tunnels, walls and fences, energy, airports, and the lights of all of them.

## Power lines

The osm build step keeps overhead power lines (`power=line`, `minor_line`, and `cable` tagged overhead) as
`osm_power_lines` with voltage, cables and circuits, and the tower, pole, portal and terminal nodes on them as
`osm_power_supports` (those are no longer street furniture). `tiler power` draws them by voltage: lattice
towers with suspension insulator strings for 110 kV and up (single circuit in a triangle, double circuit with three
arms a side when `circuits=2` or six cables) and for 30-110 kV lines, concrete poles with a cross-arm and pin
insulators for distribution lines, and wooden poles with a bundled cable below 1 kV. Towers stand on the mapped
nodes and the line ends, with `height=*` when tagged (else 28-46 m by voltage, 22 m, 12 m, 8 m). Where the mapping
leaves gaps longer than the class's span, the line's other vertices and evenly spaced towers fill them. Cross-arms
bisect bends. Conductors and the earth wire hang as parabolas with each class's sag, kept clear of the ground at
mid-span. Every triangle carries its line's OSM id, voltage, circuits, name and operator. Huelva: 102 lines, 620
supports (472 mapped), 579 spans, 0.67 M triangles in 129 tiles, in 0.5 s.

## Railways, bridges and tunnels, barriers, greenhouses, energy

The osm build step also writes `osm_railways`, `osm_barriers`, `osm_greenhouses`, `osm_energy` (plant, generator and
substation areas, closed ways included) and `osm_energy_points` (generators such as wind turbines, and transformers).
A building tagged `building=greenhouse` now goes to `osm_greenhouses` only. Each layer has its own command. Every
tile has a simple version for afar and a full one that replaces it within about 220 m (`--detail-error 5`). They are procedural meshes, with copies of `assets/models` for what repeats, with one property-table row per OSM way or area, plus the material tagging below.

| command | draws |
|---|---|
| `rail` | ballast bed, concrete or timber sleepers every 0.6 m with their fastenings, and steel rails with their real profile; tram tracks lie in paving; rails at the tagged gauge (Iberian 1668 mm by default for `railway=rail`), one track per `tracks=*`, 4.3 m apart. Electrified lines get the contact wire and catenary with masts and cantilevers every 50 m. Bridges are straight decks with piers. Tunnels get portals at their ends. Underground subway lines are left out. |
| `structures` | road bridges: a cornice and a concrete barrier with a steel rail (railings on footbridges), beams under the deck where there is 5 m of room, end walls, and round piers under a cross beam about every 28 m where the deck is 2.5 m above the ground (the deck itself stays in `roads`). Bridges that the map lists with the buildings (table `bridges`) bring their own deck; those of stone or brick are arched, with half-round buttresses. Piers move up to 11 m along the bridge, or are left out, to keep clear of the streets and tracks below. Road tunnels: a headwall with coping, wing walls and an arched bore that gets dark. |
| `tunnels` | road tunnels to drive through: walls, ceilings, lamps, signs, emergency exits, and the walls of their ramps, see below |
| `helipads` | roof decks, slabs, clearings and platforms at sea where helicopters land, see below |
| `waterworks` | dams, weirs, piers, breakwaters, groynes and quays (OSM, plus the crest heights and missing dams of the national hydrography), see below |
| `stations` | railway platforms with their roofs, shelters, benches, screens and name signs, signals, buffer stops, kilometre posts, and trains parked on sidings, see below |
| `motorway` | direction signs and gantries with real names, exits, kilometre and SOS posts, guard rails, noise barriers, toll plazas and petrol stations, see below |
| `industry` | ports and industry: storage tanks, silos, cooling towers, cranes, container yards, conveyors and pipes above the ground, refinery units and flares, see below |
| `ships` | the ships and boats that lie in ports, marinas and at anchor in the aerial photo, see below |
| `countryside` | farmyards, bales, irrigation booms, quarries, pasture fences, huts and wells, and the list of birds: [see there](countryside.md) |
| `places` | cemeteries, beaches with parasols and bars, salt pans, landfills, windmills, ski lifts and cable cars: [see there](places.md) |
| `barriers` | walls by `material=*` (brick, stone, concrete, whitewashed plaster by default), city walls with crenels, retaining walls, hedges with leaves, fences (diamond mesh on posts, or wooden rails), guard rails (posts every 2 m with a W-beam), jersey barriers. Heights come from `height=*` or the type. |
| `greenhouses` | greenhouse farmland (`landuse=greenhouse_horticulture`) as rows of 8 m plastic tunnels, 3.5 m high, along the field's long axis, following the ground. Greenhouse buildings as film walls with arched roof bays and steel gutters. |
| `energy` | solar fields as tables of modules tilted 25° to the south on posts, 9 m apart, cut to the area, with a perimeter fence (a plant with mapped arrays draws only the arrays, and panels on a mapped building are rooftop panels, left out). Wind turbines: tapered tower, nacelle and three blades (`hub_height`, `rotor:diameter`, else 80 m and 90 m). Substations: gravel pad, fence, transformers and (45 kV and up) steel gantries with insulators. |

| `masts` | communication towers and masts, chimneys and water towers (`man_made=*`, table `osm_masts`), and the warning lights of tall buildings. Lattice towers with four braced legs, guyed masts, poles, all with panel antennas and dishes; tapered chimneys, as wide as mapped. Masts on a building are left out, chimneys and water towers that are one are not ([false objects](false-objects.md)). |

**Dams, piers and breakwaters** (`tiler waterworks`, build tables `osm_waterworks` and `osm_waterworks_areas`):

* Dams. Where the elevation model holds the dam, its faces follow the ground level by level, smoothed along the crest, so an arch
  dam keeps its curve and no terrain sticks out. Where it does not, they get the slope of their kind (`dam:type`, `material`).
  The crest is level, at the height of the IGN or of the ground, with parapets, lamps and joints between the blocks; the road on
  it lies on the slab (`tiler roads` takes the crest from the same code). The reservoir is drawn up to its face, and
  `tiler terrain` lowers the smeared ground there. An embankment keeps its grown-over side and gets rock armour
  towards the water. Tall concrete dams get a **spillway**: openings
  through the crest with radial gates between piers and a bridge over them, a chute down the face with side walls, a basin at its foot, and
  an **intake tower** in the reservoir with a footbridge. Where the map says nothing about them, their places are chosen: the
  spillway over the deepest ground downstream. In every opening lies a sheet of the material `falling_water`; its texture
  coordinates say how far the gates must be open for it to run and how long the water has been falling, so that a viewer can
  move it and open as many gates as it likes. Other viewers show it as standing white water.
* Breakwaters, groynes, quays. Each stretch of the outline is land, a quay wall (kerb, slabs, bollards, fenders, ladders) or
  a slope of rock armour, chosen by the height behind it and how open the water in front is. Nearby, every stone is an
  instance of 16 broken blocks.
* Quays, moles and breakwaters carry their outline as the property `solid_outline` (longitude and latitude by turns, a ";" at its end): waves stop
  there. Piers on piles let them through.
* Piers. `floating=yes`: pontoons with guide piles, cleats, posts and a gangway; otherwise a timber or concrete deck, above the spring tide of its coast, on piles down
  to the sea floor.
* Tagged `height`, `width` and `material` win over the defaults. Workspaces built before this layer need `spain-fetch build` again.
* Pictures: `assets/textures/waterworks`, written by `tools/import_waterworks_textures.py`.

**Ports and industry** (`tiler industry`, build step `industry`, tables `industry_objects`, `industry_lines` and `industry_areas`):

* The build step reads what OSM has (`man_made=storage_tank / silo / gasometer / crane / goods_conveyor`, `man_made=pipeline` with
  `location=overground` or `overhead`, cooling towers, light masts, and round buildings on industrial ground, which are tanks too),
  and decides what each one looks like from its size, `content=*`, `height=*` and `colour=*`. The tiler only draws what the
  tables say, so a table can be corrected by hand.
* It adds what belongs there and the map leaves out, marked `estimated = 1` (also in the tiles): dykes and walkways between tanks,
  the conveyor over a row of silos, and in container terminals (`industrial=container_terminal` and the like) the cranes along the
  quay, the stacks with their yard cranes, high masts and paving. The direction of the stacks comes from the aerial photo. Nothing
  stands on a street, a railway, a building, or on another of its kind.
* Tanks: cone, dome or floating roof, gas spheres, lying gas tanks, LNG, stainless steel, concrete, open basins, gas holders,
  digesters. Silos: corrugated steel (flat or on a hopper) and batteries of concrete cells with their head house. Cranes:
  ship-to-shore (some with the boom up), yard gantries on tyres, portal jib cranes, mobile harbour cranes, shipyard gantries,
  travel lifts, tower and pillar cranes. Containers are instances of 18 boxes whose sides, doors and roofs have
  their places in one picture (`container_box.jpg`), with the names of three shipping lines that do not exist. Boxes inside a pile,
  which nobody can see, are left out.
* Levels of detail: the shapes; within about 800 m (`--detail-error`, 1080 lines) wheels, machinery, pipes and lettering; within
  about 260 m (`--close-error`) railings, stairs, ladders, cabin frames, valves and the corner posts of containers. Far away the
  shapes of four tiles are drawn as one (`--far-level`). In code: a detail mesh with `Mesh::close` set sends its small parts there
  (`Pen::fine()`; railings, stairs and ladders do so by themselves).
* Numbers and letters on cranes, tanks and containers are cut out of `marks.png`; `tools/make_industry_textures.py` draws it and
  knows the places (`BOX`, `MARKS`), which `industry_pen.hpp` and `industry_models.cpp` repeat.
* The floodlights of high masts (light group `port/apron`: clients light the ground under groups that end in `apron`) and the
  lamps of cranes (`port/cranes`, which only glow) are lit at night. `tiler terrain` lies 0.5 m lower under the paving, so that it never shows through. What is over 100 m, or near a runway, gets red warning lights.
* `buildings`, `trees` and `furniture` leave the places of `industry_areas` empty (their `drop` column). In container yards that
  includes small buildings that Overture found in satellite pictures: those are stacks of containers.
* Refineries: the map has their tanks but hardly ever their process units. The build step looks for these in the aerial photo (ground
  that is neither green nor plain, with hard shadows and bright steel) on the ground of refineries and chemical works, and fills it
  with units: distillation columns, reactors, furnaces, heat exchangers, compressor sheds, a catalytic cracker, air coolers and pipe
  racks between them, plus cooling cells and a chimney. All of it is `estimated`: the place is real, the kind of unit is not.
* Flares (`man_made=flare`): guyed, lattice or plain stacks with a pilot flame at the tip. The flame is one still shape of surface
  `flame` (its thermal backing `fire` is at 1300 K), with the flare's number in the red vertex colour and `v` running up the flame, so
  that a client can move it. Iris does, and lights the surroundings with it.
* Overture, the source used without a Geofabrik extract, has no `man_made=crane`:
  there all the cranes are estimated ones.
* Pictures: `assets/textures/industry`, drawn by `tools/make_industry_textures.py`. Examples: `tarragona_port_aoi.geojson`,
  `algeciras_port_aoi.geojson`, `san_roque_refinery_aoi.geojson` (refinery and tanker jetties). Workspaces built before this layer need `spain-fetch build` again.

**Railway stations and trains** (`tiler stations`, build step `stations`, tables `station_objects`, `station_areas` and `station_lines`):

* Platforms come from the map (`railway=platform`), are fitted to the tracks beside them (1.72 m from the middle of a track, 1.42 m for
  trams) and follow the height of the rails, which `tracks.hpp` shares with `tiler rail`. A station without mapped platforms gets two.
* What a platform has on it is made up from its size (`estimated = 1`), always the same for the same map: roofs, shelters, benches, bins,
  lamps, clock, screens, machines, stairs to the underpass, and signs with the name of the station. Nothing overlaps.
* **Trains stand on sidings, yards and depots only.** The build step looks for the tracks that a train needs on its way from one edge of the map
  to another; those stay empty, and so do tracks at platforms, bridges and level crossings. A parked train is commuter, high speed (standard
  gauge), metro, tram or freight, as its track allows. Every car stands on its two bogies on the track.
* Signals, dwarf signals and buffer stops are the mapped ones, or stand where the ends of platforms and sidings need them. Main signals show red.
* The step also completes `osm_railways.electrified` where the map does not say it (Overture never does): from the national map, or for trams,
  standard gauge and lines of two tracks and more.

**Motorways, tolls and petrol stations** (`tiler motorway`, build step `motorway`, tables `motorway_objects`, `motorway_lines` and `motorway_areas`):

* Exits of motorways and trunk roads: signs at 1000 m and 500 m (or 300 m), a gantry before the exit (an arm from the verge where the median has no
  room), painted stripes in the wedge, a crash cushion, a board with chevrons and the number of the exit. The names are the real ones: `destination=*`
  of the streets behind the sign, or the signposts of Overture.
* Kilometre posts stand at the places of the national map, on both carriageways, with an SOS post every 2 km. Guard rails go along the median and in
  front of what one could hit; noise barriers are mapped ones, and stand where a motorway passes many houses. Marker posts every 50 m.
* Toll plazas are groups of `barrier=toll_booth`: islands with booths between the lanes, a roof over all, a light over every lane. Petrol stations
  (`amenity=fuel`) get a roof (the mapped one, or one where there is room), pumps, a price sign with the name, air and water. The band of the roof has the
  usual colour of the brand; no logos are used.
* **Nothing stands on a carriageway, and there are no vehicles.** Motorways without `lanes=*` get their number of lanes from the width of the asphalt in
  the orthophoto (build step `roadnet`).
* A panel is a text column `signs` (JSON) in `motorway_objects`, so a sign can be corrected by hand. `<exit>`, `<down>`, `<upright>` are symbols,
  `{red:N-603}` is a plate of another colour.

Models of both: `assets/transport` (`tools/make_transport_assets.py`, shapes in `tools/models/trains.py`, `stations.py` and `motorway.py`), each with three levels of
detail. Letters: `assets/textures/transport/letters.jpg`, drawn from the font Overpass, which follows the letters of road signs (`lettering.hpp`). Screens,
lamps and signals carry an emissive factor; lamps under roofs are in the material `light#canopy`, which clients switch on at night.
`trees`, `furniture` and `buildings` leave the places of `station_areas` and `motorway_areas` empty (their `drop` column).

**Ships** (`tiler ships`, table `ships`, made by build step `industry`):

* The build step finds the ships that lie in the aerial photo, at quays, at jetties, in marinas and at anchor, and measures the
  place, direction, length and beam of each. The kind (container ship, tanker, gas carrier, bulk carrier, cargo ship, car carrier,
  ferry, fast ferry, cruise ship, tug, trawler, yacht, motor boat, open boat) comes from its size and from what stands at that quay.
  Long rows of small boats become pontoons with boats at them. Ships are moored clear of quays, piers and each other.
* Ships lie only where they can come to: on the sea, on water that a passage of 20 m joins to it, and at a port on a low river whose
  mouth is outside the area (Seville). Other water has at most small boats, at its piers and in its marinas.
* Without a photo, some quays get ships that fit them (`estimated = 1`).
* The hull reaches below the water, which clients draw at sea level. Container ships carry instances of the same 18 boxes as the
  yards. Names, flags and company marks are left out.
* The ships do not move, and they stand as they were on the day of the photo.

A tunnel way only gets a portal at an end where it leaves the ground. That means a surface way (not a tunnel, layer
0 or above) continues it there, and no other tunnel way does: OSM splits long tunnels into several ways, and
underground stations are not portals. Bernabéu: 101 railway ways (46 portals), 64 road bridges and 163 road tunnel
portals, 2,635 barriers (0.97 M triangles), 1 solar field (23 rooftop arrays skipped) and 5 substations.

## Road tunnels

The map says where a tunnel starts and ends, not how deep it runs. The build step `roadnet` works that out
([roads/tunnels.py](../../fetch-core/src/fetch_core/roads/tunnels.py)): a tunnel lies deep enough to pass under the ground, the streets and
the tunnels above it with 4.8 to 5.3 m of room (garages and service roads 3.1 to 3.9 m), and climbs to its mouths at 6 %, steeper only
where a crossing would be cut open otherwise. The same heights are in `roads.xml` and in the SUMO network, so traffic runs on the road that is drawn.

* An elevation model shows a ramp as a dent with soft edges. The step closes the dent ([build/ramps.py](../../fetch-core/src/fetch_core/build/ramps.py)),
  so that pavements and streets beside a ramp are level up to its wall. The road keeps the depth that was measured in the dent.
* `tiler tunnels` draws walls, ceilings, lamps every 9 m, fans, exit signs, SOS posts, emergency doors, the face over each mouth with its height sign,
  and retaining walls with a parapet along the ramps. `tiler terrain` cuts the ground open over the ramps; no other layer puts anything there.
  The ground of a detailed district is cut open in the same way: nothing that stands there (parked cars, benches) reaches over a ramp, and the wall
  down the edge of its ground does not hang into a tunnel.
* Lamps burn day and night (`tunnel/lamps`). The roads stay empty.
* A short "tunnel" under a house on ground level stays a passage on the ground.
* Heights (query layer): from a point in a tunnel the surface below is its road, from above it is the street on top.
* Limits: inclination, depth and fittings are estimates, not surveyed. Where two levels cross in too little room a ramp can come out steep or a street open;
  the report of the step counts these ("open under streets or houses").

## Helicopter landing places

The build step `helipads` takes every `aeroway=helipad` and `heliport` of the map and decides what it is: a deck on a **roof** (raised, with safety net, stairs,
green lights round the edge, windsock), a **slab** on the ground, or a **field** in the country (a cleared circle with white stones). Pads of hospitals get
the white cross with the red H. Sizes and markings follow the European rules for heliports (CS-HPT-DSN): lights at most 5 m apart, a white edge of 30 cm,
the yellow touchdown circle, a windsock of 2.4 m. Platforms at **sea** are listed in `regions/<country>/overrides/platforms/*.json`, because the map does not
have them: for Spain Casablanca and Gaviota, both drawn in one generic shape. Detailed districts have them too: `tools/district.py` tells the
generator to leave the ground of a slab and its safety area free and to give a house under a deck a flat roof, and `tiler helipads` measures that house: the deck
stands over everything on its roof.

## What a city has listed

Madrid publishes its traffic signs, street lamps, traffic lights, benches, bins, drinking fountains, picnic tables and bicycle stands with their exact place (datos.madrid.es, CC BY 4.0).
The fetcher `city_objects` reads them inside the area, and the build step `osm` puts them into `osm_street_furniture` with `listed` = `city`; objects of the map that are
the same one are marked `twice` and left out. `tiler furniture` draws them where they stand: signs with their own plate (70 kinds), lamps with the kind and colour of
light that is listed. Anything that would stand in a carriageway is moved to its edge. Other cities: a fetcher that writes the same columns is enough.
Cycle lanes come from OpenStreetMap: the city's file is on a server that refuses programs.

Wind turbines: `build/turbines.py` gives a turbine its rotor and hub height from its model, its power or its neighbours where the map has no size.

## Airports

Where OSM maps an airport (`aeroway=*`), a full run adds an `airport` layer: runways, taxiways (with curved fillets at junctions) and aprons as
textured pavement with ICAO Annex 14 markings, yellow taxiway centrelines, holding positions, mandatory signs,
stand lead-in lines, lights and windsocks. The geometry is OSM's; the markings are drawn from the ICAO rules
(threshold stripes by runway width, designators from `ref`, touchdown zone by landing distance), so any airport
OSM maps with runway `ref`s and `width`s gets them. Runways and wide taxiways have paved shoulders, taxiways a double
yellow edge line, and the pavement is worn: rubber where wheels touch down, tyre tracks, sealed cracks
(`assets/textures/airport`, drawn by the generator's `scripts/airport_textures.py`). Before that, `spain-fetch build` grades the DEM under the
pavement (the `airport` step), so runways are smooth along and level across, and the terrain, the pavement and
building ground heights agree.

Most airports have no lights, holding positions or signs in OSM. What the map lacks is worked out from the ICAO layout,
each kind on its own ([airport_lights.hpp](../../tiler/src/airport_lights.hpp)): edge, threshold and runway end lights; centreline, touchdown zone and
900 m of approach lights for runways 45 m wide and 1,800 m long or more, 420 m of simple ones for smaller ones; a PAPI at each end; blue
taxiway edge lights; holding positions with their red signs where a taxiway comes near a runway; direction signs before the junctions of
taxiways with a `ref`; windsocks. Posts and signs keep clear of roads, railways and buildings.

**Airports in full detail (optional).** The buildings and aprons can be made with Blender, like the detailed districts:

```powershell
.\run_pipeline.ps1 -Aoi regions\es\examples\sevilla_airport_aoi.geojson -Name sevilla -District regions\es\districts\sevilla_airport.json
```

A district file with `"kind": "airport"` makes the whole airport of the workspace ([tools/airport.py](../../tools/airport.py)): terminals with their halls behind
glass, passenger bridges, control tower, hangars, cargo sheds, car parks, stands with markings and equipment, floodlights, fences. What
each building is follows from its type, name and place on the map; stands are worked out from the gates, the terminal's
walls and the taxi lines. `aircraft` is the share of the stands with a parked aircraft (default 0.5; 0 leaves all of them empty for your own
traffic); nothing ever stands on a runway, a taxiway or a road. `center` and `radius` limit it to a part of a large airport, `lettering` is
the name on the terminal, `look` its roof and colours. In the atlas it is the choice "detailed airport". The airport layer
ends exactly where the detailed ground begins.

Airports OSM lacks or maps wrongly can be drawn by hand: a GeoJSON per airport in
[regions/es/overrides/aeroways/](../../regions/es/overrides/aeroways/) with the same OSM tags as properties (`aeroway=runway` with `ref`,
`width`, `surface`; `taxiway`; `apron` polygons; `threshold`, `holding_position`, `windsock` points), plus polygons
with `"role": "replace"` that clear the OSM aeroways inside them. The osm build step merges them (osm_id
`override:<file>:<n>`), and everything after it (grading, markings, lights, land cover) treats them like OSM. Example:
[ceus.geojson](../../regions/es/overrides/aeroways/ceus.geojson), the CEUS test centre near Moguer, which OSM still tags as under
construction, traced from the 0.5 m orthophoto (decision 41).

A runway in an override file can also be graded straight: `"grade": "straight"` makes it one constant slope from
end to end, level across, without the 2 m limit of the normal grading, so no bump of the DEM survives. The ends sit
on the ground unless `"ele:start"` / `"ele:end"` give their heights (orthometric metres; start is the line's first
vertex). Changing these needs only `spain-fetch build --ws ws/<name> --steps airport` (building heights follow), then
the tile layers. CEUS uses it: 50.97 m to 59.04 m over 1,996 m, +0.40 % (decision 47).

Land cover can be corrected the same way: polygons in [regions/es/overrides/landcover/](../../regions/es/overrides/landcover/) with a `class`
(a name or id from classes.yaml, e.g. `"sand"`) replace SIOSE, OSM land and WorldCover inside them, under buildings,
roads, aeroways and water. The class decides the generated trees, so a `sand` or `grass` polygon clears them and a
`forest` one plants them. Rebuild with `spain-fetch build --steps landcover`, then the `trees` and `terrain` layers
(the terrain carries the class per pixel). Example: [ceus.geojson](../../regions/es/overrides/landcover/ceus.geojson), the cleared sand
along the CEUS runway, which SIOSE maps as forest (decision 45).

![Barajas, runway 36L threshold: a top-down render of the generated airport geometry (approach from the right)](../images/barajas_threshold.png)

## Lights: directional, flashing, switchable

A lamp is a small mesh whose material has `extras.light: true` and an emissive strength. Any glTF viewer shows it as
a glowing surface. More extras say how it behaves, for a client that reads them
([Godot Digital Twin](https://github.com/Sanmopre/godot_twin) does):

| extra | meaning |
|---|---|
| `light_group` | the path the lamp is switched by, see below |
| `light_beam` | [horizontal, vertical] half angles in degrees. The lamp is a flat lens that shines along its normal; without a beam it shines to all sides |
| `light_below` | [r, g, b], the colour seen from below the axis of the beam: a PAPI unit is white above and red below |
| `light_flash` | [period, on, phase] in seconds of UTC, so lamps with the same numbers flash together |
| `light_hours` | `"night"` or `"day"`: lit only then |
| `light_intensity` | its light compared with an ordinary runway lamp: how far it is seen |

Groups are paths, and switching one switches everything under it:

| group | lamps |
|---|---|
| `airport/<code>/<runway>/papi`, `edge`, `threshold`, `approach`, `centreline`, `touchdown` | one runway, e.g. `airport/SVQ/09-27/papi`. The code is the aerodrome's `ref`, or `airport` when OSM has none |
| `tunnel/lamps` | the lamps of road tunnels, day and night |
| `heliport/<code>/perimeter`, `heliport/<code>/windsock` | the green lights round a helicopter pad, the lamp at its windsock |
| `platform/<code>/lights` | lamps of a platform at sea |
| `airport/<code>/taxiway`, `airport/<code>/apron` | the rest of the airport |
| `industry/flares` | the flames of refinery flares |
| `industry/plant`, `industry/apron` | lamps on platforms of refinery units (they only glow), and the floodlights that light the ground there |
| `port/apron`, `port/cranes` | floodlights of high masts and lamps of cranes in ports (at night) |
| `sports/apron` | floodlights of sports grounds (at night) |
| `obstruction/<kind>` | warning lights: `wind_turbine`, `power_line`, `building`, and the masts by their OSM kind (`mast`, `tower`, `communications_tower`, `chimney`, `water_tower`) |
| `city/street_lamps` | the street lamps of `tiler furniture`, mapped or placed (at night, see Street lighting) |
| `city/shops`, `city/shops/evening`, `city/shops/always` | the light of shop fronts of `tiler buildings`: until they close, until late (bars, restaurants), all night (at night) |
| `district/<name>` | street lamps, signs and lit rooms of a district made with Blender (also on materials without `light`) |

**Street lighting.** OSM maps few of the lamps of a town. `tiler furniture` lights every street with buildings beside it that has none
mapped ([street_lighting.hpp](../../tiler/src/street_lighting.hpp)): rows of lamps along the kerbs, on one side in turn or on both
sides of wide avenues, tall road lights along big roads, lanterns on the walls of narrow lanes. They keep off carriageways, buildings,
trees and whatever else stands there. `--no-street-lamps` leaves only the mapped ones. All the lamps of a street have one colour:
sodium orange, warm or neutral white, chosen by its name and class. Every lamp, mapped or not, is also a point of light in its tile, seen
from as far as the tile; its `light_intensity` is 9 for a lamp 8 m high and grows with the square of the height, so a client can tell
how high it hangs (8 m x sqrt(intensity / 9)) and light the ground below. Iris does.

**Shop fronts.** The shops on the ground floor of simple buildings have windows with a room behind them and a sign (drawn for this
project by `tools/make_shop_textures.py`; the names are kinds of shop, in Spanish). They are emissive materials with `lit_share`, like the rooms of
detailed buildings, and every second window has a point of light for the pavement in front of it.

**Runway lights.** Each lens points the way the real one does. Edge lights are white, and yellow over the last 600 m
or third of the runway. Threshold lights are green towards the approach and red from the runway. Centreline lights turn
red and white over the last 900 m, and red over the last 300 m. Lights are drawn where OSM maps them, and worked out where it does not (see Airports).

**PAPI.** A bar of four units 9 m apart, the nearest one 15 m from the runway's edge. They are set to 3.5°, 3.17°,
2.83° and 2.5°, the nearest to the runway the steepest, so on a 3° slope the pilot sees two white and two red,
and four red or four white when too low or too high.

**Warning lights.** Up to 45 m a structure has a steady red lamp on top. Above that the lamp on top flashes red 40
times a minute, all of them together, with steady red lamps every 50 m or less below it. Wind turbines carry theirs on
the nacelle, and a white flash by day. Lit is what stands 100 m or more above the ground, and what comes near the
surfaces kept free around a runway: from 30 m high within 4 km, rising 5 % beyond, lower in line with the runway and beside
it (at least 10 m). The rule for the 4 km around a runway is stricter than ICAO Annex 14 (45 m), to allow for ground
higher than the runway, and there every line of 110 kV or more is lit on all its towers. It is meant to look right, not
to be a survey of which obstacles are lit in reality.

# Sports, leisure and building sites

The build step `grounds` plans them from OpenStreetMap, and `tiler sports` and `tiler sites` draw them.

## Sports and leisure

| on the map | what is drawn |
|---|---|
| `leisure=pitch` with its `sport` | football (11, 7 and 5 a side), rugby, tennis, padel, basketball, handball, futsal, volleyball, fronton and mixed courts, with their lines, goals, nets, baskets, glass and wire cages |
| `leisure=track` | the lanes of an athletics track with its lines; cycle tracks keep their own shape |
| `leisure=playground`, `playground=*` | swings, slides, climbing frames, seesaws, spring animals and nets on rubber or sand, with a low fence and benches |
| `leisure=fitness_station`, `sport=skateboard` | outdoor gyms, skateparks with ramps and rails |
| `leisure=golf_course` | greens with flags, bunkers, tees, fairways |
| `tourism=camp_site`, `caravan_site` | tents, caravans, motorhomes, bungalows and their pitches |
| `sport=bullfighting`, `building=bullring` | the ring with its sand, fences, rows of seats and roofed galleries |

* **A field is divided into its courts.** The map often has one outline for four tennis courts. The step finds how many real courts fit, which way they
  lie, and gives them their true size. The size of the ground also decides between football for 11, 7 or 5 when the map does not say.
* **The surface comes from the map or from the photo.** `surface=*` wins; otherwise the average colour of the orthophoto tells blue, green or red courts,
  clay, grass and sand apart.
* **The ground is level.** Courts are levelled in the elevation model (neighbours share one level), with a short slope around them.
* **Nothing overlaps.** Stands, dugouts, benches and floodlights are placed only where no building, road, tree or mapped fence is. Floodlights belong to the
  light group `sports/apron`.

## Building sites

`landuse=construction` and `building=construction`. A site gets a hoarding with a gate towards the nearest street, a pit or a half-built block with its floors, columns,
formwork and scaffolding, one or more tower cranes that clear the houses around and do not reach each other, huts, containers, heaps of earth and sand, stacks of
pipes, bricks and steel, diggers and lorries. How far the work has got is the same on every build of the tiles. Sites that are really roads, railways or
tunnels under construction only get earth and machines. Every tower crane carries its red warning light.

## Running

```
spain-fetch build --ws ws/madrid --steps osm
spain-fetch build --ws ws/madrid --steps grounds
tiler sports --ws ws/madrid --out tiles/madrid
tiler sites  --ws ws/madrid --out tiles/madrid
```

then `terrain`, `trees`, `furniture`, `buildings`, `query` and `assemble`, because these leave out what stands there now. The pictures of the surfaces are in
`assets/textures/sports` (CC0, Poly Haven, made by `tools/import_sport_textures.py`).

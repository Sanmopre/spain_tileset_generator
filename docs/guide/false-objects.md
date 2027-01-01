# False objects

Things in the tiles that are not so in the world: a chimney with windows, a bridge as a block of flats, a tree through a roof. Some are
avoided when the map is read, the rest is listed after every run.

## What is no house (build step `forms`)

Maps keep chimneys, bell towers and city gates with the buildings, and a building gets floors and windows. The step `forms`
([forms.py](../../fetch-core/src/fetch_core/build/forms.py)) runs after `lidar` and sorts them out:

| What | How it is found | What becomes of it |
|---|---|---|
| bell, clock and defence towers | `man_made=tower` with `tower:type`, `building=bell_tower`..., or a part of a church that is slender and higher than its middle | a building of its own with the form `tower`: closed walls, arched openings and a clock only under the roof, a steep roof. A tower mapped inside a church is cut out of it |
| chimneys, water towers, communication towers | `man_made=*`, or a round thing without a name, at most 12 m wide and much higher than that | leaves the buildings; the layer `masts` draws it, as high and wide as it is |
| gates, windmills, lighthouses, walls | `building=gate`, `historic=city_gate`... | the form `plain`: walls without windows and doors. Known ones get a [model of their own](sports-and-building-sites.md) |
| bridges | the type `bridge` of some maps, or a name that begins with puente, pont, viaducto... and no measured height | left out of the buildings. Where no street runs over one, the layer `structures` draws it from its outline: of stone or brick with round arches, piers and parapets, else as a plain deck on piers. Where the measured ground has the bridge in it as a dam, the ground under it is lowered to that on both sides |
| domes | round parts of churches that are higher than the rest | a round roof |
| trees in buildings | a tree inside an outline | the tree goes; where lidar saw only crowns and no roof, the building does |

A mapped height that lidar contradicts (200 m² and more, 20 % and 4 m too low) is replaced by the measured one.

Workspaces from before need `spain-fetch build --ws ws/<name> --steps osm`, then the layers `buildings`, `trees`, `masts`, `query`.

## The report (`tools/check_objects.py`)

The last step of the pipeline looks at everything that stands in the tileset, in whatever layer, and compares it with the ground, the map and the
lidar. It changes nothing and stops nothing.

| Kind | |
|---|---|
| `floats` | begins over the ground and touches nothing that stands on it |
| `buried` | its top is under the ground |
| `in_water`, `ship_on_land` | a building that stands in water, a ship that does not |
| `overlaps`, `on_road`, `tree_in_building` | two things in one place |
| `too_high`, `too_low` | more than 4 m and 30 % from the measured height |
| `missing` | a building was measured, and nothing stands there |
| `not_measured` | a building where the survey saw none: newer than the survey, or gone |

`tiles/<name>/report/objects.md` is to read, the largest first, with links to the map; `objects.geojson` holds all of them. In atlas the button
**False objects** of an area puts them on the map. To run it alone:

```
.venv/bin/python tools/pipeline.py --name <name> --only check
```

It takes about a minute for 14,000 buildings. The central square kilometres of Madrid went from 131 trees in buildings to 5, and from 216 buildings that
were too low to 99. What is left there is mostly new buildings that the map or the survey does not have yet.

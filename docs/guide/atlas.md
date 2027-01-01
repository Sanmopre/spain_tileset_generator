# atlas: a map of the project, and a launcher

The local web page to look at areas, start and follow runs, and draw which kind of town goes where.

```
.venv\Scripts\python.exe tools\atlas\atlas.py          # Windows; opens http://127.0.0.1:8765/
.venv/bin/python tools/atlas/atlas.py                   # Linux
```

A local web page (Python standard library server, Leaflet map on OpenStreetMap, the PNOA orthophoto or the IGN
base map) that shows what the project holds:

* every workspace under `ws\`: full areas (the high-resolution insets) and lowres backgrounds, with their buffered
  extent, and on demand the chunk grid coloured by download state (done, partial, missing, failed: the sea chunks
  the elevation and imagery services do not cover show as failed);
* per workspace: chunks fetched per source, build steps done, the tiler layers written (with their object counts),
  the validator result, the database contents, a link to the tileset's 3D viewer (served by atlas), and
  the [false objects](false-objects.md) that were found in it, on the map;
* the building zones, the landmarks, the airports and power lines of all workspace databases, and the hand-drawn
  aeroway overrides.

The look of the page, and of the tileset's 3D viewer, is [talos-style](https://github.com/Sanmopre/talos-style), the submodule
`external/talos-style`; nothing of it is copied into this repository. atlas and the
pipeline use the version recorded in this repository (one with changes of your own is left alone); a new
release that fits our pages arrives as a pull request from the branch `style-update` (`.github/workflows/style.yml`). The pipeline gives it to `tiler assemble --style`.

Draw a rectangle or a polygon (or load a GeoJSON), name it and pick the profile (full, or lowres with the full areas
to cut out): atlas estimates the buffered area, the chunks and the download size (from the MB per chunk of the
workspaces fetched so far), saves the AOI as `regions/es/examples/<name>_aoi.geojson` and runs `tools/pipeline.py` on it. An
existing workspace can be updated or rebuilt step by step; its layers are made with the options (compression, sidewalks) of the ones that are there. Jobs run one at a time; the Jobs tab follows
each one: the step it is on, the chunks fetched per source, the build step, the files written by the tiler layers at
work, sources that could not be downloaded, layers that are out of date, and the end of the log. Jobs and logs are kept in `ws\_atlas\jobs\`. `#ws=<name>` (and `&tab=jobs`) in the URL
opens an area.

**Pause and resume.** A job can be paused in the download and in the generation, and resumed another day, also after closing
atlas or switching the computer off: it is saved in `ws\_atlas\jobs\`. "Pause" stops at once; "Pause after this step" lets the
step finish first. Closing atlas with Ctrl+C pauses the running job. A failed, cancelled or interrupted job has the same
"Resume" button. What is kept when a step was stopped halfway:

| stopped in | goes on with |
|---|---|
| fetch | the files still missing (one that was half downloaded starts again) |
| build | the build part it was in |
| terrain | the tiles still missing; the result is the same as without a pause |
| any other layer | the start of that layer |

![A paused job in atlas](../images/atlas_paused_job.jpg)

atlas answers only the page it serves itself: a request from another website that is open in the browser is refused.

What a failure leaves behind, and the same without atlas: [Getting started](getting-started.md#when-something-fails).

**Area types.** This tab draws which kind of town goes where. Draw a rectangle or a polygon (corners snap to the zones next
to it), pick one of the styles of the Blender generator (Andalusian centre, urban, business district, suburb, village,
medieval, industrial, seaside), and set how the zone meets its neighbours: the width of the transition, how strongly the
two types mix inside it, and whether buildings keep their real floors or take those of the type. Zoomed in on a fetched
workspace, the map colours every building with the type it will get, while the sliders move; elsewhere dots show the mix.
"Save" writes `regions/es/zones/zones.geojson`, which the next build reads.

![The Area types tab: two zones and the buildings of their transition](../images/atlas_area_types.jpg)

**Simple or detailed buildings.** [Detailed](detailed-buildings.md) is the default: every zone drawn under "Area types" is made in Blender. The card
of a zone can choose the simple buildings instead, for that zone alone; "New area" and "Update / rebuild" can choose them for the whole area,
or one round district around a spot marked on the map, with two sliders for its radius (up to 1 km) and the ring
around it. The page says what the choice comes to in blocks of 100 m, which is what the time depends on.

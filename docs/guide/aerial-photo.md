# The aerial photo

The terrain wears the orthophoto of PNOA. It was taken on a clear day, so it brings its own sun and its own traffic: black shadows of
buildings and trees, and every car as a flat picture. A client lights the ground again with the sun of its own time of day and puts its
own cars on it, so both would be there twice, and in the evening the shadows would point two ways.

The build step `clean_photo` ([cleanphoto.py](../../fetch-core/src/fetch_core/build/cleanphoto.py)) writes `norm/ortho_clean.tif`, and
`tiler terrain` uses it where it is there. `norm/ortho.tif` stays as it was taken: everything that looks for something in the photo
(crops, ships, sports grounds, roofs) reads that one.

| | how |
|---|---|
| **Where the sun stood** | In squares of 500 m, the heights of buildings and trees throw computed shadows for every time of a day in the month of the flight; the time whose shadows lie best on the dark parts of the photo wins. Strips flown in the morning and in the afternoon lie beside each other, so neighbouring squares vote |
| **Shadows** | Computed from the heights, then moved by up to a few metres to where the photo has its edges. Shaded ground gets the light of the sky alone, so it is multiplied, colour by colour, by how much brighter the same ground is just outside. The rim is painted from both sides. Pavement takes its colour from the pavement in the sun nearby: the shade is lit by the blue sky and would come out blue |
| **Cars** | On streets, car parks and yards (land cover `road` and `built_up`): things as large as cars, or rows of them, that differ from the pavement around. A full car park leaves no pavement to compare with; it is known by its many strong edges. The pavement is drawn on over them, with grain from beside |
| **Roofs over the pavement** | The red rim of tiled roofs that lean over the street in the photo is painted over, too |

Away from buildings and streets nothing changes, nor beyond the area that was fetched, where the buildings are not known. It takes about 10 minutes for 40 km² on four cores, and is left out for photos coarser than
0.6 m (`--low-res`), where neither cars nor the edges of shadows can be seen.

`-RawPhoto` / `--raw-photo` (`tiler terrain --raw-photo`) makes the terrain with the photo as it was taken.

## Limits

* The shade of the crowns of trees on themselves stays, and so do trees in the photo.
* Shadows of things that are not in the database (walls, cranes, buildings that are newer than the map) stay.
* In deep shade the photo holds little more than noise. Pavement comes out with less detail there than in the sun.
* Dark cars on dark asphalt are found less often than bright ones. The roads' own surface covers the carriageway anyway.
* Walls that lean into the photo stay, apart from red roof edges. True orthophotos have none; the IGN service has them for some centres (Seville, Málaga).

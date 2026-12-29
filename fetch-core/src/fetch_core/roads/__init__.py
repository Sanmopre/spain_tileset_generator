"""The curated road network: OpenStreetMap's streets turned into junctions, roundabouts, lanes and turns that fit together.

    ways of the map -> graph.py    one graph: ways cut where they meet, gaps closed, copies removed, attributes made sense of
                    -> rings.py    roundabouts found (also the ones without a tag) and made round
                    -> layout.py   junctions with their outline, streets cut there, lanes, turns, painted lines
                    -> export.py   roads.xml (the format of this project, contract/roads.md), the files of SUMO, and the
                                   layers road_* of the workspace database, which the tiles and the detailed districts draw

So the streets that are seen and the ones traffic is simulated on are the same. build/roadnet.py is the build step."""

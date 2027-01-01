# Things that move by themselves

Flags, turbines, wires, fountains, traffic lights, chimneys: what the tiles say about them, so that a client can move them.

A tileset is a still picture of the world. What moves in reality has a glTF material that says how, and a client that knows
the word moves the vertices, changes the lamp or draws the smoke; every other client shows the thing at rest. [Iris](https://github.com/Sanmopre/Iris)
does it in `TileMotion` and `ChimneySmoke`, from its wind and its clock. Nothing here depends on a time or a wind of the tiles.

| extra of the material | meaning |
|---|---|
| `motion` | the kind of motion, a word of the table below |
| `motion_values` | up to four numbers for it; what is left out is 0 |

"The model" is the frame in which the vertices are written: of the instance for shared models, of the tile otherwise. X is east, Y up, Z south
in tiles, and in a model as it stands before it is turned.

| `motion` | numbers | what it is | what the vertices tell |
|---|---|---|---|
| `rotor` | how far its middle is in front of the tower (m), revolutions a minute at full power for a rotor of 90 m | the blades of a wind turbine | it turns about the z axis of the model, and with the nacelle about the tower |
| `yaw` | | the nacelle | it looks along +z and turns about y |
| `hang` | how easily it swings (1: a power line), how much it flutters, 1: every point swings on its own | wires, washing, bunting | `TEXCOORD_0`: metres below the line between its ends, and a number of its own, 0 to 1, that sets its rhythm |
| `on_wire` | | balls and spacers on a wire | the instance is scaled by `1 + 0.001 x` depth in x and `1 + 0.01 x` rhythm in y, the two numbers of the wire at that place |
| `flag` | how long it is (m) | a flag on a pole | the pole is the y axis of the model, the cloth lies along x |
| `windsock` | | the sock of an aerodrome or a helicopter pad | `TEXCOORD_0`: metres east and north of the pole |
| `jet` | height of the jet (m) | falling and rising water | |
| `ripples` | | water in a basin | |
| `signal` | 0 red, 1 amber, 2 green, 3 do not walk, 4 walk | a lamp of a traffic light | |
| `afloat` | 1: a gangway | a moored ship, a floating jetty: it rises and falls with the tide | a gangway: `TEXCOORD_0` x is how much of it each point follows, 0 on the quay to 1 on the jetty |
| `smoke`, `steam` | radius of the mouth (m, 0: see right), 1 for the chimney of a home | a disc in the mouth of a chimney or cooling tower | without a radius: `TEXCOORD_0` with the radius and how many metres above the disc the smoke begins, or, without it, the width of the disc |

Where they come from:

- **Shared models**: `assets/models` (made by `tools/make_model_assets.py`): fountains, flags, traffic lights, tall chimneys, and
  the turbine, wire balls and spacers, whose words are in `MOTION` of that script.
- **Meshes of the tiler**: a part whose name has `#wire`, `#smoke` or `#steam` gets the motion and keeps its texture coordinates as they
  are (`objmesh.hpp`), one with `#afloat` or `#gangway` the motion `afloat` (jetties; ships, when most in the layer lie at sea): power lines, industrial chimneys, fan and natural-draught cooling towers. The windsocks are in `airport.cpp` and `helipads.cpp`.
- **Detailed districts**: the generator marks its Blender materials (`blender/materials.py`): washing, garlands, wires over the
  street, balcony flags, fountains, traffic lights, chimneys of homes.

The words are the same in the generator, here, in the tile loader (`motion`, `motion_values` as metas of the materials) and in Iris
(`addons/iris_world/motion/tile_motion_shaders.gd`). A new kind needs a line here and one there; a client that does not know it
leaves the thing still.

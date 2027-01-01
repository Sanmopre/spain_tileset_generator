"""Build the building and road texture sets in assets/textures for the tiler.

Sources: Poly Haven (https://polyhaven.com) for buildings, ambientCG (https://ambientcg.com) for roads, both CC0 1.0. They are downloaded once to a cache folder:
  https://ambientcg.com/get?file=<AssetId>_1K-JPG.zip

Usage (from the repository root, with the project venv):
  .venv\\Scripts\\python tools\\import_textures.py [--cache .cache/ambientcg] [--out assets/textures]

What it does, so the tiler only has to map UVs in metres:
  * bakes ambient occlusion and a little of the relief into the colour,
  * writes a normal map and a roughness map beside each facade and roof: reveals, frames, sills and slabs stand out of the wall or lie
    behind it, and glass is smooth,
  * scales every material to its real size and tiles it over a canvas of whole metres, so the result repeats seamlessly,
  * composes facades: wall material + windows (recess shadow, frame, glass, roller blinds or shutters, sill) laid out in
    bays and floors, so one texture repeat is `bay_m * bays` wide and `floor_m * floors` tall,
  * writes textures.json: the texture sets, their real sizes and average colours (for the untextured distant boxes), and the
    rules that pick a facade and a roof from the OSM building type and footprint area.
"""
import argparse
import io
import json
import math
import urllib.request
import warnings
import zlib
import zipfile
from pathlib import Path

import numpy as np
import rasterio
import facades
from rasterio.enums import Resampling
from rasterio.errors import NotGeoreferencedWarning
from rasterio.io import MemoryFile

warnings.filterwarnings("ignore", category=NotGeoreferencedWarning)

PPM = 128  # output pixels per metre (facades); a 1 m window is 128 px

# ambientCG materials: real size (metres) covered by one copy of the source texture (width, height).
MATERIALS = {
    # Poly Haven scans (polyhaven.com, CC0): brought to a mean brightness (linear) with a share of their own colour, and without the
    # blotches that would show the repeat
    "white_plaster_02": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.72, "colour": 0.4, "contrast": 0.35, "flatten": True, "use": "rendered walls"},
    "red_brick_03": {"size_m": [1.0, 1.0], "polyhaven": True, "mean": 0.23, "colour": 0.95, "contrast": 0.85, "use": "exposed brick"},
    "yellow_brick": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.33, "colour": 0.75, "contrast": 0.7, "use": "pale brick of the sixties"},
    "factory_brick": {"size_m": [1.0, 1.0], "polyhaven": True, "mean": 0.21, "colour": 1.0, "contrast": 0.8, "use": "dark brick"},
    "stone_tile_wall": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.42, "colour": 0.8, "contrast": 0.9, "use": "ashlar and stone cladding"},
    "rectangular_facade_tiles": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.30, "colour": 0.5, "contrast": 0.9, "roughness": 0.45, "use": "ceramic cladding"},
    "rectangular_facade_tiles_02": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.24, "colour": 0.9, "contrast": 0.9, "roughness": 0.4, "use": "glazed tiles of the seventies"},
    "exterior_wall_cladding_03": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.6, "colour": 0.6, "contrast": 0.9, "roughness": 0.6, "use": "panels"},
    "rustic_stone_wall": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.27, "colour": 0.55, "contrast": 0.9, "use": "stone houses of villages"},
    "grey_roof_tiles_02": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.13, "colour": 0.8, "contrast": 0.8, "roughness": 0.6, "use": "slate roofs"},
    "tarred_gravel": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.17, "colour": 0.7, "contrast": 0.8, "use": "flat roofs of gravel and tar"},
    "medieval_blocks_02": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.30, "colour": 0.2, "contrast": 0.9, "use": "rubble masonry of villages and churches"},
    "corrugated_iron_02": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.42, "colour": 0.3, "contrast": 0.8, "roughness": 0.5, "use": "industrial cladding"},
    "clay_roof_tiles_02": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.17, "colour": 0.62, "contrast": 0.8, "use": "curved clay tiles (teja)"},
    "concrete_floor_02": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.42, "colour": 0.5, "contrast": 0.7, "flatten": True, "use": "flat roofs, precast panels"},
    "terracotta_floor_tiles": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.25, "colour": 0.6, "contrast": 0.8, "flatten": True, "roughness": 0.85, "use": "paved roof terraces (azoteas)"},
    "withered_grass": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.15, "colour": 0.9, "contrast": 1.5, "use": "the dry grass of farm tracks"},
    "dirt_floor": {"size_m": [2.0, 2.0], "polyhaven": True, "mean": 0.235, "colour": 0.6, "contrast": 0.8, "flatten": True, "use": "the wheel ruts of farm tracks"},
    # ambientCG
    "Concrete034": {"size_m": [4.0, 2.0], "use": "concrete roads, pavements, bridge decks"},
    "Asphalt015": {"size_m": [2.0, 2.0], "use": "asphalt roads (worn wearing course, visible aggregate)"},
    "PavingStones070": {"size_m": [2.0, 2.0], "use": "granite setts: pedestrian streets, village cores"},
    "Ground054": {"size_m": [4.0, 4.0], "use": "granitic sand tracks"},
}

# Facades: wall material, colour multiplier (sRGB, applied to the material), layout, window (tools/facades.py draws them).
#   bays x floors windows per picture; each window is centred in its bay. The canvas is a whole number of repeats of the material.
#   window: w, h: the opening; y: its lower edge above the storey's floor; rise: of the arch; frame, blind, shutter: colours;
#   blind_open: how far blinds are up, picked for each window; surround: width of the stone or plaster band around it
#   years: when such houses were built (assignTextures in tiler/src/buildings.cpp goes by the rules below, not by this)
WHITE, CREAM, ALU, BRONZE, DARK, WOOD, GREEN = [238, 238, 234], [226, 218, 200], [196, 198, 200], [84, 66, 50], [52, 55, 58], [92, 60, 36], [46, 74, 56]
OLD = {"w": 1.05, "h": 2.4, "y": 0.10, "frame": WOOD, "casements": 2, "panes": 3, "panel": 0.5, "reveal": 0.22, "curtain": 0.45, "sill": False, "railing": 1.02}
FACADES = {
    # --- before 1900 and up to the 1930s: tall french windows, balconies, plaster in earth colours
    "plaster_old": {"material": "white_plaster_02", "tint": [0.93, 0.76, 0.50], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                    "bands": [{"y": 3.32, "h": 0.18, "colour": [222, 212, 190], "z": 0.06}],
                    "window": {**OLD, "style": "opening", "surround": 0.17, "surround_colour": [224, 215, 196], "lintel": "cornice", "shutter": GREEN, "leaves": "mixed"}},
    "plaster_noble": {"material": "white_plaster_02", "tint": [0.84, 0.62, 0.52], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                      "bands": [{"y": 3.28, "h": 0.22, "colour": [214, 208, 194], "z": 0.08}], "pilasters": {"w": 0.34, "colour": [214, 208, 194]},
                      "window": {**OLD, "style": "opening", "h": 2.3, "surround": 0.15, "surround_colour": [214, 208, 194], "lintel": "pediment", "belly": True,
                                 "frame": [214, 210, 200], "shutter": [206, 202, 192], "leaves": "mixed"}},
    "stone_ensanche": {"material": "stone_tile_wall", "tint": [1.0, 0.96, 0.88], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                       "bands": [{"y": 3.24, "h": 0.26, "colour": [198, 190, 172], "z": 0.10}],
                       "window": {**OLD, "style": "opening", "rise": 0.28, "surround": 0.2, "surround_colour": [208, 200, 182], "lintel": "beam", "lintel_h": 0.12, "keystone": True,
                                  "frame": [226, 224, 216], "belly": True}},
    "brick_moorish": {"material": "factory_brick", "tint": [1.08, 0.98, 0.90], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                      "bands": [{"y": 3.12, "h": 0.36, "colour": [132, 74, 52], "second": [196, 168, 120], "pattern": "diamond", "z": 0.04},
                                {"y": 0.0, "h": 0.12, "colour": [120, 66, 48], "second": [178, 146, 104], "pattern": "teeth", "z": 0.05}],
                      "window": {**OLD, "style": "opening", "h": 2.45, "rise": 0.5, "brick_arch": [150, 88, 62], "frame": [64, 74, 58]}},
    "whitewash": {"material": "white_plaster_02", "tint": [1.06, 1.06, 1.05], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 2, "ppm": 96,
                  "window": {"style": "opening", "w": 0.95, "h": 1.35, "y": 0.85, "frame": WOOD, "casements": 2, "panes": 2, "reveal": 0.2, "bars": True, "surround": 0.12,
                             "surround_colour": [206, 158, 70], "curtain": 0.4, "shutter": None, "reveal_colour": [214, 212, 206]}},
    "stone_village": {"material": "rustic_stone_wall", "tint": [1.05, 1.02, 0.98], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 2, "ppm": 96,
                      "window": {"style": "opening", "w": 0.9, "h": 1.2, "y": 0.95, "frame": WOOD, "casements": 2, "panes": 2, "reveal": 0.24, "surround": 0.16, "surround_colour": [168, 160, 146],
                                 "surround_foot": True, "lintel": "beam", "lintel_h": 0.2, "lintel_over": 0.1, "shutter": [84, 54, 34], "leaves": "mixed", "curtain": 0.3}},
    # --- 1940 to 1965
    "brick_postwar": {"material": "factory_brick", "tint": [0.98, 0.90, 0.86], "bay_m": 3.0, "bays": 4, "floor_m": 3.0, "floors": 4, "ppm": 96,
                      "window": {"style": "opening", "w": 1.1, "h": 1.45, "y": 0.85, "frame": [222, 220, 212], "casements": 2, "panes": 2, "surround": 0.13, "surround_colour": [212, 206, 192], "quoins": True,
                                 "blind": [96, 112, 88], "blind_open": [0.0, 0.25, 0.6, 0.85, 1.0, 1.0], "curtain": 0.3}},
    "plaster_postwar": {"material": "white_plaster_02", "tint": [0.92, 0.88, 0.78], "bay_m": 3.0, "bays": 4, "floor_m": 3.0, "floors": 4, "ppm": 96,
                        "bands": [{"y": 0.0, "h": 0.10, "colour": [196, 188, 170], "z": 0.04}],
                        "window": {"style": "opening", "w": 1.15, "h": 1.4, "y": 0.9, "frame": [120, 86, 58], "casements": 2, "panes": 2,
                                   "blind": [150, 118, 84], "blind_open": [0.0, 0.3, 0.7, 0.9, 1.0], "curtain": 0.35}},
    # --- 1960 to 1985: the big estates
    "brick_sixties": {"material": "yellow_brick", "tint": [1.0, 0.94, 0.86], "bay_m": 3.5, "bays": 4, "floor_m": 3.0, "floors": 4, "ppm": 96,
                      "bands": [{"y": 0.0, "h": 0.24, "colour": [190, 184, 172], "z": 0.04}],
                      "window": {"style": "opening", "w": 1.75, "h": 1.25, "y": 0.98, "frame": ALU, "casements": 2, "blind": [208, 202, 186], "blind_open": [0.0, 0.2, 0.45, 0.7, 1.0, 1.0], "curtain": 0.4,
                                 "small_every": 4, "small": {"w": 0.75, "h": 0.9, "y": 1.33, "casements": 1}}},
    "brick_apartments": {"material": "red_brick_03", "tint": [1.0, 1.0, 1.0], "bay_m": 3.5, "bays": 4, "floor_m": 3.0, "floors": 4, "ppm": 96,
                         "bands": [{"y": 0.0, "h": 0.22, "colour": [214, 210, 200], "z": 0.03}],
                         "window": {"style": "opening", "w": 1.5, "h": 1.4, "y": 0.9, "frame": [200, 202, 204], "casements": 2,
                                    "blind": [190, 186, 176], "blind_open": [0.0, 0.2, 0.4, 0.6, 1.0, 1.0], "curtain": 0.4}},
    "tile_seventies": {"material": "rectangular_facade_tiles_02", "tint": [1.0, 0.98, 0.96], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 4, "ppm": 96,
                       "bands": [{"y": 0.0, "h": 0.28, "colour": [206, 202, 192], "z": 0.05}],
                       "window": {"style": "opening", "w": 2.3, "h": 1.35, "y": 0.95, "frame": BRONZE, "casements": 3, "blind": [168, 150, 122], "blind_open": [0.0, 0.3, 0.55, 0.9, 1.0], "curtain": 0.45}},
    "plaster_cream": {"material": "white_plaster_02", "tint": [0.98, 0.90, 0.74], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 4, "ppm": 96,
                      "window": {"style": "opening", "w": 1.3, "h": 1.35, "y": 0.9, "frame": WHITE, "casements": 2, "blind": [205, 200, 188], "blind_open": [0.0, 0.15, 0.55, 0.3, 0.85, 1.0], "curtain": 0.35}},
    # --- 1980 to 2005
    "brick_eighties": {"material": "red_brick_03", "tint": [1.22, 1.06, 0.92], "bay_m": 3.5, "bays": 4, "floor_m": 3.0, "floors": 4, "ppm": 96,
                       "bands": [{"y": 0.0, "h": 0.34, "colour": [226, 222, 210], "z": 0.05}, {"y": 0.86, "h": 0.07, "colour": [226, 222, 210], "z": 0.04}],
                       "window": {"style": "opening", "w": 1.6, "h": 1.3, "y": 0.95, "frame": WHITE, "casements": 2, "blind": WHITE, "blind_open": [0.0, 0.3, 0.6, 1.0, 1.0], "curtain": 0.4,
                                  "small_every": 4, "small_step": 0, "small": {"w": 0.8, "h": 1.3, "casements": 1}}},
    "brick_nineties": {"material": "factory_brick", "tint": [1.16, 0.96, 0.84], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 4, "ppm": 96,
                       "window": {"style": "opening", "w": 1.5, "h": 1.45, "y": 0.85, "frame": GREEN, "casements": 2, "surround": 0.16, "surround_colour": [214, 202, 178], "surround_foot": True,
                                  "blind": [212, 206, 190], "blind_open": [0.0, 0.35, 0.7, 1.0, 1.0], "curtain": 0.4}},
    # --- since 2000
    "render_modern": {"material": "white_plaster_02", "tint": [0.90, 0.92, 0.94], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 4, "ppm": 96,
                      "bands": [{"y": 0.0, "h": 0.22, "colour": [206, 206, 204], "z": 0.03}],
                      "window": {"style": "opening", "w": 1.8, "h": 1.5, "y": 0.85, "frame": DARK, "casements": 2, "sill": False, "blind": [122, 124, 126], "blind_open": [0.9, 0.35, 1.0, 0.6, 1.0]}},
    "modern_white": {"material": "exterior_wall_cladding_03", "tint": [1.12, 1.13, 1.12], "bay_m": 3.5, "bays": 4, "floor_m": 3.0, "floors": 4, "ppm": 96,
                     "window": {"style": "opening", "w": 1.15, "h": 2.2, "y": 0.25, "frame": DARK, "casements": 1, "sill": False, "shift": 0.62, "reveal_colour": [96, 98, 100], "reveal": 0.24,
                                "railing": 0.95, "railing_colour": [72, 75, 78], "blind": [104, 106, 108], "blind_open": [0.0, 0.4, 0.75, 1.0, 1.0, 1.0], "curtain": 0.3}},
    "modern_stone": {"material": "stone_tile_wall", "tint": [0.98, 0.93, 0.84], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 4, "ppm": 96,
                     "bands": [{"y": 0.0, "h": 0.16, "colour": [92, 94, 96], "z": 0.05}],
                     "window": {"style": "opening", "w": 2.4, "h": 1.7, "y": 0.75, "frame": DARK, "casements": 2, "sill": False, "reveal": 0.24, "reveal_colour": [88, 90, 92],
                                "blind": [150, 152, 152], "blind_open": [0.2, 0.5, 0.8, 1.0, 1.0], "curtain": 0.35}},
    "modern_ceramic": {"material": "rectangular_facade_tiles", "tint": [1.0, 1.0, 1.02], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 4, "ppm": 96,
                       "bands": [{"y": 0.0, "h": 0.3, "colour": [224, 224, 220], "z": 0.06}],
                       "window": {"style": "opening", "w": 2.0, "h": 2.15, "y": 0.35, "frame": WHITE, "casements": 2, "sill": False, "surround": 0.08, "surround_colour": [230, 230, 226], "reveal": 0.22,
                                  "railing": 0.7, "railing_colour": [214, 214, 212], "blind": [226, 226, 222], "blind_open": [0.0, 0.4, 0.8, 1.0, 1.0], "curtain": 0.35}},
    # --- houses
    "plaster_white": {"material": "white_plaster_02", "tint": [1.0, 0.99, 0.96], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 2, "ppm": 96,
                      "window": {"style": "opening", "w": 1.05, "h": 1.3, "y": 0.95, "frame": [236, 234, 226], "casements": 2, "panes": 2, "shutter": [62, 84, 62], "curtain": 0.4}},
    "granite_village": {"material": "medieval_blocks_02", "tint": [1.0, 1.0, 1.0], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 2, "ppm": 96,
                        "window": {"style": "opening", "w": 0.9, "h": 1.15, "y": 1.0, "frame": WOOD, "casements": 2, "panes": 2, "lintel": "beam", "lintel_h": 0.25, "lintel_over": 0.15, "reveal": 0.22,
                                   "surround_colour": [196, 190, 176], "curtain": 0.35}},
    "villa_brick": {"material": "white_plaster_02", "tint": [0.98, 0.93, 0.82], "bay_m": 4.0, "bays": 3, "floor_m": 3.0, "floors": 2, "ppm": 96,
                    "bands": [{"y": 2.9, "h": 0.1, "colour": [158, 92, 64], "second": [128, 70, 50], "pattern": "teeth", "z": 0.04}],
                    "window": {"style": "opening", "w": 1.35, "h": 1.4, "y": 0.9, "rise": 0.2, "brick_arch": [160, 94, 66], "frame": WHITE, "casements": 2, "panes": 2, "bars": True,
                               "blind": [226, 224, 216], "blind_open": [0.2, 0.6, 1.0, 1.0], "curtain": 0.4}},
    # --- offices
    "office_glass": {"material": "concrete_floor_02", "tint": [0.8, 0.8, 0.8], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                     "window": {"style": "curtain", "pane_m": 1.5, "spandrel": 0.95, "frame": [74, 78, 82]}},
    "office_blue": {"material": "concrete_floor_02", "tint": [0.8, 0.8, 0.8], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                    "window": {"style": "curtain", "pane_m": 1.0, "spandrel": 0.8, "frame": [150, 156, 160], "tone": [44, 72, 98], "band": [58, 86, 108], "blinds": 0.18}},
    "office_fins": {"material": "concrete_floor_02", "tint": [0.8, 0.8, 0.8], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                    "window": {"style": "curtain", "pane_m": 1.5, "spandrel": 0.7, "frame": [58, 60, 62], "tone": [40, 50, 52], "band": [66, 64, 60], "fins": 0.75, "fin_colour": [196, 188, 172], "blinds": 0.2}},
    "office_ribbon": {"material": "white_plaster_02", "tint": [0.90, 0.89, 0.87], "bay_m": 4.0, "bays": 3, "floor_m": 3.5, "floors": 4, "ppm": 96,
                      "window": {"style": "ribbon", "pane_m": 1.0, "spandrel": 1.55, "frame": [96, 98, 100]}},
    "office_stone": {"material": "stone_tile_wall", "tint": [0.96, 0.92, 0.86], "bay_m": 3.0, "bays": 4, "floor_m": 3.5, "floors": 4, "ppm": 96,
                     "window": {"style": "grid", "pier": 0.7, "spandrel": 0.75, "frame": [70, 66, 60]}},
    # --- halls, and walls without windows
    "metal_white": {"material": "corrugated_iron_02", "tint": [1.32, 1.33, 1.30], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "metal_blue": {"material": "corrugated_iron_02", "tint": [0.46, 0.66, 0.95], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "metal_cream": {"material": "corrugated_iron_02", "tint": [1.30, 1.20, 0.96], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "concrete_panels": {"material": "white_plaster_02", "tint": [0.80, 0.79, 0.76], "bay_m": 4.0, "bays": 2, "floor_m": 4.0, "floors": 2, "window": None, "joints_m": [4.0, 2.0]},
    "metal_industrial": {"material": "corrugated_iron_02", "tint": [0.95, 0.97, 1.0], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "brick_hall": {"material": "factory_brick", "tint": [1.0, 0.94, 0.9], "bay_m": 4.0, "bays": 2, "floor_m": 5.0, "floors": 1, "ppm": 96,
                   "bands": [{"y": 4.7, "h": 0.3, "colour": [150, 96, 72], "second": [120, 70, 52], "pattern": "teeth", "z": 0.05}], "pilasters": {"w": 0.5, "colour": [128, 78, 60], "alpha": 0.35},
                   "window": {"style": "opening", "w": 2.0, "h": 2.6, "y": 1.6, "rise": 0.35, "brick_arch": [150, 92, 66], "frame": [70, 78, 74], "casements": 4, "panes": 5}},
    "plaster_plain": {"material": "white_plaster_02", "tint": [0.97, 0.95, 0.90], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "brick_plain": {"material": "red_brick_03", "tint": [1.0, 1.0, 1.0], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "brick_dark_plain": {"material": "factory_brick", "tint": [1.05, 0.95, 0.88], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "brick_pale_plain": {"material": "yellow_brick", "tint": [1.0, 0.94, 0.86], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "stone_plain": {"material": "stone_tile_wall", "tint": [0.99, 0.95, 0.87], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
    "granite_plain": {"material": "medieval_blocks_02", "tint": [1.0, 1.0, 1.0], "bay_m": 4.0, "bays": 1, "floor_m": 4.0, "floors": 1, "window": None},
}
# Colours that a building's wall may be painted in (linear multipliers of the picture), picked by its osm_id.
PAINT = {
    "plaster_old": [[1, 1, 1], [1.05, 1.12, 1.3], [1.0, 0.8, 0.72], [1.06, 1.18, 1.55], [0.92, 0.95, 1.1], [1.0, 0.9, 0.7]],
    "plaster_noble": [[1, 1, 1], [1.12, 1.35, 1.45], [1.15, 1.3, 1.1], [0.95, 0.95, 1.0]],
    "plaster_postwar": [[1, 1, 1], [1.05, 1.08, 1.12], [0.98, 0.9, 0.8], [0.9, 0.92, 0.95]],
    "plaster_cream": [[1, 1, 1], [1.02, 1.08, 1.25], [1.0, 0.93, 0.85], [0.92, 0.97, 1.1]],
    "whitewash": [[1, 1, 1], [1, 1, 1], [1.0, 0.97, 0.9]],
    "plaster_white": [[1, 1, 1], [1.0, 0.96, 0.86], [1.0, 0.92, 0.8], [0.94, 0.95, 0.97]],
    "villa_brick": [[1, 1, 1], [1.04, 1.08, 1.18], [1.0, 0.9, 0.78]],
    "render_modern": [[1, 1, 1], [1.08, 1.06, 1.02], [0.8, 0.79, 0.77]],
    "brick_apartments": [[1, 1, 1], [1.1, 1.0, 0.92], [0.86, 0.82, 0.8]],
    "brick_eighties": [[1, 1, 1], [0.92, 0.9, 0.88], [1.05, 1.08, 1.08]],
    "metal_white": [[1, 1, 1], [0.92, 0.96, 1.0], [0.9, 0.9, 0.86]],
}

# Roofs: material, size of one texture repeat, and the roof shapes the tiler builds with it.
#   shapes: weighted list (picked by a hash of osm_id) of flat / gabled / hipped / skillion; OSM roof:shape wins when tagged.
#   pitch_deg: slope of pitched roofs; max_rise_m caps the ridge height on wide buildings (the pitch is lowered instead).
ROOFS = {
    "clay_tile": {"material": "clay_roof_tiles_02", "size_m": [4.0, 4.0], "tint": [1.0, 0.97, 0.95],
                  "shapes": ["hipped", "gabled", "gabled"], "pitch_deg": 24, "max_rise_m": 5.0},
    "slate": {"material": "grey_roof_tiles_02", "size_m": [4.0, 4.0], "tint": [1.0, 1.0, 1.02],
              "shapes": ["hipped", "hipped", "gabled"], "pitch_deg": 38, "max_rise_m": 6.0},
    "gravel_flat": {"material": "tarred_gravel", "size_m": [4.0, 4.0], "tint": [1.0, 0.99, 0.97],
                    "shapes": ["flat"], "pitch_deg": 0, "max_rise_m": 0.0},
    "concrete_flat": {"material": "concrete_floor_02", "size_m": [4.0, 4.0], "tint": [0.92, 0.92, 0.92],
                      "shapes": ["flat"], "pitch_deg": 0, "max_rise_m": 0.0},
    "metal_sheet": {"material": "corrugated_iron_02", "size_m": [4.0, 4.0], "tint": [0.85, 0.87, 0.9],
                    "shapes": ["gabled"], "pitch_deg": 10, "max_rise_m": 3.0},
}
# Roofs whose colour was read off the aerial photo (fetch_core/build/roof_photo.py names the kinds): the same materials with their own colour
# taken out, as pale as the vertex colour (at most 1) needs to get to the photo's. "like": the roof above with its maps, shape and surface.
PHOTO_ROOFS = {
    "clay_tile": {"like": "clay_tile", "mean": 0.50, "contrast": 1.5},
    "slate": {"like": "slate", "mean": 0.50, "contrast": 1.3},
    "metal_sheet": {"like": "metal_sheet", "mean": 0.72},
    "gravel": {"like": "gravel_flat", "mean": 0.55, "contrast": 1.2},
    "concrete": {"like": "concrete_flat", "mean": 0.78},
    "red_terrace": {"material": "terracotta_floor_tiles", "size_m": [4.0, 4.0], "mean": 0.66},
}
# Road surfaces: textures repeat in metres (u across the road, v along it). Markings are geometry, not texture.
# Each surface is a colour map (AO baked in, ROAD_PPM px/m) plus a tangent-space normal map at half that resolution
# (roads/<name>_n.jpg, glTF/OpenGL convention), so the grain catches the light as the sun and camera move.
# "variation": the canvas is filled with mirrored copies of the material, picked by smooth periodic noise, plus
# large-scale brightness patches, so the repeat is the whole canvas (8 m) instead of one material copy (2 m).
ROAD_PPM = 128
ROAD_SURFACES = {
    "asphalt": {"material": "Asphalt015", "size_m": [8.0, 8.0], "tint": [0.74, 0.74, 0.75], "variation": 0.08},
    "setts": {"material": "PavingStones070", "size_m": [4.0, 4.0], "tint": [1.0, 1.0, 1.0]},
    "concrete": {"material": "Concrete034", "size_m": [4.0, 4.0], "tint": [0.9, 0.9, 0.9]},
    "dirt": {"material": "Ground054", "size_m": [4.0, 4.0], "tint": [0.93, 0.92, 0.9]},
    # tiler roads --sidewalks: pale concrete slabs (Spanish "baldosa", 40 cm with dark joints) and the kerb stone
    "sidewalk": {"material": "Concrete034", "size_m": [4.0, 4.0], "tint": [1.12, 1.1, 1.06], "joints_m": 0.4},
    "kerb": {"material": "Concrete034", "size_m": [4.0, 4.0], "tint": [1.2, 1.2, 1.18]},
}
# Farm tracks: two wheel ruts of trodden earth 1.5 m apart, dry grass between them and at the edges. The middle of the track is at the
# side of the picture; the tiler (roads.cpp, track()) lays the ruts deeper than the rest.
TRACK = {"earth": "dirt_floor", "grass": "withered_grass", "size_m": [4.0, 8.0], "earth_tint": [0.98, 0.99, 0.94], "grass_tint": [1.05, 0.99, 0.82], "wheels_m": 0.75}
# First matching rule wins: OSM surface=* when tagged, then highway=*. "*" matches anything.
ROAD_RULES = [
    {"surface": ["paving_stones", "sett", "cobblestone", "unhewn_cobblestone", "paving_stones:30"], "use": "setts"},
    {"surface": ["concrete", "concrete:plates", "concrete:lanes"], "use": "concrete"},
    {"surface": ["unpaved", "dirt", "ground", "compacted", "fine_gravel", "gravel", "sand", "earth", "grass", "mud",
                 "pebblestone", "rock"], "use": "dirt"},
    {"surface": ["asphalt", "paved", "chipseal"], "use": "asphalt"},
    {"highway": ["pedestrian"], "use": "setts"},
    {"highway": ["track", "path", "bridleway"], "use": "dirt"},
    {"highway": ["*"], "use": "asphalt"},
]
# Painted lines (on asphalt and concrete only): edges = solid edge lines, centre = dashed centre line.
ROAD_MARKINGS = {
    "line_width_m": 0.15, "edge_inset_m": 0.3, "dash_m": 3.5, "gap_m": 9.0, "end_trim_m": 5.0,
    "color_linear": [0.80, 0.80, 0.78],
    "by_highway": {"motorway": ["edges", "centre"], "trunk": ["edges", "centre"], "primary": ["edges", "centre"],
                   "secondary": ["edges", "centre"], "tertiary": ["edges", "centre"], "motorway_link": ["edges"],
                   "trunk_link": ["edges"], "primary_link": ["edges"], "secondary_link": ["edges"],
                   "tertiary_link": ["edges"]},
    "min_width_m": 5.0,
}

# Pitched roofs need a roughly rectangular footprint: footprint area / minimum-area-rectangle area at least this.
MIN_RECTANGULARITY = 0.6

# First matching rule wins. A rule matches on the OSM building=* type, the footprint area, with "profiles" the building's area
# profile (regions/es/zones/profiles.json; rules without it match any profile) and with "years" the year of construction [from, to):
# the cadastre's, or where nobody knows it a guess from the building's size and neighbours (guessYear in tiler/src/buildings.cpp).
# facades/roofs are weighted lists (repeat an entry to weight it); the tiler picks by a hash of osm_id, so the choice is stable.
# Buildings lower than min_windows_height_m get the facade's plain variant (no half windows on sheds).
FLATS = ["yes", "apartments", "residential", "commercial", "retail", "hotel", "civic", "public", "government", "school", "college", "university", "dormitory", "mixed_use", "construction", "kindergarten"]
FLAT, TILES = ["concrete_flat", "gravel_flat", "gravel_flat"], ["clay_tile"]
RULES = [
    {"types": ["industrial", "warehouse", "factory", "manufacture", "hangar", "transformer_tower", "service"], "years": [0, 1955], "facades": ["brick_hall"], "roofs": ["clay_tile", "metal_sheet"]},
    {"types": ["industrial", "warehouse", "factory", "manufacture", "hangar", "transformer_tower", "service"],
     "facades": ["metal_industrial", "metal_white", "metal_white", "metal_blue", "metal_cream", "concrete_panels"], "roofs": ["metal_sheet"]},
    {"types": ["office"], "years": [0, 1950], "facades": ["stone_ensanche"], "roofs": ["concrete_flat", "slate"]},
    {"types": ["office"], "years": [1950, 1985], "facades": ["office_ribbon", "office_stone", "office_stone"], "roofs": FLAT},
    {"types": ["office"], "facades": ["office_glass", "office_blue", "office_fins", "office_stone", "office_ribbon"], "roofs": FLAT},
    {"types": ["hospital", "commercial", "hotel", "civic"], "years": [1965, 9999], "profiles": ["town", "rural"], "facades": ["office_ribbon", "render_modern", "brick_apartments", "brick_eighties"], "roofs": FLAT},
    {"types": ["hospital"], "facades": ["brick_apartments", "office_ribbon", "brick_eighties"], "roofs": FLAT},
    {"types": ["church", "chapel", "cathedral", "ruins", "wall"], "facades": ["granite_plain", "granite_plain", "stone_plain"], "roofs": TILES},
    {"types": ["shed", "garage", "garages", "barn", "farm_auxiliary", "stable", "hut", "cabin", "roof", "cowshed"],
     "facades": ["granite_plain", "plaster_plain", "plaster_plain", "brick_plain"], "roofs": ["clay_tile", "clay_tile", "metal_sheet"]},
    # city profile: blocks of flats, offices and shops, also when large
    {"types": FLATS, "profiles": ["metropolis"], "years": [0, 1900], "facades": ["plaster_old", "plaster_old", "plaster_noble"], "roofs": ["clay_tile"]},
    {"types": FLATS, "profiles": ["metropolis"], "years": [1900, 1940], "facades": ["stone_ensanche", "plaster_noble", "brick_moorish", "plaster_old"], "roofs": ["clay_tile", "concrete_flat", "slate"]},
    {"types": FLATS, "profiles": ["metropolis"], "years": [1940, 1960], "facades": ["brick_postwar", "brick_postwar", "plaster_postwar"], "roofs": ["clay_tile", "concrete_flat"]},
    {"types": FLATS, "profiles": ["metropolis"], "years": [1960, 1980], "facades": ["brick_sixties", "brick_apartments", "brick_apartments", "tile_seventies", "plaster_cream"], "roofs": FLAT},
    {"types": FLATS, "profiles": ["metropolis"], "years": [1980, 2002], "facades": ["brick_eighties", "brick_eighties", "brick_nineties", "render_modern"], "roofs": FLAT},
    {"types": FLATS, "profiles": ["metropolis"], "facades": ["modern_white", "modern_stone", "modern_ceramic", "render_modern"], "roofs": FLAT},
    # towns: blocks of flats
    {"types": ["apartments", "school", "public", "retail"], "years": [0, 1945], "facades": ["plaster_old", "plaster_old", "brick_moorish"], "roofs": TILES},
    {"types": ["apartments", "school", "public", "retail"], "years": [1945, 1962], "facades": ["brick_postwar", "plaster_postwar"], "roofs": ["concrete_flat", "clay_tile"]},
    {"types": ["apartments", "school", "public", "retail"], "years": [1962, 1982], "facades": ["brick_sixties", "brick_apartments", "plaster_cream", "tile_seventies"], "roofs": FLAT},
    {"types": ["apartments", "school", "public", "retail"], "years": [1982, 2002], "facades": ["brick_eighties", "brick_nineties", "plaster_cream"], "roofs": FLAT},
    {"types": ["apartments", "school", "public", "retail", "commercial", "hotel", "civic"], "facades": ["render_modern", "modern_white", "modern_stone"], "roofs": FLAT},
    {"types": ["*"], "min_area_m2": 1500, "facades": ["metal_industrial", "metal_white", "metal_cream", "concrete_panels"], "roofs": ["metal_sheet"]},
    {"types": ["*"], "min_area_m2": 600, "years": [0, 1945], "facades": ["plaster_old", "stone_village"], "roofs": TILES},
    {"types": ["*"], "min_area_m2": 600, "facades": ["brick_apartments", "plaster_cream", "brick_eighties"], "roofs": FLAT},
    # houses
    {"types": ["*"], "years": [0, 1950], "facades": ["whitewash", "granite_village", "stone_village", "plaster_white"], "roofs": TILES},
    {"types": ["*"], "years": [1950, 1980], "facades": ["plaster_white", "plaster_cream", "whitewash", "granite_village"], "roofs": TILES},
    {"types": ["*"], "years": [1980, 2006], "facades": ["villa_brick", "plaster_white", "brick_nineties", "granite_village"], "roofs": TILES},
    {"types": ["*"], "facades": ["plaster_white", "render_modern", "modern_stone", "villa_brick"], "roofs": ["clay_tile", "clay_tile", "concrete_flat"]},
]
PLAIN = {**{f: "plaster_plain" for f in ("plaster_white", "plaster_cream", "plaster_old", "plaster_noble", "plaster_postwar", "whitewash", "villa_brick", "render_modern", "modern_white", "office_ribbon")},
         **{f: "brick_plain" for f in ("brick_apartments", "brick_eighties", "tile_seventies")}, "brick_sixties": "brick_pale_plain",
         **{f: "brick_dark_plain" for f in ("brick_moorish", "brick_postwar", "brick_nineties", "brick_hall")},
         **{f: "stone_plain" for f in ("stone_ensanche", "modern_stone", "modern_ceramic", "office_stone")}, "granite_village": "granite_plain", "stone_village": "granite_plain"}
MIN_WINDOWS_HEIGHT_M = 3.5


# --- image helpers (arrays are float32, bands x height x width, sRGB 0..255) -------------------------------------------
def srgb_to_linear(c):
    c = np.asarray(c, dtype=np.float64) / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def resize(img, h, w):
    with MemoryFile() as mem:
        with mem.open(driver="GTiff", width=img.shape[2], height=img.shape[1], count=img.shape[0], dtype="float32") as d:
            d.write(img.astype(np.float32))
        with mem.open() as d:
            return d.read(out_shape=(img.shape[0], h, w), resampling=Resampling.average if h < img.shape[1] else Resampling.bilinear)


def read_jpg(data):
    with MemoryFile(data) as mem, mem.open() as src:
        return src.read().astype(np.float32)


def write_jpg(img, path, quality=88):
    img = np.clip(np.rint(img[:3]), 0, 255).astype(np.uint8)
    with rasterio.open(path, "w", driver="JPEG", width=img.shape[2], height=img.shape[1], count=3, dtype="uint8",
                       quality=quality) as dst:
        dst.write(img)
    for aux in path.parent.glob(path.name + ".aux.xml"):
        aux.unlink()


def download(asset, cache):
    cache.mkdir(parents=True, exist_ok=True)
    z = cache / f"{asset}_1K-JPG.zip"
    if not z.exists():
        url = f"https://ambientcg.com/get?file={asset}_1K-JPG.zip"
        print("download", url)
        req = urllib.request.Request(url, headers={"User-Agent": "tiler-asset-import"})
        with urllib.request.urlopen(req, timeout=120) as r:
            z.write_bytes(r.read())
    return z


def fetch_scan(asset, part, cache):
    f = cache.parent / "polyhaven" / f"{asset}_{part}_1k.jpg"
    if not f.exists():
        f.parent.mkdir(parents=True, exist_ok=True)
        url = f"https://dl.polyhaven.org/file/ph-assets/Textures/jpg/1k/{asset}/{f.name}"
        with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "tiler-asset-import"}), timeout=120) as r:
            f.write_bytes(r.read())
    return read_jpg(f.read_bytes())


def to_srgb255(lin):
    return (np.where(lin <= 0.0031308, lin * 12.92, 1.055 * np.power(np.clip(lin, 0, None), 1 / 2.4) - 0.055) * 255.0
            ).astype(np.float32)


def load_maps(asset, cache):
    """(colour sRGB 0..255, unit normals (3, h, w) in the OpenGL convention or None, AO 0..1 or None)."""
    spec = MATERIALS[asset]
    if spec.get("polyhaven"):
        lin = srgb_to_linear(fetch_scan(asset, "diff", cache)).astype(np.float64)
        lum = lin.mean(axis=0, keepdims=True)
        if spec.get("flatten"):
            k = lum.mean() / np.maximum(periodic_blur(lum, 0.12 * lum.shape[1]), 1e-6)
            lin, lum = lin * k, lum * k
        lin = lum + (lin - lum) * spec["colour"]
        lin = np.maximum(lin, 1e-5) * (np.maximum(lum, 1e-5) / lum.mean()) ** (spec["contrast"] - 1)
        n = fetch_scan(asset, "nor_gl", cache) / 127.5 - 1.0
        return to_srgb255(np.clip(lin * spec["mean"] / lin.mean(), 0, 1)), n / np.maximum(np.linalg.norm(n, axis=0), 1e-6), None
    with zipfile.ZipFile(download(asset, cache)) as zf:
        names = zf.namelist()
        pick = lambda suffix: next((n for n in names if n.endswith(suffix)), None)
        col = read_jpg(zf.read(pick("_Color.jpg")))
        nrm = read_jpg(zf.read(pick("_NormalGL.jpg"))) if pick("_NormalGL.jpg") else None
        ao = read_jpg(zf.read(pick("_AmbientOcclusion.jpg"))) if pick("_AmbientOcclusion.jpg") else None
    if nrm is not None:
        nrm = nrm / 127.5 - 1.0
        nrm /= np.maximum(np.linalg.norm(nrm, axis=0), 1e-6)
    return col, nrm, (ao[0] / 255.0 if ao is not None else None)


def load_material(asset, cache):
    """Colour with the normal map and AO baked in (light from the upper left, like a sunny afternoon facade)."""
    col, n, ao = load_maps(asset, cache)
    lin = srgb_to_linear(col)
    shade = np.ones(col.shape[1:], dtype=np.float64)
    if n is not None:
        light = np.array([-0.35, 0.45, 0.82])
        light /= np.linalg.norm(light)
        lam = np.clip(np.tensordot(light, n, axes=1), 0, 1)  # NormalGL: +y is up in the image
        shade *= lam / max(lam.mean(), 1e-6)
        shade = 1.0 + 0.2 * (shade - 1.0)  # keep it subtle: the normal map does the rest
    if ao is not None:
        shade *= ao ** 0.6
    return to_srgb255(lin * shade[None])


def periodic_blur(img, sigma_px):
    """Gaussian blur of (bands, h, w) that wraps around both edges."""
    h, w = img.shape[1:]
    fy, fx = np.fft.fftfreq(h)[:, None], np.fft.rfftfreq(w)[None, :]
    g = np.exp(-0.5 * (fx * fx + fy * fy) * (2 * np.pi * sigma_px) ** 2)
    return np.fft.irfft2(np.fft.rfft2(img, axes=(1, 2)) * g[None], s=(h, w), axes=(1, 2))


def periodic_noise(h, w, scale_px, rng):
    """Smooth noise that wraps around both edges (white noise low-passed in the Fourier domain), mean 0, std 1."""
    white = rng.standard_normal((h, w))
    fy, fx = np.fft.fftfreq(h)[:, None], np.fft.rfftfreq(w)[None, :]
    f = np.fft.irfft2(np.fft.rfft2(white) * np.exp(-0.5 * (fx * fx + fy * fy) * (2 * np.pi * scale_px) ** 2), s=(h, w))
    return (f - f.mean()) / max(f.std(), 1e-9)


def road_maps(asset, cache, mat_size_m, canvas_m, ppm, tint, variation, rng):
    """Road surface colour (sRGB 0..255, AO baked, no lighting) and unit normals over canvas_m at ppm.

    With variation, four mirrored versions of the material (each still seamless with the material's own period) are
    blended by smooth periodic weights, so neighbouring copies differ; mirroring flips the matching normal component."""
    col, nrm, ao = load_maps(asset, cache)
    lin = srgb_to_linear(col) * ((ao ** 0.5)[None] if ao is not None else 1.0)
    if nrm is None:
        nrm = np.zeros_like(col)
        nrm[2] = 1.0
    tw, th = int(round(mat_size_m[0] * ppm)), int(round(mat_size_m[1] * ppm))
    W, H = int(round(canvas_m[0] * ppm)), int(round(canvas_m[1] * ppm))
    nx, ny = W // tw, H // th
    assert nx * tw == W and ny * th == H, (canvas_m, mat_size_m)
    lin_t = resize(lin.astype(np.float32), th, tw).astype(np.float64)
    nrm_t = resize(nrm.astype(np.float32), th, tw)
    if variation:  # flatten the material's own blotches (they would repeat every copy); the canvas gets its own below
        lum = lin_t.mean(axis=0, keepdims=True)
        lin_t *= lum.mean() / np.maximum(periodic_blur(lum, 0.15 * ppm), 1e-6)
    variants = [(False, False), (True, False), (False, True), (True, True)] if variation else [(False, False)]
    acc_c = np.zeros((3, H, W), np.float64)
    acc_n = np.zeros((3, H, W), np.float64)
    weights = [np.exp(3.0 * periodic_noise(H, W, 0.6 * ppm, rng)) for _ in variants]  # soft winner-takes-most
    total = sum(weights)
    for (fx, fy), wgt in zip(variants, weights):
        c, n = lin_t.copy(), nrm_t.copy()
        if fx:
            c, n = c[:, :, ::-1], n[:, :, ::-1]
            n[0] = -n[0]
        if fy:
            c, n = c[:, ::-1, :], n[:, ::-1, :]
            n[1] = -n[1]  # image rows run down, +y (green) is up
        acc_c += np.tile(c, (1, ny, nx)) * (wgt / total)[None]
        acc_n += np.tile(n, (1, ny, nx)) * (wgt / total)[None]
    if variation:  # mottling: binder-rich and worn spots, oil and dust (small, so the 8 m repeat shows no shapes)
        patch = 0.5 * periodic_noise(H, W, 0.45 * ppm, rng) + 0.5 * periodic_noise(H, W, 0.12 * ppm, rng)
        acc_c *= (1.0 + variation * patch)[None]
    acc_c *= np.asarray(tint, np.float64)[:, None, None] ** 2.2  # tint is in sRGB terms
    acc_n /= np.maximum(np.linalg.norm(acc_n, axis=0), 1e-6)[None]
    return np.clip(to_srgb255(acc_c), 0, 255), acc_n


def track_maps(cache, rng):
    """Colour and normals of TRACK."""
    W, H = (int(v * ROAD_PPM) for v in TRACK["size_m"])
    flat = lambda asset, tint: road_maps(asset, cache, MATERIALS[asset]["size_m"], TRACK["size_m"], ROAD_PPM, tint, 0.10, rng)
    (earth, earth_n), (grass, grass_n) = flat(TRACK["earth"], TRACK["earth_tint"]), flat(TRACK["grass"], TRACK["grass_tint"])
    x = (np.arange(W) + 0.5) / ROAD_PPM
    x = np.where(x > TRACK["size_m"][0] / 2, x - TRACK["size_m"][0], x)[None, :]                         # m from the middle
    wander = 0.05 * periodic_noise(H, W, 1.2 * ROAD_PPM, rng)
    rough = 0.6 * periodic_noise(H, W, 0.10 * ROAD_PPM, rng) + 0.4 * periodic_noise(H, W, 0.025 * ROAD_PPM, rng)
    off = np.abs(np.abs(x + wander) - TRACK["wheels_m"])                                                 # m from the nearer wheel
    bare = 1 / (1 + np.exp((off - 0.27 + 0.055 * rough) / 0.022))
    bare = np.maximum(bare, 0.6 / (1 + np.exp(-(periodic_noise(H, W, 0.16 * ROAD_PPM, rng) + 0.9 * rough - 1.5) / 0.22)))  # and bald places between
    verge = TRACK["size_m"][0] / 2 - 0.34                                                                # it runs out into the bare edge of the field
    bare = np.maximum(bare, 0.85 / (1 + np.exp((verge - np.abs(x) - 0.16 * periodic_noise(H, W, 0.35 * ROAD_PPM, rng) - 0.10 * rough) / 0.05)))
    grey = grass.mean(axis=0, keepdims=True) * np.array([1.05, 1.0, 0.86], np.float32)[:, None, None]
    grass = grass * 0.5 + grey * 0.5                                                                     # (dry grass is paler than its scan)
    lin = srgb_to_linear(earth) * (1 + 0.16 * np.exp(-(off / 0.16) ** 2))[None] * bare + srgb_to_linear(grass) * (1 - bare)
    edge = np.exp(-((off - 0.27) / 0.07) ** 2)                                                           # damp, crumbled edge of the rut
    lin = lin * (1 - 0.18 * edge * (0.6 + 0.4 * np.clip(rough, -1, 1)))
    n = earth_n * bare + grass_n * (1 - bare)
    n /= np.maximum(np.linalg.norm(n, axis=0), 1e-6)[None]
    return np.clip(to_srgb255(lin), 0, 255), n


def write_track(out, cache, seed, manifest):
    img, nrm = track_maps(cache, np.random.default_rng(seed + 100))
    write_jpg(img, out / "roads" / "track.jpg", quality=90)
    write_jpg(normal_to_rgb(nrm, img.shape[1] // 2, img.shape[2] // 2), out / "roads" / "track_n.jpg", quality=92)
    manifest["road_surfaces"]["track"] = {"file": "roads/track.jpg", "normal_file": "roads/track_n.jpg", "size_m": TRACK["size_m"], "material": TRACK["earth"],
                                          "grass": TRACK["grass"], "wheels_m": TRACK["wheels_m"], "roughness": 0.95, "avg_color_linear": average_linear(img)}


def normal_to_rgb(n, h, w):
    """Unit normals -> 8-bit RGB at (h, w), renormalised after the downscale."""
    n = resize(n.astype(np.float32), h, w)
    n /= np.maximum(np.linalg.norm(n, axis=0), 1e-6)[None]
    return (n + 1.0) * 127.5


def tiled(src, size_m, canvas_m, ppm, tint):
    """Canvas of canvas_m (w, h) metres at ppm, filled with copies of src (covering size_m each)."""
    for c, s in zip(canvas_m, size_m):
        ratio = c / s
        if abs(ratio - round(ratio)) > 1e-6:
            raise ValueError(f"canvas {canvas_m} m is not a whole number of repeats of {size_m} m")
    tw, th = int(round(size_m[0] * ppm)), int(round(size_m[1] * ppm))
    tile = resize(src, th, tw)
    nx, ny = int(round(canvas_m[0] / size_m[0])), int(round(canvas_m[1] / size_m[1]))
    img = np.tile(tile, (1, ny, nx))
    return img * np.asarray(tint, dtype=np.float32)[:, None, None]


def rect(img, x0, y0, x1, y1, color, alpha=1.0, z=None, rough=None):
    """Fill [x0, x1) x [y0, y1) (pixels, clipped) with a colour, optionally blended. Bands 3 and 4 of a facade: height above the wall
    (z, metres) and roughness."""
    h, w = img.shape[1:]
    x0, x1 = max(0, int(round(x0))), min(w, int(round(x1)))
    y0, y1 = max(0, int(round(y0))), min(h, int(round(y1)))
    if x0 >= x1 or y0 >= y1:
        return
    if img.shape[0] > 3 and z is not None:
        img[3, y0:y1, x0:x1] = z
    if img.shape[0] > 3 and rough is not None:
        img[4, y0:y1, x0:x1] = rough
    if color is None:
        return
    c = np.asarray(color, dtype=np.float32)[:, None, None]
    img[:3, y0:y1, x0:x1] = img[:3, y0:y1, x0:x1] * (1 - alpha) + c * alpha


def relief(nrm, height, ppm):
    """The material's normals with the steps of the drawn height (metres) added."""
    h = periodic_blur(height[None].astype(np.float64), 0.9)[0]
    gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * ppm / 2
    gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * ppm / 2
    flat = np.abs(height) > 1e-6                             # the wall's own grain is not on glass, frames and slabs
    n = nrm.astype(np.float64).copy()
    n[:2] *= np.where(flat, 0.15, 1.0)
    n[0] -= np.clip(gx, -1.2, 1.2) * n[2]
    n[1] += np.clip(gy, -1.2, 1.2) * n[2]                    # image rows run down, +y is up
    return n / np.maximum(np.linalg.norm(n, axis=0), 1e-6)[None]


def make_facade(name, spec, materials, rng):
    mat, ppm = MATERIALS[spec["material"]], spec.get("ppm", PPM)
    colour = tiled(materials[spec["material"]], mat["size_m"], [spec["bay_m"] * spec["bays"], spec["floor_m"] * spec["floors"]], ppm, spec["tint"])
    return facades.draw(spec, colour, mat.get("roughness", 0.92), ppm, rng)


def window_of(spec):
    """What a client needs to put rooms behind the glass: [bays, storeys, sill, head, width] of the picture, the last three as shares of a
    storey's height and of a bay; glass fronts have panes from pier to pier."""
    win, floor = spec["window"], spec["floor_m"]
    if win["style"] == "opening":
        return [spec["bays"], spec["floors"], round(win["y"] / floor, 3), round((win["y"] + win["h"]) / floor, 3), round(win["w"] / spec["bay_m"], 3)]
    return [spec["bays"], spec["floors"], round(win["spandrel"] / floor, 3), 1.0 if win["style"] == "curtain" else 0.9, 1.0]


def surface_of(spec):
    """What it is made of, for sensors (an id of tiler/src/materials.cpp)."""
    if (spec.get("window") or {}).get("style") == "curtain":
        return "glass"
    return next(s for key, s in (("brick", "brick"), ("facade_tiles", "brick"), ("roof_tiles", "roof_tile"), ("iron", "metal_sheet"), ("gravel", "gravel"), ("concrete", "concrete"),
                                 ("stone", "stone"), ("blocks", "stone"), ("", "plaster")) if key in spec["material"])


def page(a):
    return f"https://polyhaven.com/a/{a}" if MATERIALS[a].get("polyhaven") else f"https://ambientcg.com/a/{a}"


def average_linear(img):
    return [round(float(v), 4) for v in srgb_to_linear(img[:3].reshape(3, -1).mean(axis=1))]


def write_licence(out):
    (out / "LICENSE.txt").write_text(
        "Building and road textures composed by tools/import_textures.py from materials of Poly Haven (https://polyhaven.com) and\n"
        "ambientCG (https://ambientcg.com), "
        "licensed CC0 1.0 Universal (public domain dedication). Windows, shutters and blinds are drawn by the script.\n\n"
        + "\n".join(f"  {a}: {page(a)}" for a in MATERIALS) + "\n",
        encoding="utf-8",
    )


def write_photo_roofs(out, cache, manifest):
    sets = manifest["photo_roofs"] = {}
    for kind, spec in PHOTO_ROOFS.items():
        like = manifest["roofs"].get(spec.get("like"), {})
        material, size = spec.get("material", like.get("material")), spec.get("size_m", like.get("size_m"))
        lin = srgb_to_linear(tiled(load_material(material, cache), MATERIALS[material]["size_m"], size, 128, [1, 1, 1]))
        lin = (lin / lin.mean(axis=(1, 2), keepdims=True)) ** spec.get("contrast", 1.0)
        lin = np.clip(lin / lin.mean(axis=(1, 2), keepdims=True) * spec["mean"], 0, 1)
        img, f = to_srgb255(lin), out / "roofs" / f"photo_{kind}.jpg"
        write_jpg(img, f)
        entry = {**like, "file": f"roofs/{f.name}", "size_m": size, "material": material, "avg_color_linear": average_linear(img)}
        if not like:
            n = tiled(load_maps(material, cache)[1], MATERIALS[material]["size_m"], size, 128, [1, 1, 1])
            h, w = img.shape[1] // 2, img.shape[2] // 2
            write_jpg(normal_to_rgb(n, h, w), out / "roofs" / f"photo_{kind}_n.jpg", quality=90)
            write_jpg(np.stack([np.full((h, w), 255.0), np.full((h, w), 255 * MATERIALS[material].get("roughness", 0.9)), np.zeros((h, w))]), out / "roofs" / f"photo_{kind}_r.jpg")
            entry.update(normal_file=f"roofs/photo_{kind}_n.jpg", roughness_file=f"roofs/photo_{kind}_r.jpg", surface="brick", shapes=["flat"], pitch_deg=0, max_rise_m=0.0)
        sets[kind] = entry
        print(f"photo roof {kind:12s} {f.stat().st_size // 1024} KB, average {entry['avg_color_linear']}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache", default=Path(".cache/ambientcg"), type=Path, help="download cache for the ambientCG zips")
    ap.add_argument("--out", default=Path("assets/textures"), type=Path)
    ap.add_argument("--seed", default=7, type=int)
    ap.add_argument("--buildings-only", action="store_true", help="facades and roofs; the road pictures stay as they are")
    ap.add_argument("--track-only", action="store_true", help="only the picture of the farm tracks")
    ap.add_argument("--photo-roofs-only", action="store_true", help="only the pale pictures of the roofs that take their colour from the aerial photo")
    args = ap.parse_args()
    out = args.out
    (out / "facades").mkdir(parents=True, exist_ok=True)
    (out / "roofs").mkdir(parents=True, exist_ok=True)
    if args.track_only:
        manifest = json.loads((out / "textures.json").read_text(encoding="utf-8"))
        write_track(out, args.cache, args.seed, manifest)
        manifest["road_surfaces"] = dict(sorted(manifest["road_surfaces"].items(), key=lambda kv: kv[0] == "track"))   # last: the numbers of the others stay
        (out / "textures.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
        return
    if args.photo_roofs_only:
        manifest = json.loads((out / "textures.json").read_text(encoding="utf-8"))
        manifest["source"]["materials"] = {a: {"url": page(a), **v} for a, v in MATERIALS.items()}
        write_photo_roofs(out, args.cache, manifest)
        (out / "textures.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
        write_licence(out)
        return
    rng = np.random.default_rng(args.seed)

    materials = {a: load_material(a, args.cache) for a, m in MATERIALS.items() if m.get("polyhaven")}
    normals = {a: load_maps(a, args.cache)[1] for a in materials}

    def write_maps(folder, name, material, canvas, ppm, height, rough, red=None):
        """<name>_n.jpg: normals; <name>_r.jpg: roughness in green (glTF), in red the depth behind the wall (facades.py), both at half the size of the colour"""
        n = tiled(normals[material], MATERIALS[material]["size_m"], canvas, ppm, [1, 1, 1])
        n = relief(n, height, ppm)
        h, w = height.shape[0] // 2, height.shape[1] // 2
        write_jpg(normal_to_rgb(n, h, w), out / folder / f"{name}_n.jpg", quality=90)
        r = resize(np.stack([np.full_like(rough, 1.0) if red is None else red, rough, np.zeros_like(rough)]).astype(np.float32), h, w) * 255
        write_jpg(np.clip(r, 0, 255), out / folder / f"{name}_r.jpg", quality=88 if red is None else 95)
        return {"normal_file": f"{folder}/{name}_n.jpg", "roughness_file": f"{folder}/{name}_r.jpg"}
    manifest = {
        "version": 1,
        "source": {"name": "Poly Haven, ambientCG", "url": "https://polyhaven.com, https://ambientcg.com", "license": "CC0 1.0 Universal (public domain dedication)",
                   "materials": {a: {"url": page(a), **v} for a, v in MATERIALS.items()}},
        "facades": {},
        "roofs": {},
        "plain_variant": PLAIN,
        "min_windows_height_m": MIN_WINDOWS_HEIGHT_M,
        "min_rectangularity": MIN_RECTANGULARITY,
        "rules": RULES,
        "road_surfaces": {},
        "road_rules": ROAD_RULES,
        "road_markings": ROAD_MARKINGS,
    }
    for name, spec in FACADES.items():
        img, canvas = make_facade(name, spec, materials, np.random.default_rng([args.seed, zlib.crc32(name.encode())]))
        f = out / "facades" / f"{name}.jpg"
        write_jpg(img[:3], f)
        entry = {**write_maps("facades", name, spec["material"], canvas, spec.get("ppm", PPM), img[3], img[4], facades.depth_to_red(img[5]) if spec.get("window") else None),
                 "file": f"facades/{name}.jpg", "size_m": canvas, "bay_m": spec["bay_m"], "floor_m": spec["floor_m"], "windows": spec.get("window") is not None,
                 "material": spec["material"], "surface": surface_of(spec), "avg_color_linear": average_linear(img)}
        if spec.get("window"):
            entry["window"] = window_of(spec)
            entry["rooms"] = 1 if name.startswith("office_") else 2 if name.endswith("_hall") else 0  # homes, offices, halls
            if name.startswith("office_") or "shift" in spec["window"]:
                entry["balconies"] = False
        if name in PAINT:
            entry["paint"] = PAINT[name]
        manifest["facades"][name] = entry
        print(f"facade {name:17s} {img.shape[2]}x{img.shape[1]} px  {canvas[0]:.1f} x {canvas[1]:.1f} m  {f.stat().st_size // 1024} KB")
    # 1 m of balcony railing, 1 m high: upright bars between two rails, on a clear ground
    n, k = 512, 4
    y, x = np.mgrid[0:n * k, 0:n * k] / (n * k)
    bar = np.abs((x * 9) % 1 - 0.5) / 9 < 0.0075
    solid = ((bar & (y > 0.03) & (y < 0.93)) | (y < 0.045) | (np.abs(y - 0.90) < 0.014)).reshape(n, k, n, k).mean((1, 3))
    rgba = np.concatenate([np.full((3, n, n), 235.0), solid[None] * 255]).astype(np.uint8)
    with MemoryFile() as mf:
        with mf.open(driver="PNG", width=n, height=n, count=4, dtype="uint8") as d:
            d.write(rgba)
        (out / "facades" / "railing.png").write_bytes(mf.read())
    manifest["railing"] = {"file": "facades/railing.png", "size_m": [1.0, 1.0]}
    roof_ppm = 128
    for name, spec in ROOFS.items():
        mat = MATERIALS[spec["material"]]
        img = tiled(materials[spec["material"]], mat["size_m"], spec["size_m"], roof_ppm, spec["tint"])
        f = out / "roofs" / f"{name}.jpg"
        write_jpg(img, f)
        flat = np.zeros(img.shape[1:], np.float32)
        manifest["roofs"][name] = {**write_maps("roofs", name, spec["material"], spec["size_m"], roof_ppm, flat, flat + mat.get("roughness", 0.9)), "file": f"roofs/{name}.jpg", "size_m": spec["size_m"], "material": spec["material"], "surface": surface_of(spec),
                                   "shapes": spec["shapes"], "pitch_deg": spec["pitch_deg"], "max_rise_m": spec["max_rise_m"],
                                   "avg_color_linear": average_linear(img)}
        print(f"roof   {name:17s} {img.shape[2]}x{img.shape[1]} px  {spec['size_m'][0]:.1f} x {spec['size_m'][1]:.1f} m  {f.stat().st_size // 1024} KB")
    write_photo_roofs(out, args.cache, manifest)
    (out / "roads").mkdir(parents=True, exist_ok=True)
    if args.buildings_only:
        manifest["road_surfaces"] = json.loads((out / "textures.json").read_text(encoding="utf-8"))["road_surfaces"]
    for name, spec in [] if args.buildings_only else ROAD_SURFACES.items():
        mat = MATERIALS[spec["material"]]
        img, nrm = road_maps(spec["material"], args.cache, mat["size_m"], spec["size_m"], ROAD_PPM, spec["tint"],
                             spec.get("variation", 0.0), rng)
        groove = lambda gx, gy: np.array([gx, gy, 0.94])[:, None]
        if spec.get("joints_m"):  # slab joints: 2 px dark grooves both ways, also in the normal map (walls of the groove)
            step = spec["joints_m"] * ROAD_PPM
            for k in range(int(round(spec["size_m"][0] / spec["joints_m"]))):
                x = int(k * step)
                img[:3, :, x:x + 2] *= 0.72
                nrm[:, :, x - 1], nrm[:, :, x + 2] = groove(0.35, 0), groove(-0.35, 0)
            for k in range(int(round(spec["size_m"][1] / spec["joints_m"]))):
                y = int(k * step)
                img[:3, y:y + 2, :] *= 0.72
                nrm[:, y - 1, :], nrm[:, y + 2, :] = groove(0, -0.35), groove(0, 0.35)  # +y is image up
        img = np.clip(img, 0, 255)
        f = out / "roads" / f"{name}.jpg"
        fn = out / "roads" / f"{name}_n.jpg"
        write_jpg(img, f, quality=90)
        h, w = img.shape[1] // 2, img.shape[2] // 2
        write_jpg(normal_to_rgb(nrm, h, w), fn, quality=92)
        manifest["road_surfaces"][name] = {"file": f"roads/{name}.jpg", "normal_file": f"roads/{name}_n.jpg",
                                           "size_m": spec["size_m"], "material": spec["material"],
                                           "roughness": spec.get("roughness", 0.9),
                                           "avg_color_linear": average_linear(img)}
        print(f"road   {name:17s} {img.shape[2]}x{img.shape[1]} px  {spec['size_m'][0]:.1f} x {spec['size_m'][1]:.1f} m  "
              f"{f.stat().st_size // 1024} KB + normal {w}x{h} px {fn.stat().st_size // 1024} KB")
    if not args.buildings_only:
        write_track(out, args.cache, args.seed, manifest)
    for rule in ROAD_RULES:
        assert rule["use"] in ROAD_SURFACES, rule
    for rule in RULES:
        for k in rule["facades"]:
            assert k in FACADES, k
        for k in rule["roofs"]:
            assert k in ROOFS, k
    (out / "textures.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    write_licence(out)


if __name__ == "__main__":
    main()

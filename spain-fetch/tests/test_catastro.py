from zipfile import ZipFile

import numpy as np
from shapely.geometry import box

from spain_fetch.build.catastro import cat_type, merge, read_parcels, read_pools, year_of
from spain_fetch.fetchers.catastro import municipality_code, parse_feed, town_name


def _osm(*rows):
    keys = ("osm_id", "building", "name", "height", "levels", "min_height", "roof_shape", "area_m2")
    d = {k: [r.get(k, "" if k in ("osm_id", "building", "name", "roof_shape") else np.nan) for r in rows] for k in keys}
    d["geom"] = [r["geom"] for r in rows]
    return d


def _bld(geom, use="1_residential", dwellings=10):
    return {"geom": geom, "use": use, "dwellings": dwellings, "units": dwellings, "condition": "functional",
            "year": 1970.0, "floors": np.nan}


def _parts(*rows):
    return {"ref": [r[0] for r in rows], "id": [r[1] for r in rows], "geom": [r[2] for r in rows],
            "above": [r[3] for r in rows], "below": [r[4] for r in rows]}


def test_merge_replaces_covered_osm_and_keeps_the_rest():
    osm = _osm({"osm_id": "w1", "building": "church", "name": "San Juan", "geom": box(0, 0, 10, 10)},
               {"osm_id": "w2", "building": "yes", "geom": box(100, 100, 110, 110)})
    blds = {"A": _bld(box(0, 0, 10, 10))}
    parts = _parts(("A", "A_part1", box(0, 0, 10, 10), 3, 0))
    geoms, cols, st = merge(osm, blds, parts)
    assert st["osm_merged"] == 1 and st["osm_kept"] == 1
    i = cols["cadastre_ref"].index("A")
    assert cols["name"][i] == "San Juan" and cols["building"][i] == "church"
    assert cols["source"][i] == "catastro+osm" and cols["osm_ref"][i] == "w1" and cols["levels"][i] == 3
    j = cols["osm_id"].index("w2")
    assert cols["source"][j] == "osm"


def test_parts_with_same_floors_are_dissolved_and_underground_dropped():
    blds = {"B": _bld(box(0, 0, 20, 10))}
    parts = _parts(("B", "B_part1", box(0, 0, 10, 10), 6, 1), ("B", "B_part2", box(10, 0, 15, 10), 6, 0),
                   ("B", "B_part3", box(15, 0, 20, 10), 2, 0), ("B", "B_part4", box(0, 0, 20, 10), 0, 2))
    geoms, cols, st = merge(_osm(), blds, parts)
    assert len(geoms) == 2
    assert sorted(cols["levels"]) == [2, 6]
    six = cols["levels"].index(6)
    assert abs(geoms[six].area - 150) < 1e-6 and cols["floors_below"][six] == 1
    assert st["underground_parts_skipped"] == 1 and st["catastro_buildings_added"] == 1
    assert cols["building"][six] == "apartments"


def test_osm_height_only_for_single_volume_and_bad_floor_counts():
    osm = _osm({"osm_id": "w1", "height": 45.0, "geom": box(0, 0, 10, 10)})
    blds = {"T": _bld(box(0, 0, 10, 10), use="4_3_publicServices")}
    parts = _parts(("T", "T_part1", box(0, 0, 10, 10), 100, 0))
    geoms, cols, st = merge(osm, blds, parts)
    assert st["floor_errors"] == 1 and np.isnan(cols["levels"][0]) and cols["height"][0] == 45.0
    assert cols["building"][0] == "public"


def test_helpers():
    assert cat_type("1_residential", 1) == "house" and cat_type("1_residential", 12) == "apartments"
    assert cat_type("3_industrial", None) == "industrial" and cat_type("", None) == "yes"
    assert year_of("1977-01-01T00:00:00") == 1977 and np.isnan(year_of(None))
    assert municipality_code("http://x/21900-HUELVA/A.ES.SDGC.BU.21900.zip") == "21900"


def test_parse_feed():
    xml = """<feed><entry><title> 21004-ALMONASTER LA REAL buildings</title>
    <link rel="enclosure" href="https://h/A.ES.SDGC.BU.21004.zip" type="x"/>
    <updated>2026-08-21T00:00:00Z</updated>
    <georss:polygon>37.7 -6.9 37.7 -6.6 37.9 -6.6 37.9 -6.9 37.7 -6.9</georss:polygon></entry></feed>"""
    (e,) = parse_feed(xml)
    assert e["title"].startswith("21004") and e["bbox"] == (-6.9, 37.7, -6.6, 37.9)
    assert e["updated"].startswith("2026")


def _gml(body: str) -> str:
    """the shape of the files of the service (namespaces and geometry of the real ones)"""
    return f"""<?xml version="1.0" encoding="ISO-8859-1"?>
<gml:FeatureCollection xmlns:gml="http://www.opengis.net/gml/3.2" xmlns:base="urn:x-inspire:specification:gmlas:BaseTypes:3.2"
  xmlns:bu-ext2d="http://inspire.jrc.ec.europa.eu/schemas/bu-ext2d/2.0" xmlns:bu-core2d="http://inspire.jrc.ec.europa.eu/schemas/bu-core2d/2.0"
  xmlns:cp="urn:x-inspire:specification:gmlas:CadastralParcels:3.0" gml:id="ES.SDGC">{body}</gml:FeatureCollection>"""


def _surface(x, y, w, h) -> str:
    pos = f"{x} {y} {x} {y + h} {x + w} {y + h} {x + w} {y} {x} {y}"
    return (f"<gml:Surface gml:id='S{x}' srsName='urn:ogc:def:crs:EPSG::25830'><gml:patches><gml:PolygonPatch><gml:exterior><gml:LinearRing>"
            f"<gml:posList srsDimension='2' count='5'>{pos}</gml:posList></gml:LinearRing></gml:exterior></gml:PolygonPatch></gml:patches></gml:Surface>")


def test_pools_and_plots_from_the_zips(tmp_path):
    x, y = 426000.0, 4508000.0
    pool = "".join(f"""<gml:featureMember><bu-ext2d:OtherConstruction gml:id="ES.SDGC.BU.9{n}_PI.1">
      <bu-core2d:inspireId><base:Identifier><base:localId>9872023VH5797S_PI.{n}</base:localId><base:namespace>ES.SDGC.BU</base:namespace></base:Identifier></bu-core2d:inspireId>
      <bu-ext2d:constructionNature>{kind}</bu-ext2d:constructionNature><bu-ext2d:geometry>{_surface(x + 20 * n, y, 8, 4)}</bu-ext2d:geometry>
      </bu-ext2d:OtherConstruction></gml:featureMember>""" for n, kind in ((1, "openAirPool"), (2, "retainingWall")))
    plot = f"""<gml:featureMember><cp:CadastralParcel gml:id="ES.SDGC.CP.9872023VH5797S"><cp:areaValue uom="m2">900</cp:areaValue><cp:geometry>{_surface(x, y, 30, 30)}</cp:geometry>
      <cp:inspireId><base:Identifier><base:localId>9872023VH5797S</base:localId><base:namespace>ES.SDGC.CP</base:namespace></base:Identifier></cp:inspireId>
      <cp:label>23</cp:label><cp:nationalCadastralReference>9872023VH5797S</cp:nationalCadastralReference></cp:CadastralParcel></gml:featureMember>"""
    for name, kind, body in (("bu.zip", "BU.28085.otherconstruction", pool), ("cp.zip", "CP.28085.cadastralparcel", plot)):
        with ZipFile(tmp_path / name, "w") as z:
            z.writestr(f"A.ES.SDGC.{kind}.gml", _gml(body))
    bounds = (x - 100, y - 100, x + 200, y + 200)
    pools = read_pools(tmp_path / "bu.zip", bounds)
    assert [(p["id"], p["ref"], round(p["geom"].area)) for p in pools] == [("9872023VH5797S_PI.1", "9872023VH5797S", 32)]
    plots = read_parcels(tmp_path / "cp.zip", bounds)
    assert [(p["ref"], round(p["geom"].area)) for p in plots] == [("9872023VH5797S", 900)]
    assert read_parcels(tmp_path / "bu.zip", bounds) == [] and read_pools(tmp_path / "cp.zip", bounds) == []


def test_names_of_the_parcels_feed():
    assert municipality_code("http://x/28085/A.ES.SDGC.CP.28085.zip") == "28085"
    assert town_name("28085-MANZANARES EL REAL Cadastral Parcels") == town_name("28085-MANZANARES EL REAL buildings") == "28085-MANZANARES EL REAL"


def test_parcels_in_the_form_of_the_official_example(tmp_path):
    """INSPIRE CP 4.0 as Catastro documents it: a multi-surface, a second geometry (reference point), an unprefixed identifier."""
    x, y, ref, crs = 441847.16, 4480557.08, "1907401VK4810H", "http://www.opengis.net/def/crs/EPSG/0/25830"
    ring = f"{x} {y} {x} {y + 30} {x + 30} {y + 30} {x + 30} {y} {x} {y}"
    gml = f"""<?xml version="1.0" encoding="ISO-8859-1"?>
<FeatureCollection xmlns="http://www.opengis.net/wfs/2.0" xmlns:gml="http://www.opengis.net/gml/3.2" xmlns:cp="http://inspire.ec.europa.eu/schemas/cp/4.0"><member>
<cp:CadastralParcel gml:id="ES.SDGC.CP.{ref}"><cp:areaValue uom="m2">900</cp:areaValue><cp:geometry><gml:MultiSurface gml:id="M" srsName="{crs}"><gml:surfaceMember>
<gml:Surface gml:id="S" srsName="{crs}"><gml:patches><gml:PolygonPatch><gml:exterior><gml:LinearRing><gml:posList srsDimension="2" count="5">{ring}</gml:posList>
</gml:LinearRing></gml:exterior></gml:PolygonPatch></gml:patches></gml:Surface></gml:surfaceMember></gml:MultiSurface></cp:geometry>
<cp:inspireId><Identifier xmlns="http://inspire.ec.europa.eu/schemas/base/3.3"><localId>{ref}</localId><namespace>ES.SDGC.CP</namespace></Identifier></cp:inspireId>
<cp:label>01</cp:label><cp:nationalCadastralReference>{ref}</cp:nationalCadastralReference>
<cp:referencePoint><gml:Point gml:id="P" srsName="{crs}"><gml:pos>{x + 15} {y + 15}</gml:pos></gml:Point></cp:referencePoint></cp:CadastralParcel></member></FeatureCollection>"""
    with ZipFile(tmp_path / "28079.zip", "w") as z:
        z.writestr("A.ES.SDGC.CP.28079.cadastralparcel.gml", gml)
    (plot,) = C.read_parcels(tmp_path / "28079.zip", (x - 50, y - 50, x + 80, y + 80))
    assert plot["ref"] == ref and abs(plot["geom"].area - 900) < 0.01 and abs(plot["geom"].bounds[0] - x) < 0.01

"""Source -> canonical class mappings, driven by classes.yaml."""
from __future__ import annotations


class ClassMap:
    def __init__(self, doc: dict):
        self.doc = doc
        self.classes = {c["id"]: c for c in doc["classes"]}
        self.worldcover = {int(k): int(v) for k, v in doc.get("worldcover", {}).items()}
        # national code tables (a fetcher appends them to classes.yaml): code prefix -> class id, longest wins
        self.prefix_tables = {k: {str(c): int(v) for c, v in t.items()} for k, t in doc.items()
                              if k.endswith("_prefix") and isinstance(t, dict)}
        self.osm_rules = doc.get("osm_polygons", [])
        self.road_widths = doc.get("osm_road_widths", {})
        self.waterway_widths = doc.get("osm_waterway_widths", {})

    def prefix_class(self, table: str, code: str) -> int:
        """Class of a national land-cover code: the longest prefix found in classes.yaml's `table`; 0 if none."""
        t = self.prefix_tables.get(table, {})
        code = str(code or "")
        for n in range(len(code), 0, -1):
            if code[:n] in t:
                return t[code[:n]]
        return 0

    def osm_polygon_class(self, tags: dict) -> tuple[int, str] | None:
        for rule in self.osm_rules:
            for k, vals in rule["tags"].items():
                v = tags.get(k)
                if v is None:
                    continue
                if vals == "*" or v in vals:
                    return int(rule["class"]), rule.get("group", "land")
        return None

    def _width(self, table: dict, kind: str | None, tags: dict) -> float | None:
        if not kind or kind in table.get("_skip", []):
            return None
        w = parse_length(tags.get("width"))
        if w is None and tags.get("lanes"):
            try:
                w = float(tags["lanes"].split(";")[0]) * 3.2
            except ValueError:
                w = None
        if w is None:
            w = float(table.get(kind, table.get("default", 3)))
        return max(1.0, min(w, 60.0))

    def road_width(self, highway: str | None, tags: dict) -> float | None:
        return self._width(self.road_widths, highway, tags)

    def waterway_width(self, waterway: str | None, tags: dict) -> float | None:
        return self._width(self.waterway_widths, waterway, tags)


def parse_length(v) -> float | None:
    """'12', '12.5 m', "40'" (feet), '3,5' -> metres."""
    if v is None:
        return None
    s = str(v).strip().lower().replace(",", ".")
    feet = s.endswith("'") or s.endswith("ft")
    num = ""
    for ch in s:
        if ch.isdigit() or (ch == "." and "." not in num):
            num += ch
        elif num:
            break
    if not num or num == ".":
        return None
    try:
        x = float(num)
    except ValueError:
        return None
    return x * 0.3048 if feet else x

// Which building style applies where: the zones of regions/<country>/zones/zones.geojson, mixed along their borders.
// The rule and its explanation are in scripts/style_map.py of blender_procedural_generation; the tiler has it too
// (tiler/src/building_profiles.cpp). tools/atlas/tests/style_map_vectors.json, made by that script, keeps the three equal
// (node --test tools/atlas/style_zones.test.js).
(function (root) {
  "use strict";
  const DEFAULTS = {style: null, transition_m: 80, mix: 1, heights: "data", lang: ""};
  const enc = new TextEncoder();

  function hash32(s, salt = 0) {  // FNV-1a over the UTF-8 bytes, then the finalizer of MurmurHash3
    let h = (2166136261 ^ salt) >>> 0;
    for (const c of enc.encode(String(s))) h = Math.imul(h ^ c, 16777619) >>> 0;
    h ^= h >>> 16; h = Math.imul(h, 0x85ebca6b) >>> 0;
    h ^= h >>> 13; h = Math.imul(h, 0xc2b2ae35) >>> 0;
    return (h ^ (h >>> 16)) >>> 0;
  }
  const unit = (s, salt) => hash32(s, salt) / 4294967296;

  function inRings(rings, x, y) {
    let c = false;
    for (const r of rings)
      for (let i = 0, j = r.length - 1; i < r.length; j = i++) {
        const [x0, y0] = r[i], [x1, y1] = r[j];
        if ((y0 > y) !== (y1 > y) && x < (x1 - x0) * (y - y0) / (y1 - y0) + x0) c = !c;
      }
    return c;
  }

  class StyleMap {
    constructor(doc) {
      this.defaults = {...DEFAULTS, ...Object.fromEntries(Object.entries(doc.style_defaults || {}).filter(([, v]) => v != null))};
      const num = (v, d) => v == null ? d : Number(v);
      this.zones = doc.features.filter(f => f.properties?.style && f.geometry).map(f => ({
        feature: f, style: f.properties.style,
        w: Math.max(0, num(f.properties.transition_m, this.defaults.transition_m)),
        mix: Math.min(1, Math.max(0, num(f.properties.mix, this.defaults.mix))),
        polys: f.geometry.type === "Polygon" ? [f.geometry.coordinates] : f.geometry.type === "MultiPolygon" ? f.geometry.coordinates : []}));
    }
    contains(i, x, y) { return this.zones[i].polys.some(p => inRings(p, x, y)); }
    hard(x, y) { for (let i = this.zones.length - 1; i >= 0; i--) if (this.contains(i, x, y)) return i; return -1; }
    pick(x, y, uDir, uRad, uMix) {
      const a = 2 * Math.PI * uDir, r = 0.5 * Math.sqrt(uRad), k = 180 / Math.PI / 6378137;
      for (let i = this.zones.length - 1; i >= 0; i--) {
        const z = this.zones[i], here = this.contains(i, x, y);
        if (z.w <= 0 || uMix >= z.mix) { if (here) return i; continue; }
        const qx = x + r * Math.cos(a) * z.w * k / Math.cos(y * Math.PI / 180), qy = y + r * Math.sin(a) * z.w * k;
        if (this.contains(i, qx, qy)) return i;
        if (here) { const h = this.hard(qx, qy); return h < i ? h : i; }
      }
      return -1;
    }
    zoneOf(ref, x, y) { return this.pick(x, y, unit(ref, 1), unit(ref, 2), unit(ref, 3)); }
    styleOf(ref, x, y) { const i = this.zoneOf(ref, x, y); return i < 0 ? this.defaults.style : this.zones[i].style; }
  }
  root.StyleZones = {StyleMap, hash32, DEFAULTS};
  if (typeof module !== "undefined") module.exports = root.StyleZones;
})(typeof window !== "undefined" ? window : globalThis);

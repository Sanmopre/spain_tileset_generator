const test = require("node:test"), assert = require("node:assert"), fs = require("fs"), path = require("path");
const {StyleMap, hash32} = require("./style_zones.js");
const v = JSON.parse(fs.readFileSync(path.join(__dirname, "tests", "style_map_vectors.json"), "utf8"));
test("hashes equal the generator's", () => { for (const [s, salt, h] of v.hashes) assert.strictEqual(hash32(s, salt), h, s); });
test("every building gets the zone the generator gives it", () => {
  const m = new StyleMap(v.zones);
  for (const [ref, x, y, zone] of v.picks) assert.strictEqual(m.zoneOf(ref, x, y), zone, ref);
});

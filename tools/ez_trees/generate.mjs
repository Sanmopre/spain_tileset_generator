// Generates tree meshes with EZ-Tree (https://github.com/dgreenheck/ez-tree, MIT) for tools/import_ez_trees.py.
// Usage (from tools/): node --import ./ez_trees/register.mjs ez_trees/generate.mjs <species.json> <out.json>
// For each model in species.json: start from an EZ-Tree preset, apply the overrides, then lower the detail until
// the model fits its triangle budget (fewer cylinder sides and sections, fewer twigs, fewer but larger leaf cards,
// so the crown keeps its cover). Writes the raw geometry (branches and leaf cards, y up, preset units) as JSON.
import { readFileSync, writeFileSync } from "node:fs";

const lib = "../node_modules/@dgreenheck/ez-tree/src/lib/";
const { Tree } = await import(lib + "tree.js");
const { TreePreset } = await import(lib + "presets/index.js");

const [specPath, outPath] = process.argv.slice(2);
const spec = JSON.parse(readFileSync(specPath, "utf8"));

function merge(dst, src) {
  for (const [k, v] of Object.entries(src ?? {})) {
    if (v && typeof v === "object" && !Array.isArray(v) && dst[k] && typeof dst[k] === "object") merge(dst[k], v);
    else dst[k] = v;
  }
  return dst;
}

function build(opts) {
  const t = new Tree();
  t.loadFromJson(opts);
  const geo = (g) => ({
    position: Array.from(g.attributes.position.array, (v) => Math.round(v * 1e4) / 1e4),
    normal: g.attributes.normal ? Array.from(g.attributes.normal.array, (v) => Math.round(v * 1e4) / 1e4) : null,
    uv: Array.from(g.attributes.uv.array, (v) => Math.round(v * 1e5) / 1e5),
    index: Array.from(g.index.array),
  });
  return { branches: geo(t.branchesMesh.geometry), leaves: geo(t.leavesMesh.geometry) };
}
const tris = (m) => (m.branches.index.length + 2 * m.leaves.index.length) / 3;  // leaves are written both ways

const out = [];
for (const m of spec.models) {
  const base = merge(structuredClone(TreePreset[m.preset]), m.options);
  const budget = m.max_triangles ?? spec.max_triangles ?? 2500;
  // Grid search: cylinder detail (sides / sections per branch level), number of twigs (the last level, and less so
  // the others) and leaf cards per twig. Every variant is given the leaf area of the full preset (fewer cards, each
  // larger, at most 2.5 times), so the crown keeps its cover; the variant with the most leaf cards within budget
  // wins (the crown looks densest and least like a few flat cards).
  const detail = [
    { segments: { 0: 7, 1: 5, 2: 4, 3: 3 }, sections: { 0: 8, 1: 5, 2: 4, 3: 3 } },
    { segments: { 0: 6, 1: 4, 2: 3, 3: 3 }, sections: { 0: 6, 1: 4, 2: 3, 3: 2 } },
    { segments: { 0: 5, 1: 3, 2: 3, 3: 3 }, sections: { 0: 5, 1: 3, 2: 2, 3: 1 } },
  ];
  const cards = (g) => g.leaves.index.length / 6;
  const fullCards = cards(build(base));
  const levels = base.branch.levels;
  let best = null;
  for (const d of detail) {
    for (const childScale of [1, 0.8, 0.65, 0.5, 0.4, 0.3, 0.22]) {
      for (let leafScale = 1; leafScale >= 0.05; leafScale *= 0.8) {
        const o = structuredClone(base);
        merge(o.branch, d);
        for (let l = 0; l < levels; ++l) {
          const k = l === levels - 1 ? childScale : Math.sqrt(childScale);
          o.branch.children[l] = Math.max(1, Math.round(base.branch.children[l] * k));
        }
        const count = Math.max(1, Math.round(base.leaves.count * leafScale));
        o.leaves.count = count;
        let g = build(o);
        if (tris(g) > budget) { if (count === 1) break; continue; }
        // same leaf area as the full preset (the card positions do not depend on the size: same seed)
        o.leaves.size = base.leaves.size * Math.min(2.5, Math.sqrt(fullCards / cards(g)));
        g = build(o);
        if (!best || cards(g) > best.cards) best = { g, t: tris(g), cards: cards(g), count, size: o.leaves.size };
        break;
      }
    }
  }
  if (!best) throw new Error(`${m.name}: cannot fit ${budget} triangles; lower the preset's branch counts`);
  out.push({
    name: m.name, group: m.group, preset: m.preset, bark_type: base.bark.type, leaf_type: base.leaves.type,
    leaf_count: best.count, leaf_size: Math.round(best.size * 1000) / 1000, triangles: tris(best.g), ...best.g,
  });
  console.log(`${m.name.padEnd(16)} ${m.preset.padEnd(12)} ${String(tris(best.g)).padStart(5)} tris (leaves x${best.count})`);
}
writeFileSync(outPath, JSON.stringify({ generator: "EZ-Tree 1.1.0", models: out }));

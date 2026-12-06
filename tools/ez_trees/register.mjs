// Synchronous module hooks so EZ-Tree's source (written for Vite) runs in Node:
//  * extensionless relative imports get ".js",
//  * JSON presets load as default exports,
//  * image imports resolve to their file path,
//  * textures.js (THREE.TextureLoader needs a DOM) is replaced by named placeholder textures; the importer
//    (tools/import_ez_trees.py) reads the image files itself.
import { registerHooks } from "node:module";
import { readFileSync, existsSync } from "node:fs";
import { fileURLToPath } from "node:url";

registerHooks({
  resolve(specifier, context, next) {
    if ((specifier.startsWith("./") || specifier.startsWith("../")) && !/\.[a-z]+$/i.test(specifier) && context.parentURL) {
      const candidate = new URL(specifier + ".js", context.parentURL);
      if (existsSync(fileURLToPath(candidate))) return next(specifier + ".js", context);
    }
    return next(specifier, context);
  },
  load(url, context, next) {
    if (url.endsWith("/src/lib/textures.js")) {
      return {
        format: "module", shortCircuit: true,
        source: `import * as THREE from "three";
export function getBarkTexture(type, file) { const t = new THREE.Texture(); t.name = "bark/" + type + "_" + file; return t; }
export function getLeafTexture(type) { const t = new THREE.Texture(); t.name = "leaves/" + type; return t; }`,
      };
    }
    if (/\.(png|jpe?g)$/i.test(url))
      return { format: "module", shortCircuit: true, source: `export default ${JSON.stringify(fileURLToPath(url))};` };
    if (url.endsWith(".json") && url.includes("/ez-tree/"))
      return { format: "module", shortCircuit: true, source: `export default ${readFileSync(fileURLToPath(url), "utf8")};` };
    return next(url, context);
  },
});

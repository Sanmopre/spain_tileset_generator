// Validates a tileset with 3d-tiles-validator and prints only the counts and the first issues.
// For tilesets too large for the validator's own report (it serialises every info message into one JSON string).
// Usage: node validate_counts.js <tileset.json>
const { Validators } = require("3d-tiles-validator");

async function main() {
  const file = process.argv[2];
  const result = await Validators.validateTilesetFile(file);
  const counts = { ERROR: 0, WARNING: 0, INFO: 0 };
  const shown = [];
  const walk = (issue, depth) => {
    if (issue.severity !== "INFO" && shown.length < 15)
      shown.push(`${"  ".repeat(depth)}${issue.severity} ${issue.type}: ${String(issue.message).slice(0, 200)}`);
    for (const c of issue.causes || []) walk(c, depth + 1);
  };
  for (let i = 0; i < result.length; i++) {
    const issue = result.get(i);
    counts[issue.severity] = (counts[issue.severity] || 0) + 1;
    walk(issue, 0);
  }
  console.log(`validate: ${result.numErrors} errors, ${result.numWarnings} warnings, ${result.numInfos} infos`);
  console.log(`top-level issues by severity: ${JSON.stringify(counts)}`);
  for (const s of shown) console.log(s);
  process.exit(result.numErrors ? 1 : 0);
}
main().catch((e) => { console.error(e); process.exit(2); });

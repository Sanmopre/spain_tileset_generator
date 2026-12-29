#!/usr/bin/env bash
# Makes the plan (PDF in the root) from docs/plan/plan.typ in the TALOS style (external/talos-style). Needs: pip install typst.
# .github/workflows/style.yml runs it when the style changes.
set -euo pipefail
cd "$(dirname "$0")/.."
python3 external/talos-style/pdf/make.py docs/plan/plan.typ "Spain Digital Twin — Source Downloader & Tileset Generator Plan.pdf"

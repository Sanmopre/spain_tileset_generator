"""What our pages take from the style (external/talos-style) is there. Runs before a new version of it is recorded (style.yml)."""
import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
WEB = ROOT / "external" / "talos-style" / "web"
PAGES = ["tools/atlas/index.html", "tools/atlas/zones.js", "tiler/viewer/index.html"]
pytestmark = pytest.mark.skipif(not (WEB / "talos.css").exists(), reason="git submodule update --init external/talos-style")


def test_files():
    for page in PAGES:
        for name in re.findall(r"""["'/]style/([\w.-]+)""", (ROOT / page).read_text(encoding="utf-8")):
            assert (WEB / name).is_file(), f"{page} uses {name}"
    for sheet in WEB.glob("*.css"):
        for name in re.findall(r"""(?:url\(|@import )["']?(?!data:)([\w./-]+)""", sheet.read_text(encoding="utf-8")):
            assert (WEB / name).is_file(), f"{sheet.name} uses {name}"


def test_colours_and_sizes():
    has = set(re.findall(r"(--[\w-]+)\s*:", "".join(p.read_text(encoding="utf-8") for p in WEB.glob("*.css"))))
    assert "--blue" in has
    for page in PAGES:
        text = (ROOT / page).read_text(encoding="utf-8")
        used = set(re.findall(r"var\((--[\w-]+)", text)) | {"--" + n for n in re.findall(r"""talos\(["']([\w-]+)""", text)}
        missing = used - has - set(re.findall(r"(--[\w-]+)\s*:", text))
        assert not missing, f"{page}: {sorted(missing)}"

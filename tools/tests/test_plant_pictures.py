"""The pictures of leaves and plants in assets/."""
from pathlib import Path

import pytest

np = pytest.importorskip("numpy")
Image = pytest.importorskip("PIL.Image")
ASSETS = Path(__file__).resolve().parents[2] / "assets"
CUT_OUT = [p for layer in ("trees", "crops") for p in sorted((ASSETS / layer / "textures").glob("*.png"))]


@pytest.mark.parametrize("path", CUT_OUT, ids=lambda p: f"{p.parts[-3]}/{p.name}")
def test_the_holes_have_the_colour_of_the_leaves(path):
    """Black there mixes into the smaller copies of the picture: plants turn black from some distance on."""
    a = np.asarray(Image.open(path).convert("RGBA")).astype(float)
    on = a[..., 3] > 127
    assert a[~on][:, :3].mean() > 0.75 * a[on][:, :3].mean()

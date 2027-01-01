"""Makes the name at the top of the repository's README, with the logo as its B and no background.

GitHub has a dark and a light theme, so there is one picture for each: `name-dark.png` with the
letters in bone and `name-light.png` with them in black. The other letters are set in Anton at the
height of the logo's letter, as on the website. Needs Python 3, numpy, scipy, pillow and
Anton-Regular.ttf, from the same place as in make-model.py:

    python assets/logo/make-name.py path/to/Anton-Regular.ttf
"""

import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage

FOLDER = Path(__file__).parent
WIDTH = 1200  # of the finished picture
BONE, INK = (246, 233, 218), (10, 10, 12)

# The letter in master.png, and the distances of Anton in units of 2048 to the em.
LEFT, TOP, BASELINE = 714, 145, 1466
CROP = (700, 130, 1380, 1910)
EM, ANTON_CAP, NEXT, NAME = 2048, 1760, 902, 6913


def letter(ink: tuple[int, int, int]) -> Image.Image:
    """The logo's letter cut from its black background, with the bone painted in `ink`."""
    rgb = np.asarray(Image.open(FOLDER / "master.png").convert("RGB")).astype(np.float32)
    light = rgb.max(2)
    # The background and the two holes of the letter are the large areas of pure black.
    areas, count = ndimage.label(light < 14)
    sizes = ndimage.sum_labels(np.ones_like(areas), areas, range(1, count + 1))
    shown = ~np.isin(areas, 1 + np.flatnonzero(sizes > 2000))
    # Bone is the only large pale area; the shine on the blood is small and keeps its colour.
    areas, count = ndimage.label(rgb[..., 2] > 90)
    sizes = ndimage.sum_labels(np.ones_like(areas), areas, range(1, count + 1))
    bone = ndimage.binary_dilation(np.isin(areas, 1 + np.flatnonzero(sizes > 9000)), iterations=3)
    share = np.where(bone, rgb[..., 2] / BONE[2], 0)[..., None].clip(0, 1)
    rgb = rgb - share * (np.array(BONE, np.float32) - np.array(ink, np.float32))
    alpha = np.where(shown, 255, 0)[..., None]
    return Image.fromarray(np.concatenate([rgb.clip(0, 255), alpha], 2).astype(np.uint8), "RGBA").crop(CROP)


def name(font: str, ink: tuple[int, int, int]) -> Image.Image:
    """Drawn at the size of master.png and then made smaller, which smooths the edges."""
    unit = (BASELINE - TOP) / ANTON_CAP
    picture = Image.new("RGBA", (round(NAME * unit) + LEFT - CROP[0], CROP[3] - CROP[1]), (*ink, 0))
    face = ImageFont.truetype(font, round(EM * unit))
    origin = (LEFT - CROP[0] + NEXT * unit, BASELINE - CROP[1])
    ImageDraw.Draw(picture).text(origin, "LOODIFY", font=face, fill=(*ink, 255), anchor="ls")
    picture.alpha_composite(letter(ink))
    return picture.resize((WIDTH, round(picture.height * WIDTH / picture.width)), Image.LANCZOS)


if __name__ == "__main__":
    for theme, ink in (("dark", BONE), ("light", INK)):
        name(sys.argv[1], ink).save(FOLDER / f"name-{theme}.png", optimize=True)

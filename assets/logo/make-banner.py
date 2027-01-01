"""Makes the banner at the top of the repository's README: the name, with the logo as its B.

The other letters are set in Anton at the height of the logo's letter, as on the website. Needs
Python 3, pillow and Anton-Regular.ttf, from the same place as in make-model.py:

    python assets/logo/make-banner.py path/to/Anton-Regular.ttf
"""

import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont

FOLDER = Path(__file__).parent
SIZE = (1600, 540)
CAP = 272  # height of the letters
TOP = 116
BLACK, BONE = (0, 0, 0), (246, 233, 218)

# The letter in master.png, and the distances of Anton in units of 2048 to the em.
LETTER = (714, 145, 1466)  # left, top and baseline
CROP = (690, 120, 1390, 1920)
EM, ANTON_CAP, NEXT, WIDTH = 2048, 1760, 902, 6913


def main(font: str) -> None:
    left, top, baseline = LETTER
    scale, unit = CAP / (baseline - top), CAP / ANTON_CAP
    x = (SIZE[0] - WIDTH * unit) / 2
    banner = Image.new("RGB", SIZE, BLACK)
    face = ImageFont.truetype(font, round(EM * unit))
    ImageDraw.Draw(banner).text((x + NEXT * unit, TOP + CAP), "LOODIFY", font=face, fill=BONE, anchor="ls")
    letter = Image.open(FOLDER / "master.png").convert("RGB").crop(CROP)
    letter = letter.resize((round(letter.width * scale), round(letter.height * scale)), Image.LANCZOS)
    at = (round(x + (CROP[0] - left) * scale), round(TOP + (CROP[1] - top) * scale))
    # Both are on black, so the lighter pixel is always the right one.
    under = banner.crop((*at, at[0] + letter.width, at[1] + letter.height))
    banner.paste(ImageChops.lighter(under, letter), at)
    banner.save(FOLDER / "banner.png", optimize=True)


if __name__ == "__main__":
    main(sys.argv[1])

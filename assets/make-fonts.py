"""Cuts the bundled Inter files out of the variable font.

Inter's ready-made static files carry hinting, instructions that bend letters onto the pixel grid,
and Blood's Windows text code always applies it. At 125% and 150% scale that leaves small text with
uneven stems. The variable font has no hinting and also gives the exact weights the design asks for.

Needs Python 3 and fonttools. Download InterVariable.ttf from the v4.1 tag of
https://github.com/rsms/inter (docs/font-files/InterVariable.ttf), then run from the repository root:

    python assets/make-fonts.py path/to/InterVariable.ttf
"""

import sys
from pathlib import Path

from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

# File, style name, weight and optical size. The weights match WEIGHT_* in design.tokens.
CUTS = [
    ("Inter-Regular.ttf", "Regular", 440, 14),
    ("Inter-Medium.ttf", "Medium", 530, 14),
    ("Inter-Bold.ttf", "Bold", 670, 14),
    ("Inter-Display.ttf", "Display", 650, 28),
]


def cut(source: str, style: str, weight: int, optical: int) -> TTFont:
    font = instancer.instantiateVariableFont(TTFont(source), {"wght": weight, "opsz": optical})
    family = f"Inter {style}"
    for name_id, text in {1: family, 2: "Regular", 4: family, 6: f"Inter-{style}"}.items():
        font["name"].setName(text, name_id, 3, 1, 0x409)
    for name_id in (16, 17, 25):
        font["name"].removeNames(nameID=name_id)
    # Windows picks a face by weight inside its family, and every file here is a family of one.
    font["OS/2"].usWeightClass = 400
    font["OS/2"].fsSelection = (font["OS/2"].fsSelection & ~0x21) | 0x40
    font["head"].macStyle = 0
    return font


def main() -> None:
    if len(sys.argv) != 2:
        sys.exit("usage: python assets/make-fonts.py path/to/InterVariable.ttf")
    out = Path(__file__).parent / "fonts"
    for file, style, weight, optical in CUTS:
        cut(sys.argv[1], style, weight, optical).save(out / file)
        print(out / file)


if __name__ == "__main__":
    main()

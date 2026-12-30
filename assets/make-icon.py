"""Makes the app icon and the logo images the app shows, from logo/master.png.

From 32 px up the icon is the logo itself. At 16, 20 and 24 px its blood turns to a blur, so those
sizes are a flat drawing of the same letter, placed pixel by pixel. Needs Python 3 and pillow:

    python assets/make-icon.py
"""

import io
import struct
from pathlib import Path

from PIL import Image, ImageDraw

ASSETS = Path(__file__).parent
FRAME = (274, 90, 1774, 1590)  # the letter fills the tile and the long run leaves at the bottom
BLACK, BONE, RED = (0, 0, 0), (246, 233, 218), (206, 16, 24)

# '#' is the letter and 'o' the blood.
SMALL = {
    16: (4, 1, """
        ooooooo.
        oooooooo
        oooooooo
        #oo..###
        #oo..###
        #oo..###
        #oo####.
        #oo..###
        #oo..###
        ###..###
        ###..###
        ########
        #######."""),
    20: (5, 2, """
        ooooooooo.
        oooooooooo
        oooooooooo
        #oo#..##o#
        #oo#..##o#
        #oo#..##o#
        #oo#..####
        #oo######.
        #oo#..####
        #oo#..####
        ####..####
        ####..####
        ####..####
        ####..####
        ##########
        #########."""),
    24: (6, 2, """
        oooooooooo..
        ooooooooooo.
        oooooooooooo
        oooooooooooo
        #oo#...##oo#
        #oo#...##oo#
        #oo#...##oo#
        #oo#...##oo#
        #oo#...####.
        #oo#######..
        #oo#...####.
        #oo#...#####
        #oo#...#####
        ####...#####
        ####...#####
        ####...#####
        ####...#####
        ###########.
        ##########.."""),
}


def small(size: int) -> Image.Image:
    left, top, rows = SMALL[size]
    image = Image.new("RGB", (size, size), BLACK)
    for y, row in enumerate(rows.split()):
        for x, cell in enumerate(row):
            if cell != ".":
                image.putpixel((left + x, top + y), RED if cell == "o" else BONE)
    return image


def tile(image: Image.Image) -> Image.Image:
    size = image.width
    mask = Image.new("L", (size * 8, size * 8))
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, size * 8 - 1, size * 8 - 1), size * 1.6, fill=255)
    image = image.convert("RGBA")
    image.putalpha(mask.resize((size, size), Image.BOX))
    return image


def png(image: Image.Image) -> bytes:
    out = io.BytesIO()
    image.save(out, "PNG", optimize=True)
    return out.getvalue()


def dib(image: Image.Image) -> bytes:
    """Uncompressed 32-bit entry with its 1-bit mask, as Windows expects below 256 px."""
    size = image.width
    pixels = image.transpose(Image.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
    clear = image.getchannel("A").point(lambda a: 255 if a < 128 else 0).convert("1", dither=Image.NONE)
    row = (size + 7) // 8
    bits = clear.transpose(Image.FLIP_TOP_BOTTOM).tobytes()
    pad = bytes((size + 31) // 32 * 4 - row)
    mask = b"".join(bits[y * row : (y + 1) * row] + pad for y in range(size))
    return struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(pixels) + len(mask), 0, 0, 0, 0) + pixels + mask


def main() -> None:
    logo = Image.open(ASSETS / "logo/master.png").convert("RGB").crop(FRAME)
    icons = [tile(small(size)) for size in SMALL]
    icons += [tile(logo.resize((size, size), Image.LANCZOS)) for size in (32, 40, 48, 64, 128, 256)]
    data = [png(icon) if icon.width == 256 else dib(icon) for icon in icons]
    head, offset = struct.pack("<HHH", 0, 1, len(icons)), 6 + 16 * len(icons)
    for icon, body in zip(icons, data):
        side = icon.width % 256
        head += struct.pack("<BBBBHHII", side, side, 0, 0, 1, 32, len(body), offset)
        offset += len(body)
    for path in (ASSETS / "app.ico", ASSETS.parent / "apps/desktop/app.ico"):
        path.write_bytes(head + b"".join(data))
    icons[-1].save(ASSETS / "app-icon.png", optimize=True)
    # The app clips the corners itself, so these stay square.
    logo.resize((512, 512), Image.LANCZOS).save(ASSETS / "logo/logo.png", optimize=True)


if __name__ == "__main__":
    main()

"""The glass of the page: two bottles with one millilitre of blood for each megabyte, and four test tubes.

The level of the blood comes from the volume inside the glass, and so does each mark on it. Lengths
are in centimetres, and every shape is turned around its axis with the normals of its own curve, so
the lights run over the glass without steps. Needs numpy, pillow, fonttools and brotli.
"""
from io import BytesIO
from pathlib import Path
import numpy as np
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont
from shape import normals

FONT = Path(__file__).resolve().parent.parent / "public" / "fonts" / "openmono-cond-500.woff2"
UNIT = 14.                                         # centimetres in one unit of the scene
# place, radius, height of the side, shoulder, neck, wall, megabytes, a mark every so many, height of the numbers
LARGE = dict(at=(3.6, -1.5), R=4.55, H=13.9, curve=2.5, neck=1.95, wall=.24, ml=783, step=100, size=.60)
SMALL = dict(at=(-7.2, 2.0), R=2.02, H=5.1, curve=1.2, neck=1.0, wall=.15, ml=52, step=10, size=.40)
CLEAR, BLOOD, BLACK, WHITE = (1, 1, 1), np.array([.155, .0011, .0022]), (.012, .011, .011), (.74, .72, .68)


def arc(cx, cy, r, a, b, n=40):
    t = np.radians(np.linspace(a, b, n)); return np.stack([cx + r * np.cos(t), cy + r * np.sin(t)], 1)


def shoulder(R, H, curve, neck):
    """From the side wall to the neck: a round shoulder, then the small curve that lifts into the neck."""
    lift = min(.5, curve * .28); t = np.linspace(0, np.pi / 2, 90); u = np.linspace(0, np.pi / 2, 30)[1:]
    return np.concatenate([np.stack([neck + lift + (R - neck - lift) * np.cos(t) ** .8, H + curve * np.sin(t)], 1),
                           np.stack([neck + lift - lift * np.sin(u), H + curve + lift - lift * np.cos(u)], 1)])


def fine(line, step):
    """The same line in even steps, so each ring of the shape is as tall as the next."""
    line = np.asarray(line, float); d = np.r_[0, np.cumsum(np.hypot(*np.diff(line, axis=0).T))]; keep = np.r_[True, np.diff(d) > 1e-9]
    s = np.linspace(0, d[-1], max(2, int(np.ceil(d[-1] / step)) + 1)); return np.stack([np.interp(s, d[keep], line[keep, k]) for k in (0, 1)], 1)


def turn(lines, color, at, seg=720, cut=None):
    """Turns each line around the axis. Lines are smooth inside and meet in hard edges."""
    P, N, C, T = [], [], [], []; o = 0; a = np.linspace(0, 2 * np.pi, seg, endpoint=False)
    for line in lines:
        line = np.maximum(np.asarray(line, float), [1e-4, -99]); d = np.gradient(line, axis=0); d /= np.maximum(np.hypot(d[:, 0], d[:, 1]), 1e-12)[:, None]
        r, y = np.repeat(line[:, :1], seg, 1), np.repeat(line[:, 1:], seg, 1)
        if cut is not None: r = r - cut(a[None], r, y)
        p = np.stack([r * np.cos(a), y, -r * np.sin(a)], -1).reshape(-1, 3)
        k = np.arange(len(line) - 1)[:, None] * seg; i, j = np.arange(seg)[None], (np.arange(seg)[None] + 1) % seg
        t = np.concatenate([np.stack([k + i, k + j, k + seg + i], -1).reshape(-1, 3), np.stack([k + j, k + seg + j, k + seg + i], -1).reshape(-1, 3)])
        n = np.stack([d[:, 1:] * np.cos(a), np.repeat(-d[:, :1], seg, 1), -d[:, 1:] * np.sin(a)], -1).reshape(-1, 3) if cut is None else normals(p, t)
        P.append(p); N.append(n); T.append(t + o); o += len(p)
        C.append(np.tile(color, (len(p), 1)) if np.ndim(color) == 1 else color(p))
    return (np.concatenate(P) + [at[0], 0, at[1]]) / UNIT, np.concatenate(N), np.concatenate(C).astype(float), np.concatenate(T)


def join(parts):
    o = np.cumsum([0] + [len(p[0]) for p in parts]); return tuple(np.concatenate([p[k] + (o[i] if k == 3 else 0) for i, p in enumerate(parts)]) for k in range(4))


def bottle(R, H, curve, neck, wall, ml, step, size, at):
    """The glass, the blood, the cap and the marks."""
    r = R - wall; base = wall * 2.4; round_ = R * .16; lip = H + curve + min(.5, curve * .28) + neck * 1.55
    inside = np.concatenate([[(0, base)], arc(r - round_, base + round_, round_, -90, 0), shoulder(r, H, curve - wall * .8, neck - wall), [(neck - wall, lip)]])
    line = fine(inside, .004); held = np.r_[0, np.cumsum(np.pi / 3 * (line[:-1, 0] ** 2 + line[:-1, 0] * line[1:, 0] + line[1:, 0] ** 2) * np.diff(line[:, 1]))]
    height = lambda v: float(np.interp(v, held, line[:, 1]))
    top = height(ml); gap = .004
    # Below the level, blood touches the glass and glass bends it to its full width, so there the blood is drawn that wide
    # under the shine of the glass. Above it, and in the foot, the glass is a real wall with an inside and an outside.
    above = lambda line: line[line[:, 1] > top]
    outer = np.concatenate([[(R, top)], above(shoulder(R, H, curve, neck)), [(neck, lip)]]); inner = np.concatenate([[(r, top)], above(shoulder(r, H, curve - wall * .8, neck - wall)), [(neck - wall, lip)]])
    shell = [fine(outer, .03), arc(neck - wall / 2, lip, wall / 2, 0, 180, 24), fine(inner, .03)[::-1], [(r, top), ((r + R) / 2, top), (R, top)]]
    foot = [fine([(0, R * .05), (R * .6, R * .035), (R * .80, 0)], .05), fine(np.concatenate([arc(R * .87, R * .13, R * .13, -90, 0), [(R, base)]]), .02), fine([(R, base), (0, base)], .1)]
    climb = np.linspace(1, 0, 30)[:, None]; rim = np.concatenate([r - gap - .32 * (1 - climb), top + .12 * climb ** 2.6], 1)
    body = [fine([(0, base + gap), (R - .05, base + gap)], .1), fine(np.concatenate([arc(R - .05, base + gap + .05, .05, -90, 0, 12), [(R - .003, top - gap)]]), .03), [(R - .003, top - gap), (r - gap, top - gap)],
            [(r - gap, top - gap), (r - gap, top + .12)], fine(rim, .01), fine([rim[-1], (0, top)], .05)]
    def depth(p):
        """Blood lets a little light through where it is thin: under the surface and along the foot."""
        thin = 1.6 * np.exp(-np.abs(top - p[:, 1]) / .10) + .5 * np.exp(-np.abs(top - p[:, 1]) / .7) + .9 * np.exp(-np.abs(p[:, 1] - base) / .16)
        return BLOOD * (1 + np.array([1.1, 2.4, 1.9]) * thin[:, None])
    # A ribbed cap. The ribs stop before the edges.
    c, t0, t1, e = neck + .27, lip - neck * 1.12, lip + .24, .1; ribs = round(c * 40)
    smooth = lambda v: (lambda s: s * s * (3 - 2 * s))(np.clip(v, 0, 1))
    grip = lambda a, q, y: np.where(q > c - .03, .05 * smooth((y - t0 - .14) / .12) * smooth((t1 - .26 - y) / .12) * (.5 + .5 * np.cos(a * ribs)) ** 2, 0)
    lid = [[(neck + .03, t0), (c - .05, t0)], fine(np.concatenate([arc(c - .05, t0 + .05, .05, -90, 0, 10), [(c, t1 - e)], arc(c - e, t1 - e, e, 0, 90, 24)[1:]]), .02), fine([(c - e, t1), (c * .84, t1), (c * .82, t1 - .03), (0, t1 - .03)], .04)]
    return turn(shell, CLEAR, at), turn(foot, CLEAR, at), turn(body, depth, at), turn(lid, BLACK, at, ribs * 16, grip), marks(R, height, H, ml, step, size, at)


TUBES = [67, 144, 511, 1676]                       # milliseconds each player takes to open, from docs/benchmarks.md
APART, STAND, R_TUBE, TALL = 5.9, .8, 1.42, 19.9    # between tubes, height of the base, and a tube


def tube(ms, at):
    """A test tube with a centimetre of blood for each hundred milliseconds: its glass, the blood and the marks."""
    R, wall = R_TUBE, .14; r = R - wall; base = STAND + .01; gap = .004; height = lambda v: base + wall + v / 100; top = height(ms)
    def side(q, low, high):
        """A round end and a straight side, from the middle of the bottom up."""
        return np.concatenate([arc(0, low + q, q, -90, 0, 90), [(q, high)]])
    def cut(line, y, up):
        line = fine(line, .01); k = line[:, 1] > y; edge = [(np.interp(y, line[:, 1], line[:, 0]), y)]
        return np.concatenate([edge, line[k]]) if up else np.concatenate([line[~k], edge])
    lip = base + TALL; flare = .16
    outer = cut(np.concatenate([side(R, base, lip - .5), arc(R + flare, lip - .5 + .02, flare, 180, 120, 12)]), top, True); inner = cut(side(r, base + wall, lip), top, True)
    end, start = outer[-1], inner[-1]; t = np.linspace(0, np.pi, 24)[:, None]; middle, half = (end + start) / 2, (end - start) / 2
    rim = middle + half * np.cos(t) + np.array([-half[1], half[0]]) * np.sin(t) * .9
    shell = [fine(outer, .03), rim, fine(inner, .03)[::-1], [inner[0], outer[0]]]
    wet = cut(side(R - .003, base + .003, lip), top - gap, False); q = np.interp(top, inner[:, 1], inner[:, 0]) - gap; climb = np.linspace(1, 0, 24)[:, None]; width = min(.26, q * .5)
    edge = np.concatenate([q - width * (1 - climb), top + .09 * climb ** 2.6], 1)
    body = [fine(wet, .02), [wet[-1], (q, top - gap)], [(q, top - gap), (q, top + .09)], fine(edge, .01), fine([edge[-1], (0, top)], .05)]
    def depth(p): return BLOOD * (1 + np.array([1.1, 2.4, 1.9]) * (1.6 * np.exp(-np.abs(top - p[:, 1]) / .10) + .5 * np.exp(-np.abs(top - p[:, 1]) / .7))[:, None])
    return turn(shell, CLEAR, at, 480), turn(body, depth, at, 480), marks(R, height, lip - 2.2, 1700, 500, .46, at, 5, False)


def marks(R, height, H, ml, step, size, at, parts=2, numbers=True, dot=.01):
    """Lines and numbers printed on the glass, from a picture of them wrapped around it. Each step has `parts` lines."""
    font, plain = TTFont(FONT), BytesIO(); font.flavor = None; font.save(plain); plain.seek(0)
    face = ImageFont.truetype(plain, round(size * 1.35 / dot)); w, h = round(size * 4.6 / dot), round(H / dot) + 40
    im = Image.new("L", (w, h)); d = ImageDraw.Draw(im); thick = size * .075 / dot
    for i in range(1, parts * int(ml / step) + parts):
        y = height(step * i / parts)
        if y > H: break
        v = h - 1 - y / dot; d.rectangle((0, v - thick / 2, size * (1.0 if i % parts else 1.75) / dot, v + thick / 2), fill=255)
        if numbers and i % parts == 0: d.text((size * 2.05 / dot, v), str(step * i // parts), font=face, fill=255, anchor="lm")
    on = np.pad(np.asarray(im) > 127, ((0, 0), (1, 1))).astype(int); rows, a = np.nonzero(np.diff(on, axis=1) == 1); b = np.nonzero(np.diff(on, axis=1) == -1)[1]
    a, b, y = a * dot, b * dot, (h - 1 - rows) * dot; n = 24; x = a[:, None] + (b - a)[:, None] * np.linspace(0, 1, n); q = R + .006; turn_ = -.36 + x / q
    side = np.stack([np.sin(turn_), np.zeros_like(x), np.cos(turn_)], -1)
    low, high = (side * q + np.array([0, 1, 0]) * (y[:, None, None] + s) for s in (-dot / 2, dot / 2)); p = np.concatenate([low.reshape(-1, 3), high.reshape(-1, 3)]); m = x.size
    k = (np.arange(len(x))[:, None] * n + np.arange(n - 1)[None]).ravel(); t = np.concatenate([np.stack([k, k + 1, k + m], 1), np.stack([k + 1, k + 1 + m, k + m], 1)])
    return (p + [at[0], 0, at[1]]) / UNIT, np.tile(side.reshape(-1, 3), (2, 1)), np.tile(WHITE, (len(p), 1)).astype(float), t


def lights(path, more=()):
    """A dark studio: a window on the left, and two tall strips at the sides that draw the edges of the glass."""
    h, w = 1024, 2048; lat, lon = np.meshgrid((.5 - (np.arange(h) + .5) / h) * 180, ((np.arange(w) + .5) / w - .5) * 360, indexing="ij"); img = np.full((h, w, 3), .004)
    step = lambda a, b, v: (lambda s: s * s * (3 - 2 * s))(np.clip((v - a) / (b - a), 0, 1))
    def box(lo, la, bw, bh, color, power, soft=1.2, ramp=0.):
        dx = (lon - lo + 180) % 360 - 180; k = (1 - step(bw / 2 - soft, bw / 2 + soft, np.abs(dx))) * (1 - step(bh / 2 - soft, bh / 2 + soft, np.abs(lat - la)))
        img[:] += (k * power * (1 + ramp * dx / bw) * (1 + .25 * (lat - la) / bh))[..., None] * np.array(color)
    for lo, la, bw, bh, color, power, soft, ramp in [*LIGHTS, *more]: box(lo, la, bw, bh, color, power, soft, ramp)
    top = np.maximum(img.max(-1), 1e-9); e = np.ceil(np.log2(top)); rgbe = np.concatenate([np.clip(img / 2. ** e[..., None] * 256, 0, 255), (e + 128)[..., None]], -1).astype(np.uint8)
    Path(path).write_bytes(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1024 +X 2048\n" + rgbe.tobytes())


# direction, height, width and height in degrees, colour, power, soft edge, slope
LIGHTS = [(-46, 32, 19, 46, (1, .955, .90), 15., .7, -.5), (-100, 22, 9, 64, (1, .93, .87), 15., 1, 0.), (104, 22, 11, 64, (.90, .94, 1), 15., 1, 0.),
          (-54, 14, 11, 50, (1, .96, .92), 3.2, 1.2, -.6), (38, 30, 3.2, 52, (1, .96, .93), 11., .6, 0.), (0, 82, 120, 12, (1, .97, .94), 3., 4, 0.)]
# Thin tubes need two more behind them. Without those the rim of the glass is black and the blood looks wider than it.
BEHIND = [(-146, 18, 26, 76, (1, .95, .90), 3.4, 3, 0.), (146, 18, 26, 76, (.93, .96, 1), 3.4, 3, 0.)]

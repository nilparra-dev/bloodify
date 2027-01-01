"""Renders the two bottles and the four test tubes of the page with FrameForge, into public/media.

    python render.py work path/to/frameforge            # or only one: `bottles` or `tubes` at the end

Needs a FrameForge checkout with forge-rt built, and Python 3 with numpy, pillow, fonttools and brotli.
Takes that exist are not drawn again.
"""
import subprocess, sys
from pathlib import Path
import numpy as np
from PIL import Image
from bottles import APART, BEHIND, LARGE, SMALL, STAND, TUBES, UNIT, bottle, join, lights, tube
from shape import glb

MEDIA = Path(__file__).resolve().parent.parent / "public" / "media"
GROUND = 10                                        # the page's background, #0a0a0a


def draw(folder, name, size, samples, models, camera, more="", seed=0):
    """Path-traces one picture; each seed has its own grain. Models and camera are in units of `size[2]` pixels, Y up."""
    W, H, S = size; at = lambda p: (W / 2 + p[0] * S, H / 2 - p[1] * S, -p[2] * S)
    e, t = at(camera[0]), at(camera[1]); out = folder / f"{name}.png"
    solids = "\n".join(f'    model {m} {{ src: "{m}.glb", height: {3 * S:.3f}px, x: {W / 2}px, y: {H / 2}px, z: 0px{x} }}' for m, x in models)
    (folder / "scene.forge").write_text(f'''project Film {{ resolution: {W}x{H}, fps: 30, duration: 1s, view: view {{ transform: "pbr-neutral", exposure: 0 }} }}
scene Film at 0s for 1s {{
  background: #0A0A0A
  space stage {{
    quality: "hero"
    bounces: 9
    denoise: false
    samples: {samples}
    environment: environment {{ src: "studio.hdr", strength: 1, background: false }}
    camera: camera {{ x: {e[0]:.3f}px, y: {e[1]:.3f}px, z: {e[2]:.3f}px, targetX: {t[0]:.3f}px, targetY: {t[1]:.3f}px, targetZ: {t[2]:.3f}px, fov: {camera[2]}deg }}
{more}
{solids}
  }}
}}''', encoding="utf-8")
    r = subprocess.run(["node", "core/src/cli.ts", "preview", str(folder / "scene.forge"), str(seed), str(out), "--renderer", "gpu"], cwd=FORGE, capture_output=True, text=True)
    if r.returncode: sys.exit(r.stderr[-1500:] + r.stdout[-500:])
    return out


def still(name, looks, models, size, view, more, behind=(), samples=256, takes=14):
    """Draws the same picture many times, each with its own grain, and joins them into a clean one."""
    folder = WORK / name; folder.mkdir(exist_ok=True); W, H = size; S = W * .53
    for part, (shapes, look) in looks.items(): glb(folder / f"{part}.glb", [(join(shapes), look)])
    lights(folder / "studio.hdr", behind); shots = [folder / f"take{k}.png" for k in range(takes)]
    for k, shot in enumerate(shots):
        if not shot.exists(): draw(folder, shot.stem, (W, H, S), samples, models, view, more, k)
    im = np.sort(np.stack([np.asarray(Image.open(shot).convert("RGB")).astype(np.float32) for shot in shots]), 0)
    im = im[1:-1].mean(0) if takes > 4 else im.mean(0)                # without the brightest and darkest take, stray sparks go
    # The page adds the picture to its own background, so its sides and its foot end in black.
    y, x = np.mgrid[0:H, 0:W]; ease = lambda t: (lambda s: s * s * (3 - 2 * s))(np.clip(t, 0, 1))
    im = (im - GROUND) * 255 / (255 - GROUND) * (ease(np.minimum(x, W - 1 - x) / (W * .16)) * ease((H - 1 - y) / (H * .1)))[..., None]
    return Image.fromarray(im.clip(0, 255).astype(np.uint8))


GLASS = lambda wall, S: f", material: material {{ transmission: 1, thickness: {wall * S / UNIT:.1f}px, ior: 1.51, roughness: 0 }}"
BLOOD_LOOK, MARK_LOOK = dict(rough=.05, metal=0, coat=1, cr=0.), dict(rough=.6, metal=0, coat=0)


def block(name, size, at, where, color="#040404", rough=.14, metal=0, round_=0):
    """A box in centimetres: its width, height and depth, and the middle of it."""
    (W, H), S = size, size[0] * .53; w, h, d = (v * S / UNIT for v in at); x, y, z = (v * S / UNIT for v in where)
    return f"    box {name} {{ width: {w:.1f}px, height: {h:.1f}px, depth: {d:.1f}px, x: {W / 2 + x:.1f}px, y: {H / 2 - y:.1f}px, z: {-z:.1f}px, color: {color}, roughness: {rough}, metalness: {metal}, radius: {round_ * S / UNIT:.1f}px }}"


def bottles(size=(1760, 990), **how):
    """Memory: two bottles."""
    shells, feet, bodies, lids, prints = zip(bottle(**LARGE), bottle(**SMALL)); S = size[0] * .53
    looks = dict(shell=(shells, dict(rough=0, metal=0, coat=0)), foot=(feet, dict(rough=0, metal=0, coat=0)), blood=(bodies, BLOOD_LOOK), cap=(lids, dict(rough=.34, metal=0, coat=.25, cr=.2)), marks=(prints, MARK_LOOK))
    models = [("blood", ""), ("cap", ""), ("marks", ""), ("shell", GLASS(.2, S)), ("foot", GLASS(.5, S))]
    return still("bottles", looks, models, size, (np.array([-3, 12.5, 66.]) / UNIT, np.array([-.2, 8.9, 0]) / UNIT, 21), block("floor", size, (70, .3, 70), (0, -.16, 0)), **how)


def tubes(size=(1760, 990), **how):
    """Opening: four test tubes in a stand."""
    places = [((k - 1.5) * APART, 0) for k in range(4)]; shells, bodies, prints = zip(*(tube(ms, at) for ms, at in zip(TUBES, places))); S = size[0] * .53; wide = APART * 3 + 5.4
    looks = dict(shell=(shells, dict(rough=0, metal=0, coat=0)), blood=(bodies, BLOOD_LOOK), marks=(prints, MARK_LOOK)); models = [("blood", ""), ("marks", ""), ("shell", GLASS(.14, S))]
    steel = dict(color="#8A827A", rough=.34, metal=1, round_=.07)
    stand = "\n".join([block("floor", size, (70, .3, 70), (0, -.16, 0)), block("base", size, (wide, STAND, 5), (0, STAND / 2, 0), **steel), block("bar", size, (wide, .4, 3.9), (0, 18.75, 0), **steel),
                       *(block(f"post{k}", size, (.45, 18.75, .8), (x, 9.4, 0), **steel) for k, x in enumerate((-wide / 2 + .25, wide / 2 - .25)))])
    return still("tubes", looks, models, size, (np.array([0, 12.2, 66.]) / UNIT, np.array([0, 9.7, 0]) / UNIT, 21), stand, BEHIND, **how)


if __name__ == "__main__":
    WORK, FORGE = Path(sys.argv[1]).resolve(), sys.argv[2]; WORK.mkdir(parents=True, exist_ok=True)
    for picture in (bottles, tubes):
        if picture.__name__ in (sys.argv[3:] or ("bottles", "tubes")): picture().save(MEDIA / f"{picture.__name__}.webp", quality=93, method=6)

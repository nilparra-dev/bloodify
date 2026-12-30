"""Renders the logo with FrameForge from the files make-model.py wrote, into master.png.

The blood is rendered over black and over white to recover its transparency, then laid on a flat
Anton B. Needs a FrameForge checkout with forge-rt built:

    python assets/logo/make-render.py build/logo path/to/Anton-Regular.ttf path/to/frameforge
"""
import json, subprocess, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import gaussian_filter
o = Path(sys.argv[1]).resolve(); N, samples, frames = 4096, 256, 3
b = json.loads((o / "box.json").read_text()); lo, hi, H, W = b["lo"], b["hi"], b["H"], b["W"]
top, bottom = 0, -lo[1]; s = .86 * N / bottom                     # pixels per voxel
ox, oy = N / 2, (N - s * bottom) / 2                              # canvas position of the letter's top centre
cx, cy = ox + s * (lo[0] + hi[0]) / 2, oy - s * (lo[1] + hi[1]) / 2; dist = min(24 * N, 65000)
import math
for name, bg in (("k", "#000000"), ("w", "#FFFFFF")):
    (o / f"{name}.forge").write_text(f'''project Mark {{ resolution: {N}x{N}, fps: 30, duration: 1s, view: view {{ transform: "pbr-neutral", exposure: 0 }} }}
scene Mark at 0s for 1s {{
    background: {bg}
    space stage {{
        quality: "hero"
        bounces: 5
        denoise: false
        samples: {samples}
        environment: environment {{ src: "studio.hdr", strength: 1, background: false }}
        camera: camera {{ x: {N/2}px, y: {N/2}px, z: {-dist}px, targetX: {N/2}px, targetY: {N/2}px, targetZ: 0px, fov: {2*math.degrees(math.atan(.5*N/dist)):.6f}deg }}
        model blood {{ src: "blood.glb", height: {s*(hi[1]-lo[1]):.4f}px, x: {cx:.4f}px, y: {cy:.4f}px, z: 0px }}
    }}
}}
''', encoding="utf-8")
    for i in range(frames if name == "k" else 1):
      out = o / f"{name}{i}.png"; out.unlink(missing_ok=True)
      r = subprocess.run(["node", "core/src/cli.ts", "preview", str(o / f"{name}.forge"), str(i), str(out), "--renderer", "gpu"], cwd=sys.argv[3], capture_output=True, text=True)
      print(out.name, flush=True)
      if r.returncode: sys.exit(r.stderr[-1500:] + r.stdout[-500:])
load = lambda n: np.asarray(Image.open(o / f"{n}.png").convert("RGB")).astype(np.float32) / 255
K_, Wh = load("k0"), load("w0")
a = np.clip(1 - (Wh - K_).mean(-1), 0, 1); print("alpha", a.min(), a.max(), "corner", K_[0, 0], Wh[0, 0])
for i in range(1, frames): K_ = K_ + load(f"k{i}")          # each frame has its own grain, so the mean is cleaner
K_ = K_ / frames
path = sys.argv[2]; SS = 2
l, t, r, bb = ImageFont.truetype(path, 1000).getbbox("B"); f = ImageFont.truetype(path, 1000 * s * H * SS / (bb - t)); l, t, r, bb = f.getbbox("B")
im = Image.new("L", (N * SS, N * SS)); ImageDraw.Draw(im).text((ox * SS - (l + r) / 2, oy * SS - t), "B", font=f, fill=255)
letter = np.asarray(im.resize((N, N), Image.BOX)).astype(np.float32) / 255
u = s * H / 440
shade = np.roll(gaussian_filter(a, 3.4 * u), (round(3.2 * u), round(1.6 * u)), (0, 1)); tight = gaussian_filter(a, 1.1 * u)
bone = np.array((246, 233, 218), np.float32) / 255 * (1 - np.array((.50, .62, .66)) * (shade * .75 + tight * .25)[..., None])
img = (np.clip(K_ + (1 - a)[..., None] * bone * letter[..., None], 0, 1) * 255 + .5).astype(np.uint8)
Image.fromarray(img).resize((2048, 2048), Image.LANCZOS).save(Path(__file__).parent / "master.png", optimize=True)

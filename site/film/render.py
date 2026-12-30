"""Renders the film and the picture of the two glasses with FrameForge, and writes the files the page uses.

    python music.py work/song.wav
    python sim.py work/particles
    python render.py film work path/to/frameforge      # 288 frames, then film.mp4 and film.jpg
    python render.py glasses work path/to/frameforge   # glasses.webp
    python render.py card work path/to/frameforge path/to/Anton-Regular.ttf   # card.jpg, for links

Needs a FrameForge checkout with forge-rt built, ffmpeg, and Python 3 with numpy, scipy,
scikit-image and pillow. Frames that exist are not drawn again.
"""
import subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from skimage.restoration import denoise_nl_means
from score import FPS, FRAMES
from shape import blood, glb, revolve, speaker, studio

MEDIA = Path(__file__).resolve().parent.parent / "public" / "media"
CELL = .0135                                       # as in sim.py
WET = dict(rough=.12, metal=0, coat=1, cr=.02)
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

def frame(i, size=(1920, 1440, 576), samples=112, name="frame"):
    out = WORK / "frames" / f"{name}{i:04d}.png"
    if out.exists(): return
    folder = WORK / f"scene{i:04d}"; folder.mkdir(exist_ok=True)
    skin, travel = blood(WORK / "particles" / f"{i:04d}.npz", CELL)
    glb(folder / "blood.glb", [(skin, WET)]); speaker(folder / "speaker.glb", travel); studio(folder / "studio.hdr")
    p = draw(folder, "out", size, samples, [("speaker", ""), ("blood", "")], ((-.35, 1.95, 4.1), (0, .36, 0), 33))
    p.replace(out)
    for f in folder.iterdir(): f.unlink()
    folder.rmdir(); print(out.name, flush=True)

def film():
    (WORK / "frames").mkdir(exist_ok=True)
    with ThreadPoolExecutor(3) as pool: list(pool.map(frame, range(FRAMES)))       # one draws while the others build their models
    # The last frames melt into the first one, so the loop has no cut.
    load = lambda i: np.asarray(Image.open(WORK / "frames" / f"frame{i:04d}.png").convert("RGB")).astype(np.float32)
    first, tail = load(0), 9
    for k in range(tail):
        i = FRAMES - tail + k; a = (k + 1) / (tail + 1)
        Image.fromarray((load(i) * (1 - a) + first * a + .5).astype(np.uint8)).save(WORK / "frames" / f"loop{i:04d}.png")
        (WORK / "frames" / f"frame{i:04d}.png").replace(WORK / "frames" / f"kept{i:04d}.png"); (WORK / "frames" / f"loop{i:04d}.png").replace(WORK / "frames" / f"frame{i:04d}.png")
    encode()

def encode():
    """A key frame every fourth one keeps the seek bar quick."""
    ff = ["ffmpeg", "-v", "error", "-y"]; src = str(WORK / "frames" / "frame%04d.png"); cut = f"max(val-{GROUND}\\,0)"
    scale = f"scale=1280:960:flags=lanczos,format=gbrp,lutrgb={cut}:{cut}:{cut}"       # black behind, because the page adds the film to its own background
    subprocess.run(ff + ["-framerate", str(FPS), "-i", src, "-i", str(WORK / "song.wav"), "-vf", scale + ",format=yuv420p", "-c:v", "libx264", "-preset", "veryslow", "-tune", "film",
        "-crf", "25", "-g", "4", "-bf", "2", "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-c:a", "aac", "-b:a", "160k", "-shortest", "-movflags", "+faststart", str(MEDIA / "film.mp4")], check=True)
    subprocess.run(ff + ["-i", str(WORK / "frames" / f"frame{POSTER:04d}.png"), "-vf", scale, "-q:v", "3", str(MEDIA / "film.jpg")], check=True)

POSTER = 10                                        # the picture shown until the film loads

# --- The two glasses: 9.3 ml and 704 ml of blood, a millilitre for each megabyte ---

UNIT = 14.                                         # centimetres in one unit of the scene
BOTTLE, VIAL = (3.6, -1.5), (-7.2, 2.0)

def lathe(points, color, at):
    """Turns a profile of (x, y, corner radius) in centimetres around the axis at `at`."""
    line = []
    for i, (x, y, r) in enumerate(points):
        p = np.array([x, y])
        if r == 0 or i in (0, len(points) - 1): line.append(p); continue
        a, b = (np.array(points[j][:2]) - p for j in (i - 1, i + 1)); a, b = a / np.linalg.norm(a) * r, b / np.linalg.norm(b) * r
        line += [p + a * (1 - s) ** 2 + b * s ** 2 for s in np.linspace(0, 1, 14)]
    q = [a + (b - a) * s for a, b in zip(line, line[1:]) for s in (0, .02, .5, .98)] + [line[-1]]     # doubled beside corners, so flat stays flat
    q = np.maximum(np.array(q), [1e-4 * UNIT, -9]) / UNIT; p, n, c, t = revolve(q[:, 0], q[:, 1], color, 360)
    return p + np.array([at[0], 0, at[1]]) / UNIT, n, c, t

def vessel(R, H, ml, neck, tall, at, shoulder, wall):
    inner = R - wall; level = wall + ml / (np.pi * inner ** 2); foot = min(.35, R * .3); top = H + tall
    glass = lathe([(0, 0, 0), (R, 0, foot), (R, H, shoulder), (neck, H + shoulder * .8, shoulder * .35), (neck, top, 0)], [1, 1, 1], at)
    liquid = lathe([(0, wall, 0), (inner, wall, foot), (inner, level + .12, 0), (inner - .02, level + .12, 0), (inner - .12, level + .015, .05), (0, level, 0)], [.062, .0007, .0017], at)
    cap = lathe([(neck - .1, H + tall * .45, 0), (neck + .16, H + tall * .45, .03), (neck + .16, top + .25, .08), (0, top + .25, 0)], [.022, .021, .021], at)
    return glass, liquid, cap

def join(a, b): return tuple(np.concatenate(x) for x in ((a[0], b[0]), (a[1], b[1]), (a[2], b[2]), (a[3], b[3] + len(a[0]))))

def glasses():
    folder = WORK / "glasses"; folder.mkdir(exist_ok=True)
    both = [join(a, b) for a, b in zip(vessel(4.35, 15.2, 704, 2.0, 3.6, BOTTLE, 2.0, .15), vessel(1.12, 4.0, 9.3, .72, 1.25, VIAL, .5, .07))]
    for name, part, look in zip(("glass", "liquid", "caps"), both, (dict(rough=.02, metal=0, coat=0), WET, dict(rough=.45, metal=0, coat=.3, cr=.2))): glb(folder / f"{name}.glb", [(part, look)])
    studio(folder / "studio.hdr"); W, H = 1760, 990; S = W * .53
    eye, aim = np.array([-3, 12.5, 66.]) / UNIT, np.array([-.2, 8.9, 0]) / UNIT
    floor = f"    box floor {{ width: {S * 5:.0f}px, height: 20px, depth: {S * 5:.0f}px, x: {W / 2}px, y: {H / 2 + 10.5}px, z: 0px, color: #060606, roughness: 0.22 }}"
    clear = ", material: material { transmission: 1, thickness: 0px, ior: 1.5, roughness: 0.01 }"
    shots = [folder / f"take{k}.png" for k in range(5)]
    for k, shot in enumerate(shots):
        if not shot.exists(): draw(folder, shot.stem, (W, H, S), 256, [("liquid", ""), ("caps", ""), ("glass", clear)], (eye, aim, 21), floor, k)
    takes = [np.asarray(Image.open(shot).convert("RGB")).astype(np.float32) / 255 for shot in shots]
    im = np.sort(np.stack(takes), 0)[1:4].mean(0)                     # without the brightest and darkest take, stray sparks go
    im = denoise_nl_means(im, patch_size=5, patch_distance=7, h=.011, fast_mode=False, channel_axis=-1)
    Image.fromarray((im * 330 - GROUND * 1.6).clip(0, 255).astype(np.uint8)).save(MEDIA / "glasses.webp", quality=92, method=6)

def card(font):
    """The picture shown when someone shares the page."""
    CAP = 128                                      # height of the letters
    im = Image.new("RGB", (1200, 630), (GROUND,) * 3); shot = Image.open(WORK / "frames" / f"frame{POSTER:04d}.png").convert("RGB").resize((840, 630), Image.LANCZOS)
    im.paste(shot, (470, 0)); mark = Image.open(MEDIA / "b.webp").convert("RGBA"); k = CAP / 660.5; mark = mark.resize((round(mark.width * k), round(mark.height * k)), Image.LANCZOS)
    d = ImageDraw.Draw(im); f = ImageFont.truetype(font, round(CAP * 2048 / 1760)); d.text((60 + 902 * CAP / 1760, 240 + CAP), "LOODIFY", font=f, fill=(246, 233, 218), anchor="ls"); im.paste(mark, (58, 238), mark)
    im.save(MEDIA / "card.jpg", quality=90)

if __name__ == "__main__":
    what, WORK, FORGE = sys.argv[1], Path(sys.argv[2]).resolve(), sys.argv[3]
    {"film": film, "encode": encode, "glasses": glasses}[what]() if what != "card" else card(sys.argv[4])

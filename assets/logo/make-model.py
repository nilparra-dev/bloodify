"""Models the blood on the logo and the studio light it is rendered in.

Needs Python 3 with numpy, scipy, pillow and scikit-image, and Anton-Regular.ttf from
https://github.com/google/fonts/tree/main/ofl/anton. Writes blood.glb, box.json and studio.hdr:

    python assets/logo/make-model.py build/logo path/to/Anton-Regular.ttf

Lengths are in 1/440 of the letter height.
"""
import json, struct, sys, time
from pathlib import Path
here = Path(sys.argv[1]); here.mkdir(parents=True, exist_ok=True)
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt as edt, gaussian_filter, zoom
from skimage.measure import marching_cubes
K = 2.6; H = round(440 * K); TOP, BOT, SIDE = (round(v * K) for v in (14, 176, 14)); ZB, ZF = round(8 * K), round(26 * K)
Z = ZB; SS = 4; path = sys.argv[2]
l, t, r, b = ImageFont.truetype(path, 1000).getbbox("B"); f = ImageFont.truetype(path, round(1000 * H * SS / (b - t)))
l, t, r, b = f.getbbox("B"); W = (r - l) // SS
nx, ny, nz = W + 2 * SIDE, H + TOP + BOT, ZB + ZF
im = Image.new("L", (nx * SS, ny * SS)); ImageDraw.Draw(im).text((SIDE * SS - l, TOP * SS - t), "B", font=f, fill=255)
m = np.asarray(im) > 127
d2 = ((edt(~m) - edt(m)) / SS)[SS // 2::SS, SS // 2::SS].astype(np.float32) / K
Y = ((np.arange(ny, dtype=np.float32) - TOP) / K)[:, None, None]; X = ((np.arange(nx, dtype=np.float32) - SIDE) / K)[None, :, None]; ZZ = ((np.arange(nz, dtype=np.float32) - ZB) / K)[None, None, :]
ink = np.where((d2 < 0).any(0))[0]; X = X - (ink[0] - SIDE) / K; WU = (ink[-1] - ink[0] + 1) / K; OFF = int(ink[0]); rng = np.random.default_rng(11)
def wave(sy, sx):
    n = gaussian_filter(rng.standard_normal((ny // 4 + 2, nx // 4 + 2)).astype(np.float32), (sy * K / 4, sx * K / 4)); n = zoom(n / n.std(), 4, order=1)[:ny, :nx]; return n[:, :, None]
def step(a, b, v):
    s = np.clip((v - a) / (b - a), 0, 1); return s * s * (3 - 2 * s)
def smin(a, b, k):
    h = np.clip(k - np.abs(a - b), 0, None) / k; return np.minimum(a, b) - h * h * k * .25
slow, fine = wave(26, 13), wave(7, 5)
def run(d, u, y0, y1, neck, tip, wob=0., k=11, cz=1.):
    c0 = u * WU; pad = tip * 2 + k + abs(wob) + 6
    i0, i1 = max(0, int((c0 - pad) * K) + OFF), min(nx, int((c0 + pad) * K) + OFF); x = X[:, i0:i1]
    j0, j1 = max(0, int((y0 - pad) * K) + TOP), min(ny, int((y1 + pad) * K) + TOP); y = Y[j0:j1]
    s = np.clip((y - y0) / (y1 - y0), 0, 1); end = y1 - tip
    ripple = (1.12 - .42 * step(.1, .8, s)) * (1 + .13 * np.sin(y * .047 + u * 40) + .06 * np.sin(y * .121 + u * 90))   # drains thin above the bead
    rad = (neck + (tip - neck) * step(end - 3.6 * tip, end + .15 * tip, y)) * np.where(y < end - 3.6 * tip, ripple, 1 + (ripple - 1) * (1 - step(end - 3.6 * tip, end - 1.5 * tip, y))) + neck * 1.5 * (1 - step(0, .2, s)) ** 2
    c = c0 + wob * (np.sin(s * 5.3 + u * 20) - np.sin(u * 20))
    dy = np.where(y > end, y - end, np.where(y < y0, y0 - y, 0))
    d[j0:j1, i0:i1] = smin(d[j0:j1, i0:i1], np.sqrt((x - c) ** 2 + ((ZZ - cz) * 1.3) ** 2 + dy ** 2) - rad, k)
def drop(d, u, y, r, stretch=0., k=.01):
    c = u * WU; q = Y - y; w = r * (1 - stretch * np.clip(-q / (r * 2.6), 0, 1) ** .8)
    q = np.where(q < 0, q / (1 + 1.6 * stretch), q); np.minimum(d, np.sqrt((X - c) ** 2 + (ZZ * 1.1) ** 2 + q ** 2) - w, out=d)
def blood():
    u = X / WU; g = d2[:, :, None]
    edge = 25 + 9 * np.sin(u * 7.1 + .4) + 5 * np.sin(u * 15.5 + 1.2) + 2.5 * slow
    thick = 8.5 + 1.5 * slow + .5 * fine
    k = 9.; q, w = g - 3.0 - .5 * slow, Y - edge; h = np.clip(k - np.abs(q - w), 0, None) / k; g = np.maximum(q, w) + h * h * k * .25   # wraps over the top edge
    d = (np.sqrt(np.maximum(g + thick, 0) ** 2 + ZZ ** 2) - thick).astype(np.float32)
    #    across from  to   neck tip  wander
    for a in [(.205, 16, 528, 6.6, 12.6, 2.2), (.335, 14, 176, 4.4, 7.8, 1.0), (.520, 12, 118, 3.6, 6.6, .4), (.770, 14, 318, 5.4, 9.8, 1.6)]: run(d, *a)
    n = int(62 * K) + TOP; q = d2[:n, :, None] - 3.0 - .5 * slow[:n] - 9 * step(52, 62, Y[:n])      # an even coat along the top edge
    a = d[:n]; h = np.clip(5 - np.abs(a - q), 0, None) / 5; d[:n] = np.maximum(a, q) + h * h * 5 * .25
    drop(d, .212, 578, 7.4, .30)
    for a in [(.300, 292, 2.6), (.325, 303, 1.3), (.80, 372, 2.4), (.735, 349, 1.3), (.13, 236, 1.7)]: drop(d, *a)
    return d
def mesh(field, color):
    v, tri, n, _ = marching_cubes(gaussian_filter(np.pad(field, 1, constant_values=20), .7), 0, gradient_direction="ascent")
    v = v - 1; p = np.stack([v[:, 1] - SIDE - W / 2, -(v[:, 0] - TOP), v[:, 2] - Z], 1)
    n = np.stack([n[:, 1], -n[:, 0], n[:, 2]], 1)
    e = np.cross(p[tri[:, 1]] - p[tri[:, 0]], p[tri[:, 2]] - p[tri[:, 0]])
    if (e * n[tri[:, 0]]).sum() < 0: tri = tri[:, [0, 2, 1]]
    if ((p - p.mean(0)) * n).sum() < 0: n = -n; tri = tri[:, [0, 2, 1]]
    return p.astype("<f4"), n.astype("<f4"), color(v).astype("<f4"), tri.astype("<u4")
def glb(path, parts):
    blob, views, acc, prims, mats = b"", [], [], [], []
    def add(a, kind, target):
        nonlocal blob
        views.append(dict(buffer=0, byteOffset=len(blob), byteLength=a.nbytes, target=target)); blob += a.tobytes()
        d = dict(bufferView=len(views) - 1, componentType=5125 if a.dtype.kind == "u" else 5126, count=a.size if kind == "SCALAR" else len(a), type=kind)
        if kind == "VEC3": d.update(min=a.min(0).tolist(), max=a.max(0).tolist())
        acc.append(d); return len(acc) - 1
    for (p, n, c, tri), (rough, coat) in parts:
        prims.append(dict(attributes=dict(POSITION=add(p, "VEC3", 34962), NORMAL=add(n, "VEC3", 34962), COLOR_0=add(c, "VEC3", 34962)), indices=add(tri.ravel(), "SCALAR", 34963), material=len(mats)))
        mats.append(dict(pbrMetallicRoughness=dict(metallicFactor=0, roughnessFactor=rough), extensions=dict(KHR_materials_clearcoat=dict(clearcoatFactor=coat, clearcoatRoughnessFactor=.03))))
    js = json.dumps(dict(asset=dict(version="2.0"), extensionsUsed=["KHR_materials_clearcoat"], scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)], meshes=[dict(primitives=prims)], materials=mats, accessors=acc, bufferViews=views, buffers=[dict(byteLength=len(blob))])).encode()
    js += b" " * (-len(js) % 4)
    path.write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(blob)) + struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(blob), 0x004E4942) + blob)
    print(path.name, sum(len(q[0][3]) for q in parts), "triangles", len(blob) >> 20, "MB")


def red(v):
    h = np.clip(v[:, 2] - ZB, 0, None) / K                       # thin blood lets light through, thick blood swallows it
    k = np.exp(-h / 4.6)[:, None]
    return np.array([.150, .0012, .0030]) * (1 - k) + np.array([.60, .008, .009]) * k
part = mesh(blood(), red)
glb(here / "blood.glb", [(part, (.10, 1))])
lo, hi = part[0].min(0), part[0].max(0)
(here / "box.json").write_text(json.dumps(dict(lo=lo.tolist(), hi=hi.tolist(), H=H, W=W)))
# Studio light: a big soft window up left, a tall strip on the right, a rim from behind.
h, w = 512, 1024
lat, lon = np.meshgrid((.5 - (np.arange(h) + .5) / h) * 180, ((np.arange(w) + .5) / w - .5) * 360, indexing="ij")
img = np.zeros((h, w, 3)) + .035 + .05 * step(-20, 80, lat)[..., None]
def box(lo, la, bw, bh, col, power, soft=5):
    dx = np.abs((lon - lo + 180) % 360 - 180)
    k = (1 - step(bw / 2 - soft, bw / 2 + soft, dx)) * (1 - step(bh / 2 - soft, bh / 2 + soft, np.abs(lat - la)))
    img[:] += (k * power)[..., None] * np.array(col)
box(-38, 38, 40, 34, (1, .97, .93), 9, 4); box(16, 58, 30, 14, (1, .98, .95), 5, 3); box(58, 12, 16, 60, (1, .95, .92), 3.2, 6); box(150, 25, 50, 60, (1, .5, .45), .5); box(-150, 10, 24, 70, (.9, .93, 1), .25); box(0, 82, 200, 16, (1, 1, 1), 1.2)
mx = img.max(-1); e = np.ceil(np.log2(mx)); rgbe = np.concatenate([np.clip(img / 2 ** e[..., None] * 256, 0, 255), (e + 128)[..., None]], -1).astype(np.uint8)
(here / "studio.hdr").write_bytes(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 512 +X 1024\n" + rgbe.tobytes())
print("done", round(time.process_time()), "s")

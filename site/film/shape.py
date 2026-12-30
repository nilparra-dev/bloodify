"""The shapes of the film: the speaker, the skin of the blood around its particles, and the studio light.

Models are written as GLB with Y up. Needs numpy, scipy and scikit-image."""
import json, struct, sys, numpy as np
from pathlib import Path
from scipy.ndimage import gaussian_filter, map_coordinates
from scipy.sparse import coo_matrix, diags
from skimage.measure import marching_cubes
LO = np.array([-1.3, -1.3, -.5]); HI = np.array([1.3, 1.3, 1.75])
def prof(r):
    """Height of the dust cap, the paper cone, the surround and the frame at radius r."""
    r = np.asarray(r, float)
    paper = -.34 + (np.clip(r, .2, .78) - .2) ** .9 / .58 ** .9 * .34
    cap = np.where(r < .27, np.sqrt(np.maximum(.33 ** 2 - r ** 2, 0)) - .46, -9)
    roll = np.where((r > .78) & (r < .96), np.sqrt(np.maximum(.09 ** 2 - (r - .87) ** 2, 0)) * .8, -9)
    return np.where(r > .78, np.maximum(roll, 0.), np.maximum(paper, cap))
def moves(r):
    """How much of the cone's travel reaches radius r: all of the paper, none of the frame."""
    t = np.clip((r - .76) / .21, 0, 1); return 1 - t * t * (3 - 2 * t)
def yup(p): return np.stack([p[:, 0], p[:, 2], -p[:, 1]], 1)
def normals(p, t):
    f = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]]); n = np.zeros_like(p)
    for k in range(3): 
        for a in range(3): n[:, a] += np.bincount(t[:, k], f[:, a], len(p))
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
def smooth(p, t, it):
    n = len(p); e = np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]); e = np.concatenate([e, e[:, ::-1]])
    A = coo_matrix((np.ones(len(e), np.float32), (e[:, 0], e[:, 1])), (n, n)).tocsr(); A.data[:] = 1; W = diags(1 / np.maximum(np.asarray(A.sum(1)).ravel(), 1)) @ A
    for _ in range(it):
        p = p + .5 * (W @ p - p); p = p - .52 * (W @ p - p)
    return p
def glb(path, parts):
    blob, views, acc, prims, mats = [], [], [], [], []; size = 0
    def add(a, kind, target):
        nonlocal size
        b = a.tobytes(); views.append(dict(buffer=0, byteOffset=size, byteLength=len(b), target=target)); blob.append(b); size += len(b)
        d = dict(bufferView=len(views) - 1, componentType=5125 if a.dtype.kind == "u" else 5126, count=a.size if kind == "SCALAR" else len(a), type=kind)
        if kind == "VEC3": d.update(min=a.min(0).tolist(), max=a.max(0).tolist())
        acc.append(d); return len(acc) - 1
    c = 1.5; e = 1e-4; P = np.array([[-c, -c, -c], [-c + e, -c, -c], [-c, -c + e, -c], [c, c, c], [c - e, c, c], [c, c - e, c]])   # two specks that keep the box, and so the place, the same in every frame
    parts = parts + [((P, np.tile([0, 1., 0], (6, 1)), np.zeros((6, 3)), np.array([[0, 1, 2], [3, 4, 5]])), dict(rough=1, metal=0, coat=0))]
    for (p, n, col, t), m in parts:
        prims.append(dict(attributes=dict(POSITION=add(p.astype("<f4"), "VEC3", 34962), NORMAL=add(n.astype("<f4"), "VEC3", 34962), COLOR_0=add(col.astype("<f4"), "VEC3", 34962)), indices=add(t.astype("<u4").ravel(), "SCALAR", 34963), material=len(mats)))
        mats.append(dict(pbrMetallicRoughness=dict(metallicFactor=m["metal"], roughnessFactor=m["rough"]), extensions=dict(KHR_materials_clearcoat=dict(clearcoatFactor=m["coat"], clearcoatRoughnessFactor=m.get("cr", .03)))))
    js = json.dumps(dict(asset=dict(version="2.0"), extensionsUsed=["KHR_materials_clearcoat"], scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)], meshes=[dict(primitives=prims)], materials=mats, accessors=acc, bufferViews=views, buffers=[dict(byteLength=size)])).encode()
    js += b" " * (-len(js) % 4); blob = b"".join(blob)
    Path(path).write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(blob)) + struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(blob), 0x004E4942) + blob)
def blood(npz, dx, speck=30):
    d = np.load(npz); x = d["x"].astype(np.float32) / 8000; zc = float(d["zc"]); h = dx
    N = np.ceil((HI - LO) / h).astype(int); q = (x - LO) / h - .5; i = np.floor(q).astype(int); f = q - i; F = np.zeros(N.prod(), np.float32)
    for a in (0, 1):
        for b in (0, 1):
            for c in (0, 1):
                w = np.abs(1 - a - f[:, 0]) * np.abs(1 - b - f[:, 1]) * np.abs(1 - c - f[:, 2]); j = np.clip(i + [a, b, c], 0, N - 1)
                F += np.bincount((j[:, 0] * N[1] + j[:, 1]) * N[2] + j[:, 2], w, N.prod()).astype(np.float32)
    F = F.reshape(N) / 8
    c = [LO[k] + (np.arange(N[k]) + .5) * h for k in range(3)]; r = np.hypot(*np.meshgrid(c[0], c[1], indexing="ij")); s = prof(r) + zc * moves(r)
    k0 = np.clip(np.ceil((s - LO[2]) / h + .55).astype(int), 0, N[2] - 1); k = np.arange(N[2])[None, None]
    base = np.take_along_axis(F, k0[..., None], 2); F = np.where((k < k0[..., None]) & (k > k0[..., None] - 5), base, F)       # carry the blood into the paper so nothing shows between them
    thick = gaussian_filter(np.minimum(F, 1), .045 / h); G = gaussian_filter(np.minimum(F, 1.15), .85)
    v, t, _, _ = marching_cubes(G, .33, gradient_direction="ascent")
    v = v.astype(np.float64); from scipy.sparse.csgraph import connected_components
    A = coo_matrix((np.ones(len(t) * 2), (np.r_[t[:, 0], t[:, 1]], np.r_[t[:, 1], t[:, 2]])), (len(v),) * 2); _, lab = connected_components(A, False)
    keep = np.bincount(lab)[lab] > speck; t = t[keep[t[:, 0]]]; use = np.unique(t); m = np.zeros(len(v), int); m[use] = np.arange(len(use)); v = v[use]; t = m[t]
    v = smooth(v, t, 9); k = map_coordinates(thick, v.T, order=1)
    p = LO + (v + .5) * h; p = yup(p); n = normals(p, t)
    G2 = np.stack([map_coordinates(G, (v + [[a == 0, a == 1, a == 2]]).T, order=1) - map_coordinates(G, (v - [[a == 0, a == 1, a == 2]]).T, order=1) for a in range(3)], 1)
    if (n * yup(G2)).sum() > 0: t = t[:, ::-1]; n = -n
    k = np.clip((k - .10) / .5, 0, 1)[:, None]; col = np.array([.33, .0045, .0065]) * (1 - k) + np.array([.095, .0009, .0022]) * k      # thin blood lets light through, thick blood swallows it
    return (p, n, col, t), zc
def revolve(r, z, color, seg=720, wob=None):
    r = np.asarray(r, float); z = np.asarray(z, float); th = np.linspace(0, 2 * np.pi, seg, endpoint=False); R, T = np.meshgrid(r, th, indexing="ij"); Z = np.repeat(z[:, None], seg, 1)
    if wob is not None: Z = Z + wob(R, T)
    p = np.stack([R * np.cos(T), Z, -R * np.sin(T)], -1).reshape(-1, 3); a = np.arange(len(r) - 1)[:, None] * seg + np.arange(seg)[None]; b = np.arange(len(r) - 1)[:, None] * seg + (np.arange(seg)[None] + 1) % seg
    t = np.concatenate([np.stack([a, a + seg, b], -1).reshape(-1, 3), np.stack([b, a + seg, b + seg], -1).reshape(-1, 3)]); n = normals(p, t)
    c = np.tile(np.asarray(color, float), (len(p), 1)); 
    return p, n, c, t
def speaker(path, zc):
    rng = np.random.default_rng(4); g = gaussian_filter(rng.standard_normal((420, 720)), (1.6, 5), mode=("nearest", "wrap")); g /= g.std(); g2 = gaussian_filter(rng.standard_normal((420, 720)), (14, 30), mode=("nearest", "wrap")); g2 /= g2.std()
    r = np.linspace(.262, .785, 420); bone = np.array([.80, .735, .655])
    cone = revolve(r, prof(r) + zc * moves(r), bone, wob=lambda R, T: .00042 * g + .0009 * np.sin(R * 210) * (R > .3)); cone[2][:] *= (1 + .035 * g2.reshape(-1, 1))
    rc = np.linspace(1e-4, .272, 90); cap = revolve(rc, prof(np.minimum(rc, .2699)) + zc + .004, bone * .97)
    seam = revolve(.268 + .009 * np.cos(np.linspace(0, np.pi, 14)), prof(.268) + zc + .004 + .009 * np.sin(np.linspace(0, np.pi, 14)), [.62, .56, .49])
    rs = np.linspace(.772, .968, 90); roll = revolve(rs, np.maximum(prof(np.clip(rs, .7801, 2)), .004) + zc * moves(rs) + .002, [.017, .016, .016])
    fr = [.962, .964, .972, 1.10, 1.112, 1.118, 1.118, 1.104, 1.06]; fz = [-.02, .026, .034, .034, .030, .018, -.075, -.095, -.10]
    rr, zz = [], []
    for a in range(len(fr) - 1): s = np.linspace(0, 1, 8, endpoint=False); rr += list(fr[a] + (fr[a + 1] - fr[a]) * s); zz += list(fz[a] + (fz[a + 1] - fz[a]) * s)
    ring = revolve(rr, zz, [.030, .029, .029]); parts = [(cone, dict(rough=.86, metal=0, coat=0)), (cap, dict(rough=.62, metal=0, coat=.12, cr=.35)), (seam, dict(rough=.8, metal=0, coat=0)), (roll, dict(rough=.46, metal=0, coat=.25, cr=.3)), (ring, dict(rough=.42, metal=.6, coat=0))]
    P, Nn, C, T = [], [], [], []; o = 0                                   # eight hex bolts
    for a in range(8):
        th = a * np.pi / 4 + .2; c = np.array([1.042 * np.cos(th), 0, -1.042 * np.sin(th)])
        for prof_r, prof_z, seg in (([.034, .034, .031, .024], [.03, .048, .053, .054], 48), ([.024, .0175, .0170, 1e-4], [.054, .053, .034, .034], 6)):
            q = revolve(prof_r, prof_z, [.33, .32, .31], seg)
            f = q[0][q[3]].reshape(-1, 3); t = np.arange(len(f)).reshape(-1, 3); n = np.repeat(np.cross(f[1::3] - f[::3], f[2::3] - f[::3]), 3, 0); n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
            P.append(f + c); Nn.append(n); C.append(np.tile([.33, .32, .31], (len(f), 1))); T.append(t + o); o += len(f)
    parts.append(((np.concatenate(P), np.concatenate(Nn), np.concatenate(C), np.concatenate(T)), dict(rough=.28, metal=1, coat=0)))
    glb(path, parts)
def studio(path):
    h, w = 512, 1024; lat, lon = np.meshgrid((.5 - (np.arange(h) + .5) / h) * 180, ((np.arange(w) + .5) / w - .5) * 360, indexing="ij")
    st = lambda a, b, v: (lambda s: s * s * (3 - 2 * s))(np.clip((v - a) / (b - a), 0, 1)); img = np.zeros((h, w, 3)) + .012
    def box(lo, la, bw, bh, col, power, soft=5, ramp=0):
        dx = (lon - lo + 180) % 360 - 180; k = (1 - st(bw / 2 - soft, bw / 2 + soft, np.abs(dx))) * (1 - st(bh / 2 - soft, bh / 2 + soft, np.abs(lat - la)))
        img[:] += (k * power * (1 + ramp * dx / bw))[..., None] * np.array(col)
    box(-42, 40, 40, 34, (1, .955, .90), 9.5, 3, -.6); box(34, 30, 9, 46, (1, .95, .92), 6.5, 2); box(-112, 30, 22, 60, (1, .92, .86), 3.0, 8); box(112, 24, 16, 56, (.86, .9, 1), 1.6, 6); box(150, 40, 30, 20, (1, .97, .94), .5, 6)
    mx = img.max(-1); e = np.ceil(np.log2(mx)); rgbe = np.concatenate([np.clip(img / 2 ** e[..., None] * 256, 0, 255), (e + 128)[..., None]], -1).astype(np.uint8)
    Path(path).write_bytes(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 512 +X 1024\n" + rgbe.tobytes())

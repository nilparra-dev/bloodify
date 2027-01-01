"""Writes shapes as GLB models with Y up. Needs numpy."""
import json, struct
from pathlib import Path
import numpy as np


def normals(p, t):
    f = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]]); n = np.zeros_like(p)
    for k in range(3): 
        for a in range(3): n[:, a] += np.bincount(t[:, k], f[:, a], len(p))
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)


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

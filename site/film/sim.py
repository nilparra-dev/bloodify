"""Simulates the blood in the speaker cone for one loop of the song (MLS-MPM on the graphics card).

    python sim.py work/particles [cell size, 0.0135]

Needs Python 3 with numpy, scipy and warp-lang and an NVIDIA card. Writes one file of particles for
each frame, in about 12 minutes on an RTX 3050. Lengths are in radii of the speaker.
"""
import os, sys, time
import numpy as np, warp as wp
from score import *
from shape import HI, LO, prof

G, C, FILL = 12.5, 32., -.045           # gravity, speed of sound and level of the pool
SEP = 5.                                # how fast blood lets go of the paper
LEAD = 57                               # frames before the loop, so it starts on a stirred pool

if __name__ == "__main__":
    out = sys.argv[1]; dx = float(sys.argv[2]) if len(sys.argv) > 2 else .0135
    wp.config.quiet = True; wp.init()
    N = np.ceil((HI - LO) / dx).astype(int); nx, ny, nz = map(int, N)
    dt = .28 * dx / (C + 8); sub = int(np.ceil(1 / FPS / dt)); dt = 1 / FPS / sub
    lo = wp.vec3(*map(float, LO)); inv = 1 / dx
    R = np.linspace(0, 2, 1024); P = prof(R); tab = wp.array(P.astype(np.float32), dtype=float)
    s = dx / 2; g = [np.arange(-.8, .8, s), np.arange(-.8, .8, s), np.arange(-.36, FILL, s)]
    X = np.stack(np.meshgrid(*g, indexing="ij"), -1).reshape(-1, 3); r = np.hypot(X[:, 0], X[:, 1])
    X = X[(X[:, 2] > np.interp(r, R, P) + .4 * dx) & (r < .78)]; X += np.random.default_rng(1).uniform(-.2, .2, X.shape) * s
    n = len(X); vol = s ** 3
    print("cells", nx, ny, nz, "particles", n, "substeps", sub, "volume", round(n * vol, 4), flush=True)
    x = wp.array(X.astype(np.float32), dtype=wp.vec3); v = wp.zeros(n, dtype=wp.vec3); B = wp.zeros(n, dtype=wp.mat33); J = wp.ones(n, dtype=float)
    gm = wp.zeros(nx * ny * nz, dtype=float); gv = wp.zeros(nx * ny * nz, dtype=wp.vec3)
    K = float(C * C)      # per unit density
    @wp.func
    def ix(i: int, j: int, k: int): return (i * ny + j) * nz + k
    @wp.func
    def height(tab: wp.array(dtype=float), r: float):
        f = wp.clamp(r * 511.5, 0., 1022.); i = int(f); return wp.lerp(tab[i], tab[i + 1], f - float(i))
    @wp.func
    def pick(i: int, a: float, b: float, c: float):
        if i == 0: return a
        if i == 1: return b
        return c
    @wp.func
    def moves(r: float): return 1. - wp.smoothstep(.76, .97, r)
    @wp.kernel
    def p2g(x: wp.array(dtype=wp.vec3), v: wp.array(dtype=wp.vec3), B: wp.array(dtype=wp.mat33), J: wp.array(dtype=float), gm: wp.array(dtype=float), gv: wp.array(dtype=wp.vec3), dt: float, visc: float):
        p = wp.tid(); q = (x[p] - lo) * inv; b = wp.vec3i(int(q[0] - .5), int(q[1] - .5), int(q[2] - .5)); f = q - wp.vec3(float(b[0]), float(b[1]), float(b[2]))
        w0 = wp.vec3(.5 * (1.5 - f[0]) ** 2., .5 * (1.5 - f[1]) ** 2., .5 * (1.5 - f[2]) ** 2.)
        w1 = wp.vec3(.75 - (f[0] - 1.) ** 2., .75 - (f[1] - 1.) ** 2., .75 - (f[2] - 1.) ** 2.)
        w2 = wp.vec3(.5 * (f[0] - .5) ** 2., .5 * (f[1] - .5) ** 2., .5 * (f[2] - .5) ** 2.)
        j = J[p]; pr = K * (1. - j)
        if j > 1.: pr = pr * .004
        D = B[p] + wp.transpose(B[p])
        A = B[p] + (wp.identity(n=3, dtype=float) * pr * j - D * visc) * (dt * 4. * float(inv * inv))
        for a in range(3):
            for c in range(3):
                for e in range(3):
                    wa = pick(a, w0[0], w1[0], w2[0]); wc = pick(c, w0[1], w1[1], w2[1]); we = pick(e, w0[2], w1[2], w2[2])
                    w = wa * wc * we; d = (wp.vec3(float(a), float(c), float(e)) - f) * float(dx); i = ix(b[0] + a, b[1] + c, b[2] + e)
                    wp.atomic_add(gm, i, w); wp.atomic_add(gv, i, w * (v[p] + A * d))
    bump = wp.zeros(14, dtype=wp.vec4)
    @wp.kernel
    def grid(gm: wp.array(dtype=float), gv: wp.array(dtype=wp.vec3), tab: wp.array(dtype=float), dt: float, zc: float, vc: float, bump: wp.array(dtype=wp.vec4), push: float, sigma: float):
        i, j, k = wp.tid(); id = ix(i, j, k); m = gm[id]
        if m < 1e-6:
            gv[id] = wp.vec3(); return
        u = gv[id] / m + wp.vec3(0., 0., -G * dt)
        if i > 2 and j > 2 and k > 2 and i < nx - 3 and j < ny - 3 and k < nz - 3:      # surface tension along the curvature of the mass field
            gx = gm[ix(i + 1, j, k)] - gm[ix(i - 1, j, k)]; gy = gm[ix(i, j + 1, k)] - gm[ix(i, j - 1, k)]; gz = gm[ix(i, j, k + 1)] - gm[ix(i, j, k - 1)]
            g = wp.vec3(gx, gy, gz) * .5; l = wp.length(g)
            if l > .35 and m < 7.:
                h = wp.vec3(0.)
                xx = gm[ix(i + 1, j, k)] + gm[ix(i - 1, j, k)] - 2. * m; yy = gm[ix(i, j + 1, k)] + gm[ix(i, j - 1, k)] - 2. * m; zz = gm[ix(i, j, k + 1)] + gm[ix(i, j, k - 1)] - 2. * m
                xy = .25 * (gm[ix(i + 1, j + 1, k)] + gm[ix(i - 1, j - 1, k)] - gm[ix(i + 1, j - 1, k)] - gm[ix(i - 1, j + 1, k)])
                xz = .25 * (gm[ix(i + 1, j, k + 1)] + gm[ix(i - 1, j, k - 1)] - gm[ix(i + 1, j, k - 1)] - gm[ix(i - 1, j, k + 1)])
                yz = .25 * (gm[ix(i, j + 1, k + 1)] + gm[ix(i, j - 1, k - 1)] - gm[ix(i, j + 1, k - 1)] - gm[ix(i, j - 1, k + 1)])
                nr = g / l
                nn = nr[0] * nr[0] * xx + nr[1] * nr[1] * yy + nr[2] * nr[2] * zz + 2. * (nr[0] * nr[1] * xy + nr[0] * nr[2] * xz + nr[1] * nr[2] * yz)
                kap = wp.clamp(-(xx + yy + zz - nn) / l, -1.2, 1.2)
                u = u + nr * (kap * sigma * dt * float(inv * inv) * l / wp.max(m, 2.))
        P = lo + wp.vec3(float(i), float(j), float(k)) * float(dx); r = wp.sqrt(P[0] * P[0] + P[1] * P[1]); mv = moves(r)
        h0 = height(tab, r) + zc * mv
        if P[2] < h0 + .3 * float(dx):
            e = 1.5 * float(dx); sl = (height(tab, r + e) - height(tab, wp.max(r - e, 0.))) / (e + wp.min(e, r)); q = wp.max(r, 1e-4)
            nw = wp.normalize(wp.vec3(-sl * P[0] / q, -sl * P[1] / q, 1.))
            wv = wp.vec3(0., 0., vc * mv); d = u - wv; dn = wp.dot(d, nw)
            t = d - nw * dn; deep = P[2] < h0 - 1.2 * float(dx)
            if dn < 0.: dn = 0.
            else: dn = dn * wp.exp(-dt * SEP)
            u = wv + nw * dn + t * wp.exp(-dt * 20.)
            if deep: u = wv
        if push > 0. and r < .76 and P[2] - h0 < .4:      # a kick throws narrow columns, the top faster than the foot, so they stretch and break
            tg = float(0.)
            for q2 in range(14):
                bb = bump[q2]; dx2 = P[0] - bb[0]; dy2 = P[1] - bb[1]; tg = tg + bb[2] * wp.exp(-(dx2 * dx2 + dy2 * dy2) / (bb[3] * bb[3]))
            tg = tg * push * wp.clamp((P[2] - h0) / .15, 0., 2.4)
            if tg > u[2]: u = wp.vec3(u[0], u[1], u[2] + (tg - u[2]) * (1. - wp.exp(-dt * 260.)))
        if i < 3 or i > nx - 4: u = wp.vec3(0., u[1], u[2])
        if j < 3 or j > ny - 4: u = wp.vec3(u[0], 0., u[2])
        if k > nz - 4 or k < 3: u = wp.vec3(u[0], u[1], 0.)
        gv[id] = u
    @wp.kernel
    def g2p(x: wp.array(dtype=wp.vec3), v: wp.array(dtype=wp.vec3), B: wp.array(dtype=wp.mat33), J: wp.array(dtype=float), gm: wp.array(dtype=float), gv: wp.array(dtype=wp.vec3), dt: float):
        p = wp.tid(); q = (x[p] - lo) * inv; b = wp.vec3i(int(q[0] - .5), int(q[1] - .5), int(q[2] - .5)); f = q - wp.vec3(float(b[0]), float(b[1]), float(b[2]))
        w0 = wp.vec3(.5 * (1.5 - f[0]) ** 2., .5 * (1.5 - f[1]) ** 2., .5 * (1.5 - f[2]) ** 2.)
        w1 = wp.vec3(.75 - (f[0] - 1.) ** 2., .75 - (f[1] - 1.) ** 2., .75 - (f[2] - 1.) ** 2.)
        w2 = wp.vec3(.5 * (f[0] - .5) ** 2., .5 * (f[1] - .5) ** 2., .5 * (f[2] - .5) ** 2.)
        nv = wp.vec3(0.); nb = wp.mat33(0.); dens = float(0.)
        for a in range(3):
            for c in range(3):
                for e in range(3):
                    wa = pick(a, w0[0], w1[0], w2[0]); wc = pick(c, w0[1], w1[1], w2[1]); we = pick(e, w0[2], w1[2], w2[2])
                    w = wa * wc * we; d = (wp.vec3(float(a), float(c), float(e)) - f) * float(dx); i = ix(b[0] + a, b[1] + c, b[2] + e); u = gv[i]
                    nv = nv + u * w; nb = nb + wp.outer(u, d) * (w * 4. * float(inv * inv)); dens = dens + w * gm[i]
        s = wp.length(nv)
        if s > 6.05: nv = nv * (6.05 / s)      # keeps the highest drop in the picture
        v[p] = nv; B[p] = nb; j = J[p] * (1. + dt * wp.trace(nb))
        # the grid's own density keeps the volume from drifting
        j = wp.lerp(j, wp.clamp(8. / wp.max(dens, 1.), .9, 1.08), .004); J[p] = wp.clamp(j, .8, 1.02)
        y = x[p] + nv * dt; m = 3. * float(dx); lim = lo + wp.vec3(float(nx), float(ny), float(nz)) * float(dx)
        x[p] = wp.vec3(wp.clamp(y[0], lo[0] + m, lim[0] - m), wp.clamp(y[1], lo[1] + m, lim[1] - m), wp.clamp(y[2], lo[2] + m, lim[2] - m))
    @wp.kernel
    def clear(a: wp.array(dtype=float), b: wp.array(dtype=wp.vec3)):
        i = wp.tid(); a[i] = 0.; b[i] = wp.vec3()
    top = -9.; t0 = time.time(); first = LEAD; total = FRAMES + LEAD
    os.makedirs(out, exist_ok=True)
    kb = np.array([k[0] * BEAT for k in KICKS])
    for fr in range(total):
        if fr >= first: np.savez(f"{out}/{(fr - first) % FRAMES:04d}.npz", x=(x.numpy() * 8000).astype(np.int16), zc=float(cone((fr - first) / FPS)))
        ts = (fr - first) / FPS + LOOP * 4 + np.arange(sub + 1) * dt; zc = cone(ts); vc = np.gradient(zc, dt)
        age = (ts[:, None] % LOOP) - kb[None]; push = np.where((age >= 0) & (age < UP), np.sin(np.pi * np.clip(age / UP, 0, 1)), 0).max(1)
        lt = (fr - first + .01) / FPS % LOOP; kick = max(0, int(np.searchsorted(kb, lt, "right")) - 1)
        bump.assign(jets(kick))
        for i in range(sub):
            wp.launch(clear, gm.shape[0], [gm, gv])
            wp.launch(p2g, n, [x, v, B, J, gm, gv, dt, .0009])
            wp.launch(grid, (nx, ny, nz), [gm, gv, tab, dt, float(zc[i]), float(vc[i]), bump, float(push[i]), .014])
            wp.launch(g2p, n, [x, v, B, J, gm, gv, dt])
        top = max(top, float(np.percentile(x.numpy()[:, 2], 99.7)))
        if fr % 9 == 8:
            q = x.numpy(); print(fr, 'top', round(top, 2), round(time.time() - t0, 1), "s zmax", round(float(np.percentile(q[:, 2], 99.9)), 2), "out", int((np.hypot(q[:, 0], q[:, 1]) > .97).sum()), "J", round(float(J.numpy().mean()), 3), flush=True); top = -9.

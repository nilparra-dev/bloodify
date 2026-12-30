"""The four bars that move the speaker. Beats of the kick and its strength."""
import numpy as np
BPM, FPS, BEATS = 100, 30, 16
BEAT = 60 / BPM; LOOP = BEATS * BEAT; FRAMES = round(LOOP * FPS)
# Beat and strength of each kick. hero.blood holds the same list in seconds.
KICKS = [(0, 1.0), (1.5, .55), (2, .9), (4, 1.0), (5.5, .6), (6, .8), (7, .75), (8, 1.05), (9.5, .6), (10, .9), (11.5, .6), (12, 1.1), (13, .6)]
UP, DOWN = .042, .26
def cone(t, amp=.022):
    """Height of the cone at loop time t."""
    t = np.asarray(t, float) % LOOP; z = np.zeros_like(t)
    for b, s in KICKS:
        a = t - b * BEAT
        up = np.where((a >= 0) & (a < UP), .5 - .5 * np.cos(np.pi * a / UP), 0)
        dn = np.where(a >= UP, np.exp(-((a - UP) / DOWN) * 4.2) * np.cos((a - UP) * 24), 0)
        z += s * amp * (up + dn)
    return z

def jets(i):
    """Where kick i throws the blood: x, y, strength and width of up to 14 spots."""
    rng = np.random.default_rng(70 + i); s = KICKS[i][1]; n = 12 if s > .8 else 8; out = np.zeros((14, 4), np.float32); a0 = rng.uniform(0, 7)
    for j in range(n):
        a = a0 + j * 2.39996 + rng.normal(0, .25); r = .16 + .36 * np.sqrt((j + .3) / n)
        out[j] = r * np.cos(a), r * np.sin(a), rng.uniform(2.6, 6.4) * (.5 + .5 * s), rng.uniform(.06, .108)
    out[12] = rng.normal(0, .05), rng.normal(0, .05), 5.8 * (s > .8), .14
    return out

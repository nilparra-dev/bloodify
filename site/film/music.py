"""Four bars at 100 BPM in F minor on the kicks of score.py. Every sound is synthesized here.

    python music.py work/song.wav
"""
import sys
import numpy as np
from scipy.signal import butter, sosfilt, fftconvolve
from scipy.io import wavfile
from score import *
SR = 48000; N = round(LOOP * SR); rng = np.random.default_rng(3); T = 2 * N + 4 * SR
L, R = np.zeros(T), np.zeros(T); duck = np.ones(T)
def f(m): return 440 * 2 ** ((m - 69) / 12)
def put(a, t, g=1, pan=0):
    i = round(t * SR); a = a[: T - i]; L[i:i + len(a)] += a * g * np.sqrt(.5 - pan / 2) * 1.41; R[i:i + len(a)] += a * g * np.sqrt(.5 + pan / 2) * 1.41
def lp(x, c, o=2, kind="low"): return sosfilt(butter(o, c, kind, fs=SR, output="sos"), x)
def env(n, a, d): t = np.arange(n) / SR; return np.minimum(t / a, 1) * np.exp(-np.maximum(t - a, 0) / d)
def kick(v):
    n = int(.5 * SR); t = np.arange(n) / SR; fr = 44 + 118 * np.exp(-t / .028) + 420 * np.exp(-t / .004); x = np.sin(2 * np.pi * np.cumsum(fr) / SR) * np.exp(-t / .16)
    x += lp(rng.standard_normal(n), 3500) * np.exp(-t / .004) * .5; return np.tanh(x * 1.9) * v
def clap():
    n = int(.4 * SR); t = np.arange(n) / SR; e = sum(np.exp(-np.maximum(t - d, 0) / .008) * (t >= d) for d in (0, .011, .023)) * .5 + np.exp(-t / .09) * .5; return lp(lp(rng.standard_normal(n), 900, 2, "high"), 7000) * e
def hat(d): n = int(.2 * SR); return lp(rng.standard_normal(n), 7800, 4, "high") * env(n, .001, d)
def drip(m):
    n = int(.35 * SR); t = np.arange(n) / SR; return np.sin(2 * np.pi * np.cumsum(f(m) * (1 + .9 * (1 - np.exp(-t / .045)))) / SR) * env(n, .002, .05)
def bell(m):
    n = int(1.2 * SR); t = np.arange(n) / SR; w = 2 * np.pi * f(m) * t; return np.sin(w + 1.6 * np.exp(-t / .12) * np.sin(2.0 * w)) * env(n, .003, .28)
chords = [(41, [56, 60, 63, 67]), (37, [56, 60, 61, 65]), (44, [55, 60, 63, 68]), (39, [55, 58, 63, 65])]
dry = []
for lap in range(2):
    o = lap * LOOP
    for b, v in KICKS:
        put(kick(min(v, 1)), o + b * BEAT, .80); i = round((o + b * BEAT) * SR); k = np.arange(int(.42 * SR)) / SR; duck[i:i + len(k)] = np.minimum(duck[i:i + len(k)], 1 - .85 * v * np.exp(-k / .11))
sL, sR = L.copy(), R.copy(); L[:] = 0; R[:] = 0                       # what gets ducked
for lap in range(2):
    o = lap * LOOP
    for c, (root, notes) in enumerate(chords):
        t0 = o + c * 4 * BEAT; n = int(4.4 * BEAT * SR); t = np.arange(n) / SR; e = np.minimum(t / .25, 1) * np.minimum((n / SR - t) / .35, 1)
        for m in notes:
            for d, p in ((-.09, -.8), (.0, 0), (.08, .8)):
                w = f(m + d) * t + rng.random(); x = 2 * (w % 1) - 1; put(lp(x, 620 + 260 * c, 4) * e, t0, .034, p)
        for s, g in ((0, 1), (1.5, .7), (2.5, .9), (3.25, .6)):
            if c == 3 and s > 1: continue
            n = int(.95 * BEAT * SR); t = np.arange(n) / SR; w = f(root - 12) * t * 2 * np.pi; put(np.tanh(1.8 * (np.sin(w) + .35 * np.sin(2 * w + .4))) * np.minimum(t / .006, 1) * np.minimum((n / SR - t) / .05, 1), t0 + s * BEAT, .27 * g)
sL += L * duck; sR += R * duck; L[:] = 0; R[:] = 0                     # what goes to the echo
for lap in range(2):
    o = lap * LOOP; arp = [0, 2, 3, 1, 2, 3, 0, 3]
    for i in range(32):
        c = i // 8; m = chords[c][1][arp[i % 8]] + 12
        if i in (1, 4, 9, 12, 17, 19, 25) or i > 28: continue
        put(bell(m), o + i * .5 * BEAT, .085 * (.7 + .3 * (i % 3 == 0)), .5 * np.sin(i * 1.7))
    for b in (2, 6, 10): put(clap(), o + b * BEAT, .20)
    for i in range(56):
        b = i / 4
        if b < 13.4 and i % 4 != 0: put(hat(.05 if i % 4 == 2 else .018), o + b * BEAT, .10 if i % 4 == 2 else .04 + .02 * (i % 3 == 0), .25)
    for b, m in ((14, 79), (14.75, 84), (15.25, 77), (15.5, 82)): put(drip(m), o + b * BEAT, .10, rng.uniform(-.6, .6))
wetL, wetR = L.copy(), R.copy(); D = round(.75 * BEAT * SR)
for k in range(1, 6):
    a, b = (L, R) if k % 2 == 0 else (R, L); g = .42 ** k; wetL[D * k:] += lp(a, 2600)[:-D * k] * g; wetR[D * k:] += lp(b, 2600)[:-D * k] * g
n = int(2.2 * SR); ir = [lp(rng.standard_normal(n), 4200) * np.exp(-np.arange(n) / SR / .5) for _ in range(2)]; ir = [x / np.sqrt((x ** 2).sum()) for x in ir]
sL += wetL + .22 * fftconvolve(wetL, ir[0])[:T]; sR += wetR + .22 * fftconvolve(wetR, ir[1])[:T]
x = np.stack([sL, sR], 1)[N:2 * N]; x = lp(x.T, 28, 2, "high").T; x = np.tanh(x * 1.15); x *= .89 / np.abs(x).max()
wavfile.write(sys.argv[1], SR, (x * 32767).astype(np.int16)); print(N / SR, "s rms dB", 20 * np.log10(np.sqrt((x ** 2).mean())))

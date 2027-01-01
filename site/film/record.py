"""Films the live scene of the first screen, for the visitors whose phone or computer cannot run it.

    python record.py film work wide          # and `tall`: about three quarters of an hour each
    python record.py film work tall 20       # only the first seconds, to try something
    python record.py encode work             # cuts both into pieces for the page, in two qualities
    python record.py card work path/to/Anton-Regular.ttf   # card.jpg, for links

It runs the scene of public/live as it is, with a clock of its own, so the entrance, the song and the
blood are the same and the speed of the computer does not matter. Each frame is drawn many times over.
Needs Chrome, a graphics card with WebGPU, ffmpeg, and Python 3 with playwright, numpy and pillow.
"""
import json, subprocess, sys, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent; PUBLIC = HERE.parent / "public"; LIVE, MEDIA = PUBLIC / "live", PUBLIC / "media"
SHOTS = {                                          # speaker: its width in pixels; shift: its centre, from -1 to 1
    "wide": dict(width=1920, height=960, speaker=700, shift=[.30, .02], samples=10),
    "tall": dict(width=1080, height=1320, speaker=880, shift=[0, -.17], samples=10),
}


def changed(name, *swaps):
    """A file of the live scene with a few lines changed. Fails when those lines are not there any more."""
    s = (LIVE / name).read_text(encoding="utf-8")
    for a, b in swaps:
        assert s.count(a) == 1, f"{name} changed: {a}"; s = s.replace(a, b)
    return s


def scene():
    return changed("scene.js",
        ('import { Sound } from "./sound.js"\n', "const Sound = window.Notes\n"),
        ("light, flash, clock }) {\n    const { blood", "light, flash, clock, history: told }) {\n    const { blood"),
        ("const history = fresh ?", "const history = told ?? (fresh ?"), ("Math.min(this.still + 8, 400) : 0\n", "Math.min(this.still + 8, 400) : 0)\n"),
        ("configure({ device, format })", "configure({ device, format, usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC })"),
        ("  picture.pixels = FEWEST * 1.6\n  picture.clean()", "  picture.pixels = Infinity\n  picture.clean()"),
        ("    const speaker = clamp(width * 0.47, 480, 800)\n", "    const speaker = window.shot.speaker\n"),
        ("    const shift = [(Math.min(width, 1500) * 0.4) / width, 0.02]\n", "    const shift = window.shot.shift\n"),
        ("    picture.draw(encoder, camera.look(), { ...size, dt, frozen: !running, light, flash, clock })\n    device.queue.submit([encoder.finish()])\n",
         "    window.shoot(picture, device, encoder, camera.look(), { ...size, dt, frozen: !running, light, flash, clock })\n"))


def quiet_post():
    """The page prints its own grain over everything. In the film it would only take the place of detail."""
    return changed("post.wgsl", ("gr * (.012 + .026 *", ".3 * gr * (.012 + .026 *"))


def offline_sound():
    return changed("sound.js", ("this.#audio = new AudioContext({ sampleRate: SAMPLE_RATE })", "this.#audio = window.offline"), ("    await this.#audio.resume()\n", ""),
        ('get running() { return this.#audio?.state === "running" }', "get running() { return true }"))


def serve(shot, work, name):
    size = (shot["width"], shot["height"]); row = -(-size[0] * 4 // 256) * 256
    film = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgra", "-s", f"{row // 4}x{size[1]}", "-r", "60", "-i", "-", "-vf", f"crop={size[0]}:{size[1]}:0:0,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
        "-c:v", "libx264", "-preset", "veryfast", "-qp", "12", "-g", "60", str(work / f"{name}.mkv")], stdin=subprocess.PIPE)
    made = {"scene.js": scene, "post.wgsl": quiet_post, "sound-offline.js": offline_sound}
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        def log_message(self, *_): pass
        def send(self, body, kind):
            self.send_response(200); self.send_header("Content-Type", kind); self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
        def do_GET(self):
            path = self.path.lstrip("/")
            if not path: return self.send(b'<!doctype html><style>body{margin:0}</style><script type="module" src="/record.js"></script>', "text/html")
            if path in made: return self.send(made[path]().encode(), "text/javascript")
            for file in (HERE / path if path == "record.js" else LIVE / path, PUBLIC / path, MEDIA / path):
                if file.is_file(): return self.send(file.read_bytes(), "text/javascript" if path.endswith(".js") else "application/octet-stream")
            self.send_response(404); self.send_header("Content-Length", "0"); self.end_headers()
        def do_POST(self):
            body = self.rfile.read(int(self.headers["Content-Length"]))
            film.stdin.write(body) if self.path == "/frame" else (work / f"{name}.f32").write_bytes(body); self.send(b"", "text/plain")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler); threading.Thread(target=server.serve_forever, daemon=True).start(); return server, film


def film(work, name, seconds):
    from playwright.sync_api import sync_playwright
    work.mkdir(parents=True, exist_ok=True); shot = SHOTS[name]; server, out = serve(shot, work, name)
    with sync_playwright() as p:
        browser = p.chromium.launch(channel="chrome", headless=True, args=["--force_high_performance_gpu", "--enable-unsafe-webgpu"])
        page = browser.new_page(viewport=dict(width=shot["width"], height=shot["height"])); page.set_default_timeout(0)
        page.on("console", lambda m: print(m.text, flush=True)); page.on("pageerror", lambda e: print(e, flush=True))
        page.goto(f"http://127.0.0.1:{server.server_port}/"); page.wait_for_function("window.ready")
        told = page.evaluate("([shot, seconds]) => record(shot, seconds)", [shot, seconds]); browser.close()
    out.stdin.close(); out.wait(); server.shutdown(); (work / f"{name}.json").write_text(json.dumps(told))
    print(f"{name}: {told['frames']} frames, the song starts at {told['start']} s, {len(told['kicks'])} kicks", flush=True)


QUALITIES = {                                      # share of the recorded size, quality, top speed in kbit/s
    "high": (1, 23, 3000), "low": (2 / 3, 25, 1300),
}


def encode(work):
    """Pieces of four seconds, so a visitor only downloads what they watch. Sound and picture go together."""
    from PIL import Image
    for name, shot in SHOTS.items():
        if not (work / f"{name}.json").exists(): continue
        told = json.loads((work / f"{name}.json").read_text()); out = PUBLIC / "film" / name; out.mkdir(parents=True, exist_ok=True); runs, lines = [], ["#EXTM3U", "#EXT-X-VERSION:7", "#EXT-X-INDEPENDENT-SEGMENTS"]
        for old in out.iterdir(): old.unlink()
        for quality, (size, rate, top) in QUALITIES.items():
            w, h = (round(shot[k] * size / 2) * 2 for k in ("width", "height"))
            runs.append(subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-i", str(work / f"{name}.mkv"), "-f", "f32le", "-ac", "2", "-ar", "48000", "-i", str(work / f"{name}.f32"), "-map", "0:v", "-map", "1:a",
                "-vf", f"scale={w}:{h}:flags=lanczos", "-c:v", "libx264", "-preset", "slow", "-profile:v", "high", "-level", "4.2", "-crf", str(rate), "-maxrate", f"{top}k", "-bufsize", f"{top * 2}k", "-aq-mode", "3",
                "-g", "240", "-keyint_min", "240", "-sc_threshold", "0", "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-af", "volume=0.92", "-c:a", "aac", "-b:a", "160k" if size == 1 else "96k",
                "-f", "hls", "-hls_time", "4", "-hls_playlist_type", "vod", "-hls_segment_type", "fmp4", "-hls_flags", "independent_segments", "-hls_fmp4_init_filename", f"{quality}.mp4",
                "-hls_segment_filename", f"{quality}-%d.m4s", f"{quality}.m3u8"], cwd=out))
            lines += [f'#EXT-X-STREAM-INF:BANDWIDTH={top * 1000 + 200000},RESOLUTION={w}x{h},FRAME-RATE=60,CODECS="avc1.64002a,mp4a.40.2"', f"{quality}.m3u8"]
        for run in runs: run.wait()
        (out / "index.m3u8").write_text("\n".join(lines) + "\n")
        (out / "film.json").write_text(json.dumps(dict(start=told["start"], length=round(told["length"], 3), pieces=len(list(out.glob("high-*.m4s"))), kicks=told["kicks"]), separators=(",", ":")))
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(work / f"{name}.mkv"), "-frames:v", "1", str(work / "dark.png")], check=True); Image.open(work / "dark.png").convert("RGB").save(out / "dark.webp", quality=80, method=6)
        print(name, *(f"{q}: {sum(f.stat().st_size for f in out.glob(q + '-*')) / 1e6:.1f} MB" for q in QUALITIES))


def card(work, font):
    """The picture shown when someone shares the page."""
    from PIL import Image, ImageDraw, ImageFont
    cap = 128; told = json.loads((work / "wide.json").read_text()); at = told["start"] + told["kicks"][0][0] + .12
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", str(at), "-i", str(work / "wide.mkv"), "-frames:v", "1", str(work / "card.png")], check=True)
    im = Image.open(work / "card.png").convert("RGB").resize((1400, 700), Image.LANCZOS).crop((50, 30, 1250, 660)); mark = Image.open(MEDIA / "b.webp").convert("RGBA"); k = cap / 660.5
    mark = mark.resize((round(mark.width * k), round(mark.height * k)), Image.LANCZOS); d = ImageDraw.Draw(im); f = ImageFont.truetype(font, round(cap * 2048 / 1760))
    d.text((60 + 902 * cap / 1760, 240 + cap), "LOODIFY", font=f, fill=(246, 233, 218), anchor="ls"); im.paste(mark, (58, 238), mark); im.save(MEDIA / "card.jpg", quality=90)


if __name__ == "__main__":
    what, work = sys.argv[1], Path(sys.argv[2]).resolve()
    if what == "film": film(work, sys.argv[3], float(sys.argv[4]) if len(sys.argv) > 4 else 1e9)
    elif what == "encode": encode(work)
    elif what == "card": card(work, sys.argv[3])

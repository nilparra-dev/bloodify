// The live first screen: a speaker full of blood in a red room, simulated and drawn on the graphics card.
// film.js opens it. Visitors whose computer cannot keep up see the film instead.

import { Blood } from "./blood.js"
import { Entrance } from "./entrance.js"
import { listen } from "./song.js"
import { Sound } from "./sound.js"

const SONG = "../media/song.mp3"
const HDR = "rgba16float"
const DISTANCE = 8
const FEWEST = 4.2e5 // pixels drawn before enlarging
const MOST = 1.4e6
const TOO_SLOW = 26 // milliseconds for one frame of the trial
const PATIENCE = 7 // seconds in the dark before the light comes on by itself

const sub = (a, b) => a.map((v, i) => v - b[i])
const norm = (a) => a.map((v) => v / Math.hypot(...a))
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
const clamp = (v, low, high) => Math.min(high, Math.max(low, v))
/** Evenly spread numbers from 0 to 1, for moving each frame a fraction of a pixel. */
const halton = (i, base) => {
  let f = 1
  let r = 0
  for (; i > 0; i = Math.floor(i / base)) {
    f /= base
    r += f * (i % base)
  }
  return r
}

/** Draws the room. Knows nothing of the song or the entrance. */
class Picture {
  shots = null
  glow = []
  count = 0
  still = 0
  before = null
  pixels = FEWEST * 1.6

  static async open(device, canvas, blood, [drawCode, postCode, stainCode]) {
    const picture = new Picture()
    Object.assign(picture, { device, canvas, blood })
    picture.context = canvas.getContext("webgpu")
    const format = navigator.gpu.getPreferredCanvasFormat()
    picture.context.configure({ device, format })
    const [draw, post, stain] = [drawCode, postCode, stainCode].map((code) => device.createShaderModule({ code }))
    const pipe = (module, entryPoint, ...formats) =>
      device.createRenderPipelineAsync({
        layout: "auto",
        vertex: { module },
        fragment: { module, entryPoint, targets: formats.map((format) => ({ format })) },
      })
    const passes = {
      draw: pipe(draw, "fs", HDR, "rg16float"),
      merge: pipe(post, "merge", HDR),
      bright: pipe(post, "bright", HDR),
      blurX: pipe(post, "blurx", HDR),
      blurY: pipe(post, "blury", HDR),
      finish: pipe(post, "finish", format),
      dry: device.createComputePipelineAsync({ layout: "auto", compute: { module: stain, entryPoint: "main" } }),
    }
    picture.pipes = Object.fromEntries(await Promise.all(Object.entries(passes).map(async ([name, made]) => [name, await made])))
    const buffer = (size, usage) => device.createBuffer({ size, usage: usage | GPUBufferUsage.COPY_DST })
    picture.view = buffer(208, GPUBufferUsage.UNIFORM)
    picture.dryness = buffer(32, GPUBufferUsage.UNIFORM)
    picture.stains = buffer(512 * 512 * 8, GPUBufferUsage.STORAGE)
    picture.sampler = device.createSampler({ magFilter: "linear", minFilter: "linear" })
    const density = blood.density.createView()
    picture.drawBind = picture.bind("draw", { 0: picture.view, 1: density, 2: picture.sampler, 3: picture.stains })
    picture.dryBind = picture.bind("dry", { 0: picture.dryness, 1: density, 2: picture.sampler, 3: picture.stains })
    return picture
  }

  bind(name, resources) {
    const entries = Object.entries(resources).map(([binding, resource]) => ({
      binding: Number(binding),
      resource: resource instanceof GPUBuffer ? { buffer: resource } : resource,
    }))
    return this.device.createBindGroup({ layout: this.pipes[name].getBindGroupLayout(0), entries })
  }

  clean() { this.device.queue.writeBuffer(this.stains, 0, new Float32Array(512 * 512 * 2)) }

  /** Blood leaves a stain where it touches, and the stain dries. */
  dry(encoder, dt) {
    this.device.queue.writeBuffer(this.dryness, 0, new Float32Array([...this.blood.low, this.blood.cone, ...this.blood.size, dt]))
    const pass = encoder.beginComputePass()
    pass.setPipeline(this.pipes.dry)
    pass.setBindGroup(0, this.dryBind)
    pass.dispatchWorkgroups(64, 64)
    pass.end()
  }

  /** Makes room for the picture. True when it had to start again. */
  #fit(width, height) {
    const sharp = Math.min(devicePixelRatio, Math.sqrt(3.7e6 / (width * height)))
    const full = [Math.round(width * sharp), Math.round(height * sharp)]
    if (this.canvas.width !== full[0] || this.canvas.height !== full[1]) [this.canvas.width, this.canvas.height] = full
    const scale = Math.min(sharp, Math.sqrt(this.pixels / (width * height)))
    const size = [Math.round(width * scale), Math.round(height * scale)]
    if (this.shots && this.shots[0].width === size[0] && this.shots[0].height === size[1]) return false
    this.close()
    const texture = (size, format) =>
      this.device.createTexture({ size, format, usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING })
    this.shots = [HDR, HDR, HDR, "rg16float"].map((format) => texture(size, format))
    this.glow = [4, 4, 16, 16].map((k) => texture(size.map((n) => Math.ceil(n / k)), HDR))
    return true
  }

  draw(encoder, eye, { width, height, dt, frozen, light, flash, clock }) {
    const { blood, pipes, sampler } = this
    const fresh = this.#fit(width, height)
    const { width: w, height: h } = this.shots[0]
    const old = this.before || eye
    this.before = eye
    this.count++
    this.still = frozen && !fresh && old.eye.every((v, i) => Math.abs(v - eye.eye[i]) < 1e-5) ? this.still + 1 : 0
    // Paused and still, frames add up like a long exposure.
    const history = fresh ? 1 : this.still > 1 ? -Math.min(this.still + 8, 400) : 0
    const jitter = [(halton((this.count % 16) + 1, 2) - 0.5) * (2 / w), (halton((this.count % 16) + 1, 3) - 0.5) * (2 / h)]
    this.device.queue.writeBuffer(this.view, 0, new Float32Array([
      ...eye.eye, eye.fov, ...eye.right, w / h, ...eye.up, blood.cone, ...eye.fwd, this.count % 4096,
      ...blood.low, blood.fine, ...blood.size, 0.011,
      ...old.eye, old.fov, ...old.right, jitter[0], ...old.up, jitter[1], ...old.fwd, history,
      frozen ? 0 : dt, blood.coneSpeed, flash, clock, light, blood.ceiling, ...eye.shift,
    ]))
    const pass = (name, targets, bind) => {
      const colorAttachments = targets.map((view) => ({ view, loadOp: "clear", storeOp: "store" }))
      const run = encoder.beginRenderPass({ colorAttachments })
      run.setPipeline(pipes[name])
      run.setBindGroup(0, bind)
      run.draw(3)
      run.end()
    }
    const [raw, a, b, motion] = this.shots.map((t) => t.createView())
    const [next, past] = this.count % 2 ? [a, b] : [b, a]
    const glow = this.glow.map((t) => t.createView())
    const blur = (name, from, to) => pass(name, [to], this.bind(name, { 1: from, 3: sampler }))
    pass("draw", [raw, motion], this.drawBind)
    pass("merge", [next], this.bind("merge", { 0: this.view, 1: raw, 2: past, 3: sampler, 4: motion }))
    blur("bright", next, glow[0])
    blur("blurX", glow[0], glow[1])
    blur("blurY", glow[1], glow[0])
    blur("blurX", glow[0], glow[2])
    blur("blurY", glow[2], glow[3])
    blur("blurX", glow[3], glow[2])
    blur("blurY", glow[2], glow[3])
    const screen = this.context.getCurrentTexture().createView()
    pass("finish", [screen], this.bind("finish", { 0: this.view, 1: next, 3: sampler, 4: motion, 5: glow[0], 6: glow[3] }))
  }

  close() {
    for (const texture of [...(this.shots || []), ...this.glow]) texture.destroy()
    this.shots = null
    this.glow = []
  }
}

/** Where the visitor stands: drag to look around, and a slow sway when nobody does. */
class Camera {
  yaw = 0
  tilt = 0.27
  shake = 0
  #turn = [0, 0]
  #drag = null
  #touched = -1e9

  constructor(canvas, tap) {
    this.canvas = canvas
    canvas.onpointerdown = (e) => {
      if (e.button) return
      this.#drag = { x: e.clientX, y: e.clientY, moved: 0 }
      canvas.setPointerCapture(e.pointerId)
    }
    canvas.onpointermove = (e) => {
      if (!this.#drag) return
      const [dx, dy] = [e.clientX - this.#drag.x, e.clientY - this.#drag.y]
      this.#drag = { x: e.clientX, y: e.clientY, moved: this.#drag.moved + Math.abs(dx) + Math.abs(dy) }
      this.#turn = [-dx * 0.005, dy * 0.003]
      this.yaw += this.#turn[0]
      this.tilt += this.#turn[1]
    }
    canvas.onpointerup = canvas.onpointercancel = (e) => {
      const tapped = this.#drag?.moved < 6 && e.type === "pointerup"
      this.#drag = null
      this.#touched = performance.now()
      if (tapped) tap(this.#under(e))
    }
  }

  move(dt, entering, playing) {
    if (this.#drag) {
      this.#turn = [0, 0]
    } else {
      this.yaw += this.#turn[0]
      this.tilt += this.#turn[1]
      this.#turn = [this.#turn[0] * 0.94, this.#turn[1] * 0.9].map((v) => (Math.abs(v) < 1e-5 ? 0 : v))
      if (playing && performance.now() - this.#touched > 5000) {
        const sway = 0.2 * Math.sin(performance.now() / 9000)
        this.yaw += (sway - Math.atan2(Math.sin(this.yaw), Math.cos(this.yaw))) * (1 - Math.exp(-dt * 0.35))
      }
    }
    // While blood falls the camera stays where its source is out of the picture.
    this.tilt = clamp(this.tilt, 0.06, entering ? 0.42 : 1.3)
  }

  /** The speaker stands to the right of the text, as wide as the page allows. */
  look() {
    const width = this.canvas.clientWidth
    const height = this.canvas.clientHeight
    const scale = parseFloat(getComputedStyle(document.documentElement).fontSize) / 16 // see html in style.css
    const speaker = clamp((width / scale) * 0.47, 480, 800) * scale
    const t = performance.now() / 1000
    const s = this.shake * 0.006
    const eye = [
      Math.sin(this.yaw) * Math.cos(this.tilt) * DISTANCE,
      -Math.cos(this.yaw) * Math.cos(this.tilt) * DISTANCE,
      Math.sin(this.tilt) * DISTANCE + 0.3,
    ]
    const fwd = norm(sub([Math.sin(t * 71) * s, Math.sin(t * 57 + 1) * s, 0.18 + Math.sin(t * 83 + 2) * s], eye))
    const right = norm(cross(fwd, [0, 0, 1]))
    const shift = [(Math.min(width, 1500 * scale) * 0.4) / width, 0.02]
    return { eye, fwd, right, up: cross(right, fwd), fov: (height * 2.24) / (2 * DISTANCE * speaker), shift }
  }

  /** The point of the blood's surface under the pointer. */
  #under(event) {
    const { eye, fwd, right, up, fov, shift } = this.look()
    const box = this.canvas.getBoundingClientRect()
    const x = (((event.clientX - box.left) / box.width) * 2 - 1 - shift[0]) * (box.width / box.height) * fov
    const y = (1 - ((event.clientY - box.top) / box.height) * 2 - shift[1]) * fov
    const ray = fwd.map((f, i) => f + right[i] * x + up[i] * y)
    const t = (-0.05 - eye[2]) / ray[2]
    return t > 0 ? [eye[0] + ray[0] * t, eye[1] + ray[1] * t] : null
  }
}

/** Jets for a kick. Quiet music only ripples, full music throws columns, a break empties the cone. */
function jetsOf(kick, mood, big, wide) {
  const strong = kick.force > 0.8
  const power = kick.all ? 1.12 : 0.42 + 0.62 * mood
  const jets = []
  const start = Math.random() * 7
  const n = kick.all ? 9 : strong ? Math.round(3 + 4 * mood) : mood > 0.75 ? 2 : 0
  const tall = kick.all ? 6 : big ? Math.round(3 * mood) : mood > 0.45 ? 1 : 0
  for (let j = 0; j < n; j++) {
    const a = start + j * 2.39996 + (Math.random() - 0.5) * 0.6
    const r = 0.14 + 0.38 * Math.sqrt((j + 0.3) / n)
    const speed = j < tall ? 4.5 + Math.random() * 1.2 : 2.2 + Math.random() * 1.9
    jets.push([r * Math.cos(a), r * Math.sin(a), speed * power * 1.08, 0.058 + Math.random() * 0.036])
  }
  if (kick.all) jets.push([0, 0, 6.5, 0.17])
  else if (big && mood > 0.35) {
    const a = Math.random() * 7
    const [x, y] = [0.22 * Math.cos(a), 0.22 * Math.sin(a)]
    if (wide && mood > 0.6) {
      for (let j = 0; j < 7; j++) jets.push([x + 0.19 * Math.cos(j * 0.898), y + 0.19 * Math.sin(j * 0.898), (3.9 + Math.random() * 1.2) * power, 0.05])
    } else jets.push([x, y, 6.3 * power, 0.105])
  }
  return jets
}

/** Milliseconds a frame takes with the cone full, which is the most work there is. */
async function trial(device, blood, picture, camera) {
  blood.fill()
  const size = { width: camera.canvas.clientWidth, height: camera.canvas.clientHeight }
  const frames = async (n) => {
    const start = performance.now()
    for (let i = 0; i < n; i++) {
      const encoder = device.createCommandEncoder()
      blood.step(encoder, 1 / 60)
      picture.draw(encoder, camera.look(), { ...size, dt: 1 / 60, frozen: false, light: 0, flash: 0, clock: 0 })
      device.queue.submit([encoder.finish()])
    }
    await device.queue.onSubmittedWorkDone()
    return (performance.now() - start) / n
  }
  picture.pixels = FEWEST
  await frames(1)
  if ((await frames(2)) > TOO_SLOW * 3) return Infinity
  await frames(8) // a resting card needs a moment to speed up
  return frames(10)
}

/**
 * Opens the scene on `canvas`, or answers null when this computer cannot show it well.
 * Someone who asked for less motion gets no shaking or swaying, and hero.blood keeps the room dark
 * and still until they turn on the light.
 * `tell(event, data)` reports `lit`, `length`, `time`, `kick` and `gone`.
 */
export async function open(canvas, tell) {
  const adapter = await navigator.gpu?.requestAdapter({ powerPreference: "high-performance" })
  if (!adapter || adapter.info?.isFallbackAdapter) return null
  // Intel's graphics inside the processor never pass the trial, so nobody waits for it. Its cards (hpg) may.
  if (adapter.info?.vendor === "intel" && !adapter.info.architecture.includes("hpg")) return null
  const { maxStorageBufferBindingSize, maxBufferSize } = adapter.limits
  const calm = matchMedia("(prefers-reduced-motion: reduce)")
  const device = await adapter.requestDevice({ requiredLimits: { maxStorageBufferBindingSize, maxBufferSize } })
  const code = (name) => fetch(new URL(`${name}.wgsl`, import.meta.url)).then((r) => r.text())
  const [sim, ...drawing] = await Promise.all(["sim", "draw", "post", "stain"].map(code))
  const blood = new Blood(device, sim)
  const [picture] = await Promise.all([Picture.open(device, canvas, blood, drawing), blood.ready])
  const camera = new Camera(canvas, (at) => {
    if (at && !entrance && Math.hypot(...at) < 0.72) blood.hit(0.35, [[...at, 5.4, 0.11]])
  })
  const cost = await trial(device, blood, picture, camera)
  if (cost > TOO_SLOW) {
    console.info(`A frame takes ${Math.round(cost)} ms here, so this is the film.`)
    device.destroy()
    return null
  }
  picture.pixels = FEWEST * 1.6
  picture.clean()

  const sound = new Sound()
  let entrance = new Entrance(blood, sound)
  {
    // Takes away the blood of the trial, also for someone who starts out paused.
    const encoder = device.createCommandEncoder()
    blood.step(encoder, 1 / 60)
    device.queue.submit([encoder.finish()])
  }
  let song = null // { buffer, kicks, mood }
  let lit = false
  let waited = 0
  let running = true
  let muted = true
  let seen = true
  let closed = false
  let [light, flash, clock, beats, rippled] = [0, 0, 0, 0, 0]
  let [last, fps, checked, slow] = [0, 60, 0, 0]

  // --- the song's own clock: the sound card's when it can be heard, the computer's when it cannot ---
  let started = false
  let heard = false
  let at = 0
  let since = 0
  let next = 0
  const ticks = () => (heard ? sound.time : performance.now() / 1000)
  const time = () => (started && running ? at + ticks() - since : at)
  const begin = (from) => {
    at = from % song.buffer.duration
    started = true
    heard = sound.running
    since = ticks()
    next = song.kicks.findIndex((kick) => kick.time >= at)
    if (heard && running) sound.start(song.buffer, at)
  }
  const load = async () => {
    const buffer = await sound.song(SONG)
    song = { buffer, ...(await listen(buffer)) }
    tell("length", buffer.duration)
  }
  load().catch((error) => console.error("The song did not load:", error))

  const turnOn = () => {
    if (lit) return
    lit = true
    tell("lit", "")
  }
  const close = () => {
    if (closed) return
    closed = true
    watcher.disconnect()
    sound.close()
    picture.close()
    device.destroy()
    tell("gone", "")
  }
  const watcher = new IntersectionObserver(([entry]) => (seen = entry.isIntersecting))
  watcher.observe(canvas)
  device.lost.then(close)

  function kick(hit, mood) {
    const strong = hit.force > 0.8
    const big = strong && ++beats % 4 === 1
    if (strong) {
      flash = Math.max(flash, hit.all ? 2.2 : hit.force * (big ? 1 : 0.45) * (0.4 + 0.7 * mood))
      camera.shake = Math.max(camera.shake, hit.all ? 2.6 : (big ? 1 : 0.3) * mood)
    }
    blood.hit(hit.force * (0.5 + 0.6 * mood) * (hit.all ? 1.5 : 1), jetsOf(hit, mood, big, beats % 8 === 1))
    tell("kick", hit.force)
  }

  function follow() {
    const now = time() % song.buffer.duration
    const mood = song.mood[Math.floor(now * 10)] ?? 0.6
    if (next < 0 || (now < 1 && song.kicks[next - 1]?.time > now + 1)) next = song.kicks.length ? 0 : Infinity
    while (next < song.kicks.length && song.kicks[next].time <= now + 0.02) {
      if (now - song.kicks[next].time < 0.15) kick(song.kicks[next], mood)
      next++
    }
    tell("time", now)
    // Between kicks the surface shivers with the voices and the bass.
    const loud = performance.now() - rippled > 90 ? sound.loudness() : 0
    if (loud > 0.25) {
      rippled = performance.now()
      const a = Math.random() * 7
      const r = 0.5 * Math.sqrt(Math.random())
      blood.hits.push({ age: 0, force: 0.1 * loud, jets: [0, 1, 2].map((k) => [r * Math.cos(a + k * 2.1), r * Math.sin(a + k * 2.1), 0.55 + loud * 1.1, 0.1]) })
      blood.hits.length = Math.min(blood.hits.length, 6)
    }
  }

  function enter(dt) {
    if (!lit) {
      waited += dt
      if (waited > PATIENCE) turnOn()
      return
    }
    entrance.step(dt)
    light = entrance.light
    camera.shake = Math.max(camera.shake, entrance.shake)
    if (!entrance.done) return
    entrance = null
    light = 1
    flash = 1.4
    camera.shake = 1.6
  }

  /** Draws fewer pixels when it falls behind, more when there is room, and gives up if that is not enough. */
  function pace(now) {
    if (now - checked < 700 || picture.still) return
    if (now - checked > 1500) fps = 60 // back from another tab
    checked = now
    if (fps < 55 && picture.pixels > FEWEST) picture.pixels = Math.max(FEWEST, picture.pixels * 0.82)
    else if (fps > 72 && blood.full && picture.pixels < MOST) picture.pixels *= 1.08
    slow = fps < 24 && picture.pixels <= FEWEST ? slow + 1 : 0
    if (slow > 4) close()
  }

  function frame(now) {
    if (closed) return
    requestAnimationFrame(frame)
    const dt = Math.min(1 / 28, (now - last) / 1000)
    if (last) fps += (1000 / Math.max(1, now - last) - fps) * 0.09
    last = now
    if (running) {
      clock += dt
      flash *= Math.exp(-dt * 9)
      camera.shake *= Math.exp(-dt * 7)
      if (entrance) enter(dt)
      else if (started) follow()
      else if (song) begin(at)
    }
    if (!running || calm.matches) camera.shake = 0
    if (!seen || (!running && picture.still > 400)) {
      if (!seen) checked = now
      camera.move(dt, false, false)
      if (!seen || camera.look().eye.every((v, i) => Math.abs(v - picture.before.eye[i]) < 1e-5)) return
    }
    camera.move(dt, Boolean(entrance), running && started && !calm.matches)
    pace(now)
    if (closed) return
    const encoder = device.createCommandEncoder()
    if (running) {
      blood.step(encoder, dt)
      picture.dry(encoder, dt)
    }
    const size = { width: canvas.clientWidth, height: canvas.clientHeight }
    picture.draw(encoder, camera.look(), { ...size, dt, frozen: !running, light, flash, clock })
    device.queue.submit([encoder.finish()])
  }
  requestAnimationFrame(frame)

  return {
    close,
    async play() {
      if (running) return
      running = true
      if (started) begin(at)
      if (muted) return
      await sound.hold(false)
      if (started && running && !heard) begin(time())
    },
    pause() {
      if (!running) return
      at = started ? time() % song.buffer.duration : at
      running = false
      sound.stop()
      sound.hold(true)
    },
    /** Moving through the song skips what is left of the entrance. */
    seek(to) {
      if (entrance) {
        sound.humming(false)
        turnOn()
        entrance = null
        blood.fill()
        light = 1
      }
      at = to
      if (song && running) begin(to)
    },
    async mute(on) {
      muted = on
      if (!on) {
        await sound.open()
        if (!running) sound.hold(true)
        else if (started && !heard) begin(time())
      }
      sound.mute(muted)
    },
    async light() {
      await Promise.race([Promise.allSettled([sound.open(), sound.ready]), new Promise((done) => setTimeout(done, 1500))])
      turnOn()
    },
  }
}

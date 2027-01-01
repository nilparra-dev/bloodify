// Runs the real live scene by a clock of its own, for record.py: public/live/scene.js from the moment
// someone turns on the light to the end of the song. Nothing here decides what happens in the room.
// It only hands out the time, listens to what the scene wants to play, and takes the picture of each frame.

const FPS = 60
let now = 0
let waiting = []
let seed = 7
performance.now = () => now * 1000
window.requestAnimationFrame = (run) => waiting.push(run)
Math.random = () => {
  seed = (seed + 0x6d2b79f5) | 0
  let t = Math.imul(seed ^ (seed >>> 15), 1 | seed)
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296
}

const SAMPLE_RATE = 48000
const said = [] // every order the scene gave to its sound, with its time
const told = [] // and everything it reported
let loudness = []
let songAt = Infinity

/** What the analyser of a browser would have heard, thirty times a second. */
async function hear(buffer) {
  const audio = new OfflineAudioContext(2, buffer.length, SAMPLE_RATE)
  const ear = new AnalyserNode(audio, { fftSize: 1024, smoothingTimeConstant: 0.55 })
  const source = new AudioBufferSourceNode(audio, { buffer })
  source.connect(ear).connect(audio.destination)
  source.start()
  const bins = new Uint8Array(512)
  const loud = []
  for (let k = 1; k < buffer.duration * 30; k++) {
    audio.suspend(k / 30).then(() => {
      ear.getByteFrequencyData(bins)
      loud[k] = bins.subarray(4, 60).reduce((a, v) => a + v, 0) / 255 / 56
      audio.resume()
    })
  }
  await audio.startRendering()
  return loud
}

/** Stands in for sound.js while the scene runs: always heard, and written down. */
window.Notes = class {
  ready = Promise.resolve()
  running = true
  get time() { return now }
  async song(path) {
    const data = await (await fetch(path.split("/").pop())).arrayBuffer()
    const buffer = await new OfflineAudioContext(1, 1, SAMPLE_RATE).decodeAudioData(data)
    loudness = await hear(buffer)
    return buffer
  }
  async open() {}
  async hold() {}
  mute() {}
  close() {}
  stop() {}
  start(song, at) { songAt = now - at; said.push([now, "start", at]) }
  loudness() { return loudness[Math.floor((now - songAt) * 30)] || 0 }
  play(name, options) { said.push([now, "play", name, options]) }
  humming(on) { said.push([now, "humming", on]) }
  drop(...drop) { said.push([now, "drop", ...drop]) }
}

/** Plays the orders again into a file, with the real sound.js. */
async function mix(seconds) {
  const audio = new OfflineAudioContext(2, Math.ceil(seconds * SAMPLE_RATE), SAMPLE_RATE)
  window.offline = audio
  const { Sound } = await import("/sound-offline.js")
  const sound = new Sound()
  await sound.ready
  const song = await sound.song("../media/song.mp3")
  await sound.open()
  const moments = Map.groupBy(said, ([at]) => Math.max(128, Math.round((at * SAMPLE_RATE) / 128) * 128) / SAMPLE_RATE)
  for (const [at, orders] of moments) {
    audio.suspend(at).then(() => {
      for (const [, order, ...rest] of orders) order === "start" ? sound.start(song, rest[0]) : sound[order](...rest)
      audio.resume()
    })
  }
  const done = await audio.startRendering()
  const out = new Float32Array(done.length * 2)
  for (let c = 0; c < 2; c++) done.getChannelData(c).forEach((v, i) => (out[i * 2 + c] = v))
  await fetch("/sound", { method: "POST", body: out })
}

let take = null // the picture of the frame just drawn
/** Called by the scene in place of its last lines: draws the frame many times over and keeps it. */
window.shoot = (picture, device, encoder, eye, options) => {
  device.queue.submit([encoder.finish()])
  const before = picture.before || eye
  for (let i = 0; i < window.shot.samples; i++) {
    picture.before = before
    const pass = device.createCommandEncoder()
    picture.draw(pass, eye, { ...options, history: i ? -i : 1 })
    if (i === window.shot.samples - 1) {
      const { width, height } = picture.canvas
      const bytesPerRow = Math.ceil((width * 4) / 256) * 256
      const buffer = device.createBuffer({ size: bytesPerRow * height, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ })
      pass.copyTextureToBuffer({ texture: picture.context.getCurrentTexture() }, { buffer, bytesPerRow }, [width, height])
      take = buffer
    }
    device.queue.submit([pass.finish()])
  }
}

window.record = async (shot, seconds) => {
  window.shot = shot
  const canvas = document.body.appendChild(Object.assign(document.createElement("canvas"), { style: `display:block;width:${shot.width}px;height:${shot.height}px` }))
  const { open } = await import("/scene.js")
  const scene = await open(canvas, (event, data) => { if (event !== "time") told.push([now, event, data]) })
  while (!told.some(([, event]) => event === "length")) await new Promise((done) => setTimeout(done, 50)) // the song is read
  now = 0
  said.length = 0
  await scene.light()
  const length = told.find(([, event]) => event === "length")[2]
  const started = Date.now()
  let sent = Promise.resolve()
  let frames = 0
  while (now < seconds && now < songAt + length) {
    now = ++frames / FPS
    const due = waiting
    waiting = []
    for (const run of due) run(now * 1000)
    const buffer = take
    await buffer.mapAsync(GPUMapMode.READ)
    await sent
    sent = fetch("/frame", { method: "POST", body: buffer.getMappedRange().slice(0) }).then(() => buffer.destroy())
    if (frames % 600 === 0) console.log(`${frames / FPS} s filmed, ${(frames / ((Date.now() - started) / 1000)).toFixed(1)} frames a second`)
  }
  await sent
  await mix(frames / FPS)
  const kicks = told.filter(([at, event]) => event === "kick" && at >= songAt).map(([at, , force]) => [+(at - songAt).toFixed(2), +force.toFixed(2)])
  return { start: +songAt.toFixed(4), length, frames, kicks }
}
window.ready = true

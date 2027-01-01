// Everything that is heard: the song, and the sounds of the entrance in a bare concrete room.

const NAMES = ["switch", "neon", "hum", "drip1", "drip2", "drip3", "splat1", "splat2", "splat3", "splat4", "splat5", "splat6", "burst", "pour"]
const SAMPLE_RATE = 48000

async function decode(path) {
  const answer = await fetch(new URL(path, import.meta.url))
  if (!answer.ok) throw new Error(`${path}: ${answer.status}`)
  return new OfflineAudioContext(1, 1, SAMPLE_RATE).decodeAudioData(await answer.arrayBuffer())
}

/** Early slaps off the walls, then a dark tail of about a second and a half. */
function concrete(audio) {
  const echo = audio.createBuffer(2, Math.floor(audio.sampleRate * 1.9), audio.sampleRate)
  for (let c = 0; c < 2; c++) {
    const out = echo.getChannelData(c)
    let low = 0
    for (let i = 0; i < out.length; i++) {
      const t = i / audio.sampleRate
      low += (Math.random() * 2 - 1 - low) * (0.55 * Math.exp(-t * 2.2) + 0.06)
      out[i] = t < 0.012 ? 0 : low * Math.exp(-t * 4.1)
    }
    for (const [t, gain] of [[0.013, 0.8], [0.021, -0.6], [0.034, 0.5], [0.047, -0.35]]) {
      out[Math.floor((t + c * 0.0017) * audio.sampleRate)] += gain
    }
  }
  return echo
}

export class Sound {
  #clips = {}
  #audio = null // browsers allow no sound before a click, so this waits for one
  #song = null
  #hum = null

  constructor() {
    this.ready = Promise.all(NAMES.map(async (name) => (this.#clips[name] = await decode(`sounds/${name}.mp3`))))
    this.ready.catch(() => {}) // without the clips the entrance is silent
  }

  song(path) { return decode(path) }

  get running() { return this.#audio?.state === "running" }
  get time() { return this.#audio.currentTime }

  /** Call from a click. */
  async open() {
    if (!this.#audio) {
      this.#audio = new AudioContext({ sampleRate: SAMPLE_RATE })
      this.master = new GainNode(this.#audio)
      this.master.connect(this.#audio.destination)
      this.room = new ConvolverNode(this.#audio, { buffer: concrete(this.#audio) })
      this.room.connect(new GainNode(this.#audio, { gain: 0.42 })).connect(this.master)
      this.ear = new AnalyserNode(this.#audio, { fftSize: 1024, smoothingTimeConstant: 0.55 })
      this.bins = new Uint8Array(512)
    }
    await this.#audio.resume()
  }

  async hold(on) { await (on ? this.#audio?.suspend() : this.#audio?.resume()) }
  mute(on) { this.master?.gain.setTargetAtTime(on ? 0 : 1, this.#audio.currentTime, 0.02) }
  close() { this.#audio?.close() }

  start(song, at) {
    this.stop()
    this.#song = new AudioBufferSourceNode(this.#audio, { buffer: song, loop: true })
    this.#song.connect(this.master)
    this.#song.connect(this.ear)
    this.#song.start(0, at)
  }

  stop() {
    this.#song?.stop()
    this.#song = null
  }

  /** How loud the voices and the bass are right now, from 0 to 1. */
  loudness() {
    if (!this.running || !this.#song) return 0
    this.ear.getByteFrequencyData(this.bins)
    return this.bins.subarray(4, 60).reduce((a, v) => a + v, 0) / 255 / 56
  }

  play(name, { gain = 1, rate = 1, pan = 0, loop = false, wet = 1 } = {}) {
    if (!this.running || !this.#clips[name]) return null
    const source = new AudioBufferSourceNode(this.#audio, { buffer: this.#clips[name], playbackRate: rate, loop })
    const level = new GainNode(this.#audio, { gain })
    const side = new StereoPannerNode(this.#audio, { pan })
    source.connect(level).connect(side)
    side.connect(this.master)
    side.connect(new GainNode(this.#audio, { gain: wet })).connect(this.room)
    source.start()
    return { source, level }
  }

  /** The tube humming, until `humming(false)`. */
  humming(on) {
    if (on) {
      this.#hum = this.play("hum", { gain: 0, loop: true, wet: 0.3 })
      this.#hum?.level.gain.linearRampToValueAtTime(0.05, this.time + 1.2)
    } else if (this.#hum) {
      this.#hum.level.gain.linearRampToValueAtTime(0, this.time + 0.5)
      this.#hum.source.stop(this.time + 0.6)
      this.#hum = null
    }
  }

  /** A drop landing: its splash, lower the bigger it is, and the paper cone answering like a drum. */
  drop(radius, x, dry) {
    if (!this.running) return
    const small = dry && radius < 0.055
    const name = small ? `drip${1 + Math.floor(Math.random() * 3)}` : `splat${1 + Math.floor(Math.random() * 6)}`
    this.play(name, {
      gain: Math.min(1, 0.35 + radius * 6.5),
      rate: (small ? 0.92 : 1.18) - radius * 3.6 + Math.random() * 0.08,
      pan: Math.max(-1, Math.min(1, x * 1.2)),
    })
    const t = this.time
    const cone = new OscillatorNode(this.#audio, { frequency: 118 - radius * 420 })
    const level = new GainNode(this.#audio, { gain: 0 })
    level.gain.setValueAtTime(0, t)
    level.gain.linearRampToValueAtTime(Math.min(0.5, radius * 4), t + 0.004)
    level.gain.exponentialRampToValueAtTime(0.0008, t + 0.16 + radius)
    cone.frequency.exponentialRampToValueAtTime(48, t + 0.14)
    cone.connect(level).connect(this.master)
    level.connect(this.room)
    cone.start(t)
    cone.stop(t + 0.5)
  }
}

// Listens to the song before it plays, so the blood knows what is coming.

const RATE = 11025

/** Passes a song through filters and gives back its samples. */
async function filtered(song, filters) {
  const ctx = new OfflineAudioContext(1, Math.ceil(song.duration * RATE), RATE)
  const source = new AudioBufferSourceNode(ctx, { buffer: song })
  filters
    .reduce((from, options) => from.connect(new BiquadFilterNode(ctx, options)), source)
    .connect(ctx.destination)
  source.start()
  return (await ctx.startRendering()).getChannelData(0)
}

/** Kicks: jumps of the lowest notes well above what surrounds them. */
function findKicks(low) {
  const hop = 110
  const n = Math.floor(low.length / hop)
  const level = new Float32Array(n)
  const jump = new Float32Array(n)
  for (let i = 0; i < n; i++) {
    let sum = 0
    for (let k = 0; k < hop; k++) sum += low[i * hop + k] ** 2
    level[i] = Math.sqrt(sum / hop)
  }
  const top = [...level].sort((a, b) => a - b)[Math.floor(n * 0.98)] || 1
  for (let i = 3; i < n; i++) {
    jump[i] = Math.max(0, Math.log(level[i] / top + 0.06) - Math.log(Math.min(level[i - 2], level[i - 3]) / top + 0.06))
  }
  const kicks = []
  for (let i = 12; i < n - 12; i++) {
    const around = jump.subarray(i - 12, i + 13)
    const mean = around.reduce((a, v) => a + v / 25, 0)
    if (jump[i] < Math.max(...around) || jump[i] < 0.35 || jump[i] < mean * 2.2) continue
    const loud = Math.max(...level.subarray(i, i + 9)) / top
    const time = (i * hop) / RATE
    if (loud > 0.3 && !(time - kicks.at(-1)?.time <= 0.2)) {
      kicks.push({ time, force: Math.min(1.1, 0.35 + loud * 0.65), all: false })
    }
  }
  return kicks
}

/** How full the music sounds every tenth of a second, from its quiet parts (0) to its loudest (1). */
function findMood(high, seconds) {
  const n = Math.floor(seconds * 10)
  const raw = Array.from({ length: n }, (_, i) => {
    const part = high.subarray(Math.floor((i * RATE) / 10), Math.floor(((i + 1) * RATE) / 10))
    return 10 * Math.log10(part.reduce((a, v) => a + v * v, 0) / part.length + 1e-7)
  })
  const smooth = raw.map((_, i) => {
    let sum = 0
    let weight = 0
    for (let k = -11; k <= 11; k++) {
      if (raw[i + k] === undefined) continue
      const w = 1 - Math.abs(k) / 12
      sum += raw[i + k] * w
      weight += w
    }
    return sum / weight
  })
  const sorted = [...smooth].sort((a, b) => a - b)
  const quiet = sorted[Math.floor(n * 0.08)]
  const full = sorted[Math.floor(n * 0.92)]
  return smooth.map((v) => Math.min(1, Math.max(0, (v - quiet) / Math.max(3, full - quiet))))
}

/** Marks the first kick after the music opens up. That one is thrown with everything. */
function markBreaks(kicks, mood) {
  const mean = (from, to) => mood.slice(from, to).reduce((a, v) => a + v, 0) / (to - from)
  let last = -Infinity
  for (let i = 25; i < mood.length - 25; i++) {
    if (mean(i + 5, i + 25) - mean(i - 25, i - 5) <= 0.32 || i / 10 - last <= 6) continue
    last = i / 10
    const kick = kicks.find((k) => k.time >= last - 0.15)
    if (kick) kick.all = true
  }
}

export async function listen(song) {
  const [low, high] = await Promise.all([
    filtered(song, [
      { type: "lowpass", frequency: 130, Q: 0.7 },
      { type: "highpass", frequency: 35 },
    ]),
    filtered(song, [{ type: "highpass", frequency: 160 }]),
  ])
  const kicks = findKicks(low)
  const mood = findMood(high, song.duration)
  markBreaks(kicks, mood)
  return { kicks, mood }
}

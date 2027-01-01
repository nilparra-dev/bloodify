// How it begins: a clean speaker in the dark, a failing red tube, and blood that falls until it is full.

const CLICK = 0.45
const LAMP = 1.0
const FIRST = 4.9 // the first drop
const POUR = FIRST + 4.66
const FALL = 0.49 // from out of the picture to the cone

// Seconds at which the recording of the tube lights (1) and goes out (0). The light does the same.
const HITS = [0.11, 0.33, 0.68, 1.11, 1.37, 2.05, 2.33]
const LIT = 2.63
const FLICKER = [...HITS.flatMap((t, i) => [[t, 1], [t + 0.075 + (i % 3) * 0.03, 0]]), [LIT, 1]]

const DROPS = [[0, 0.036], [1.25, 0.048], [2.15, 0.06], [2.85, 0.074], [3.35, 0.086], [3.72, 0.096], [4.02, 0.104], [4.27, 0.112], [4.5, 0.118]]

const wobble = (a, b, c) =>
  Math.sin(a * 1.7 + b * 2.3 + c) * 0.5 + Math.sin(a * 3.1 - b * 1.3 + c * 2.1) * 0.3 + Math.sin(b * 4.7 + a * 0.7 + c * 0.6) * 0.2

export class Entrance {
  light = 0
  shake = 0
  done = false
  #t = 0
  #drop = 0
  #splashed = 0
  #rest = 0
  #poured = 0 // the blood's clock when the stream last grew
  #landings = []
  #told = new Set()
  #end = Infinity

  constructor(blood, sound) {
    this.blood = blood
    this.sound = sound
    blood.empty()
  }

  #once(name, when, run) {
    if (!when || this.#told.has(name)) return
    this.#told.add(name)
    run()
  }

  step(dt) {
    const { blood, sound } = this
    const t = (this.#t += dt)
    this.shake = 0
    this.#once("click", t > CLICK, () => sound.play("switch", { gain: 0.8 }))
    this.#once("neon", t > LAMP, () => sound.play("neon", { gain: 0.7, wet: 0.8 }))
    this.#once("hum", t > LAMP + LIT + 0.1, () => sound.humming(true))
    this.#flicker(t - LAMP, dt)
    this.#fall(t)
    this.#land(t)
    this.#once("full", blood.full, () => (this.#end = t + 1.3))
    if (t > this.#end) {
      this.done = true
      blood.lower()
      sound.humming(false)
      sound.play("burst", { gain: 1, rate: 0.8 })
      blood.hit(0.8, [[0.6, 5.9], [2.7, 5.4], [4.6, 5.7]].map(([a, speed]) => [0.26 * Math.cos(a), 0.26 * Math.sin(a), speed, 0.1]))
    }
  }

  #flicker(t, dt) {
    const on = FLICKER.findLast(([at]) => t >= at)?.[1]
    const steady = t - LIT
    if (steady >= 0) this.light = Math.min(1, 0.62 + steady * 0.6) * (1 + 0.03 * Math.sin(t * 90))
    else this.light = on ? 0.5 : this.light * Math.exp(-dt * 16)
  }

  #fall(t) {
    while (this.#drop < DROPS.length && DROPS[this.#drop][0] + FIRST <= t) {
      const i = this.#drop++
      const radius = DROPS[i][1]
      const out = i < 1 ? 0.1 : 0.34 * Math.sqrt(i / DROPS.length)
      const x = out * Math.cos(i * 2.4)
      this.#clot(radius, x, out * Math.sin(i * 2.4))
      this.#landings.push({ at: t + FALL, radius, x, dry: i < 3 })
    }
    if (t <= POUR || this.blood.full) return
    this.#once("pour", t > POUR + 0.34, () => this.sound.play("pour", { gain: 0.55, rate: 0.72 }))
    // It starts as a thread, gushes, and thins out again at the end.
    const left = 1 - this.blood.active / this.blood.count
    const age = t - POUR
    this.#stream(t, Math.min(1, 0.35 + age * 1.1) * Math.min(1, 0.45 + left * 3.2) * (0.86 + 0.22 * Math.sin(age * 6.1)))
    if (t - this.#splashed > 0.21 + Math.random() * 0.2) {
      this.#splashed = t
      this.#landings.push({ at: t + 0.43, radius: 0.035 + Math.random() * 0.03, x: Math.random() - 0.5, poured: true })
    }
  }

  #land(t) {
    this.#landings = this.#landings.filter((drop) => {
      if (t <= drop.at) return true
      this.sound.drop(drop.radius, drop.x, drop.dry)
      if (!drop.poured) {
        this.blood.hit(Math.min(0.9, drop.radius * 8))
        this.shake = drop.radius * 7
      }
      return false
    })
  }

  /** A drop as it falls from something: a lumpy belly, a neck that thins out and a few crumbs behind it. */
  #clot(r, x, y) {
    const { gap, source } = this.blood
    const list = []
    const jig = (k = 0.7) => (Math.random() - 0.5) * gap * k
    const seed = Math.random() * 50
    const lean = (Math.random() - 0.5) * 0.5
    const tail = r * (1.6 + Math.random() * 1.8)
    const z = source - r * 0.4
    for (let a = -r * 1.3; a <= r * 1.3; a += gap) {
      for (let b = -r * 1.3; b <= r * 1.3; b += gap) {
        for (let h = -r * 1.3; h <= tail; h += gap) {
          const neck = Math.max(0.16 + 0.05 * Math.sin(h * 90 + seed), 1 - 1.09 * Math.sqrt(Math.max(0, h) / tail))
          const belly = Math.sqrt(Math.max(0, 1 - (h / r / 1.05) ** 2))
          const reach = r * (h > 0 ? neck : belly) * (1 + 0.16 * wobble(a / r, b / r + h / r, seed))
          if ((a - lean * Math.max(0, h)) ** 2 + b * b < reach * reach) list.push([x + a + jig(), y + b + jig(), z + h * 0.8 + jig()])
        }
      }
    }
    for (let i = Math.floor(Math.random() * 3); i >= 0; i--) {
      const crumb = r * (0.1 + Math.random() * 0.14)
      const at = [x + (Math.random() - 0.5) * r * 1.6, y + (Math.random() - 0.5) * r * 1.6, z + Math.random() * 0.1]
      const spread = (crumb / gap) * 1.4
      for (let k = 0; k < Math.max(1, (crumb / gap) ** 3 * 4); k++) list.push(at.map((v) => v + jig(spread)))
    }
    this.blood.pour(list, 1.6)
  }

  /**
   * The next piece of a stream: three cords that wander, swell, split and join, now thick, now a thread.
   * It grows by the blood's own clock. Poured faster than it falls, it would pile up and burst.
   */
  #stream(t, force) {
    const { gap, source } = this.blood
    const speed = 2.9
    const list = []
    const jig = () => (Math.random() - 0.5) * gap * 0.7
    if (!this.#poured) this.#poured = this.blood.clock
    this.#rest += speed * (this.blood.clock - this.#poured)
    this.#poured = this.blood.clock
    const layers = Math.floor(this.#rest / gap)
    this.#rest -= layers * gap
    for (let i = 0; i < layers; i++) {
      const u = t - ((layers - 1 - i) * gap) / speed
      const thicker = [] // blood born inside other blood would be thrown out by the pressure
      for (let c = 0; c < 3; c++) {
        const swell = 0.62 + 0.55 * (0.5 + 0.5 * wobble(u * 5.1, c * 3, 1)) + 0.28 * Math.sin(u * 23 + c * 2) * Math.sin(u * 7.3 + c)
        const r = 0.074 * [1, 0.62, 0.42][c] * force * swell
        const broken = c > 0 && wobble(u * 6.7, c * 5, 4) < -0.28
        if (broken || r < gap * 0.6) continue
        const far = (0.035 + 0.06 * (0.5 + 0.5 * Math.sin(u * 1.9 + c))) * (c ? 1 : 0.25)
        const turn = u * 2.3 + c * 2.1
        const x = 0.08 * Math.sin(u * 1.1) + far * Math.cos(turn)
        const y = 0.05 * Math.cos(u * 0.9) + far * Math.sin(turn)
        for (let a = -r * 1.4; a <= r * 1.4; a += gap) {
          for (let b = -r * 1.4; b <= r * 1.4; b += gap) {
            const reach = r * (1 + 0.22 * wobble(Math.atan2(b, a) * 1.3, u * 17, c))
            if (a * a + b * b >= reach * reach) continue
            if (thicker.some((cord) => Math.hypot(x + a - cord.x, y + b - cord.y) < cord.r * 1.2 + gap)) continue
            const side = [-Math.sin(turn) * far * 1.5 + jig() * 6, Math.cos(turn) * far * 1.5 + jig() * 6]
            list.push([x + a + jig(), y + b + jig(), source - this.#rest - (layers - 1 - i) * gap + jig(), ...side])
          }
        }
        thicker.push({ x, y, r })
      }
    }
    this.blood.pour(list, speed)
  }
}

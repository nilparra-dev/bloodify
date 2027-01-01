// The fluid: its particles, the grid they move through and the kicks that throw them (sim.wgsl).

const CELL = 0.0245 // of the grid that moves the blood
const FINE = 0.0178 // of the grid that is drawn
const STEPS = 10 // for each sixtieth of a second
const MOST = 16 // steps in one frame, so the blood keeps time down to about 38 frames a second
const STEP = 1 / 60 / STEPS
const LOW = [-1.13, -1.13, -0.44]
const HIGH = [1.13, 1.13, 2.84]
const LID = 1.62 // the grid ends here once all the blood has come down
const RISE = 0.045 // seconds a kick pushes
const GAP = CELL / 1.75 // between particles at rest
const JETS = 14
const STRIDE = 512
const PARTICLE = 20 // floats

const dims = (cell, top) => [0, 1, 2].map((i) => Math.ceil(((i === 2 ? top : HIGH[i]) - LOW[i]) / cell))
const product = (n) => n[0] * n[1] * n[2]

/** Height of the paper cone at a distance from its middle. */
function paper(r) {
  const cone = -0.34 + ((Math.min(Math.max(r, 0.2), 0.78) - 0.2) ** 0.9 / 0.6124) * 0.34
  return r < 0.27 ? Math.max(cone, Math.sqrt(0.1089 - r * r) - 0.46) : cone
}

/** Particles of a cone filled almost to its edge. */
function filled() {
  const points = []
  for (let x = -0.78; x < 0.78; x += GAP) {
    for (let y = -0.78; y < 0.78; y += GAP) {
      for (let z = -0.36; z < -0.03; z += GAP) {
        const r = Math.hypot(x, y)
        if (r < 0.77 && z > paper(r) + 0.4 * CELL) points.push([x + Math.random() * GAP * 0.3, y + Math.random() * GAP * 0.3, z])
      }
    }
  }
  const data = new Float32Array(points.length * PARTICLE)
  points.forEach((p, i) => data.set([...p, 1], i * PARTICLE))
  return data
}

export class Blood {
  gap = GAP
  source = HIGH[2] - 0.16 // where falling blood starts, above anything the camera can see
  low = LOW
  fine = FINE
  cone = 0 // how far the kick has pushed the paper
  coneSpeed = 0
  active = 0
  clock = 0 // seconds the blood has lived, fewer than on the wall when the computer falls behind
  hits = []
  #carry = 0
  #frames = 0
  #tall = false

  get ceiling() { return this.#tall ? HIGH[2] : LID }
  get size() { return this.fineGrid.map((n) => n * FINE) }
  get full() { return this.active >= this.count }

  /** `ready` settles once the graphics card has the programs. */
  constructor(device, code) {
    this.device = device
    this.grid = dims(CELL, HIGH[2])
    this.fineGrid = dims(FINE, HIGH[2])
    this.rest = filled()
    this.count = this.rest.length / PARTICLE
    this.blocks = this.grid.map((n) => (n >> 2) + 1).reduce((a, b) => a * b)
    const { STORAGE, COPY_DST, COPY_SRC, UNIFORM } = GPUBufferUsage
    const buffer = (size, usage = STORAGE) => device.createBuffer({ size, usage: usage | COPY_DST })
    this.particles = buffer(this.rest.byteLength, STORAGE | COPY_SRC)
    this.sorted = buffer(this.rest.byteLength, STORAGE | COPY_SRC)
    this.uniforms = buffer(STRIDE * MOST, UNIFORM)
    this.density = device.createTexture({
      size: this.fineGrid,
      dimension: "3d",
      format: "rgba16float",
      usage: GPUTextureUsage.STORAGE_BINDING | GPUTextureUsage.TEXTURE_BINDING,
    })
    const storage = [this.particles, buffer(product(this.grid) * 16), buffer(product(this.grid) * 16), buffer(product(this.fineGrid) * 16)]
    const extra = [this.sorted, buffer(this.blocks * 4)]
    const visibility = GPUShaderStage.COMPUTE
    const group = device.createBindGroupLayout({
      entries: [
        { binding: 0, visibility, buffer: { type: "uniform", hasDynamicOffset: true } },
        ...[1, 2, 3, 4, 6, 7].map((binding) => ({ binding, visibility, buffer: { type: "storage" } })),
        { binding: 5, visibility, storageTexture: { format: "rgba16float", viewDimension: "3d" } },
      ],
    })
    this.bind = device.createBindGroup({
      layout: group,
      entries: [
        { binding: 0, resource: { buffer: this.uniforms, size: 80 + JETS * 16 + 16 } },
        ...storage.map((buffer, i) => ({ binding: i + 1, resource: { buffer } })),
        { binding: 5, resource: this.density.createView() },
        ...extra.map((buffer, i) => ({ binding: i + 6, resource: { buffer } })),
      ],
    })
    const module = device.createShaderModule({ code })
    const layout = device.createPipelineLayout({ bindGroupLayouts: [group] })
    const names = ["clear", "p2g", "grid", "g2p", "rclear", "splat", "resolve", "sclear", "scount", "sscan", "smove"]
    const pipes = names.map(async (entryPoint) => [entryPoint, await device.createComputePipelineAsync({ layout, compute: { module, entryPoint } })])
    this.ready = Promise.all(pipes).then((pipes) => (this.pipes = Object.fromEntries(pipes)))
  }

  fill() {
    this.device.queue.writeBuffer(this.particles, 0, this.rest)
    this.active = this.count
    this.#tall = false
  }

  empty() {
    this.active = 0
    this.hits.length = 0
    this.#carry = 0
    this.#tall = true
  }

  /** All the blood is down: the tall part of the grid is left out from here on. */
  lower() { this.#tall = false }

  /** Adds particles, each [x, y, z, sideways x, sideways y], falling at `speed`. */
  pour(list, speed) {
    const n = Math.min(list.length, this.count - this.active)
    if (n <= 0) return
    const data = new Float32Array(n * PARTICLE)
    for (let i = 0; i < n; i++) {
      const [x, y, z, sideX = 0, sideY = 0] = list[i]
      data.set([x, y, Math.min(z, HIGH[2] - 0.1), 1, sideX, sideY, -speed, 5.36], i * PARTICLE)
    }
    this.device.queue.writeBuffer(this.particles, this.active * PARTICLE * 4, data)
    this.active += n
  }

  /** Pushes the cone, and the blood over each jet: [x, y, speed, width]. */
  hit(force, jets = []) {
    this.hits.unshift({ age: 0, force, jets })
    this.hits.length = Math.min(this.hits.length, 6)
  }

  #push(hit) {
    const t = hit.age - RISE
    const shape = t < 0 ? 0.5 - 0.5 * Math.cos((Math.PI * hit.age) / RISE) : Math.exp((-t / 0.26) * 4.2) * Math.cos(t * 24)
    return 0.03 * hit.force * shape
  }

  /** Steps always last the same: a slow computer slows the blood down instead of blowing it up. */
  step(encoder, dt) {
    this.#carry = Math.min(this.#carry + dt, STEP * MOST)
    const steps = Math.min(MOST, Math.floor(this.#carry / STEP))
    if (!steps) return
    this.#carry -= steps * STEP
    this.clock += steps * STEP
    const grid = this.#tall ? this.grid : dims(CELL, LID)
    const fine = this.#tall ? this.fineGrid : dims(FINE, LID)
    this.#describe(steps, grid, fine)
    if (this.active && ++this.#frames % 6 === 0) this.#sort(encoder)

    const pass = encoder.beginComputePass()
    const run = (name, step, ...groups) => {
      if (!groups[0]) return // no blood yet
      pass.setPipeline(this.pipes[name])
      pass.setBindGroup(0, this.bind, [step * STRIDE])
      pass.dispatchWorkgroups(...groups)
    }
    // More groups than one dimension may hold are spread over two.
    const wide = (cells) => {
      const groups = Math.ceil((cells * 4) / 256)
      const rows = Math.ceil(groups / 60000)
      return [Math.ceil(groups / rows), rows]
    }
    const each = Math.ceil(this.active / 128)
    const by4 = (n) => n.map((v) => Math.ceil(v / 4))
    for (let i = 0; i < steps; i++) {
      run("clear", i, ...wide(product(grid)))
      run("p2g", i, each)
      run("grid", i, ...by4(grid))
      run("g2p", i, each)
    }
    run("rclear", 0, ...wide(product(fine)))
    run("splat", 0, each)
    run("resolve", 0, ...by4(fine))
    pass.end()
  }

  #describe(steps, grid, fine) {
    const data = new ArrayBuffer(STRIDE * MOST)
    for (let i = 0; i < steps; i++) {
      for (const hit of this.hits) hit.age += STEP
      const cone = this.hits.reduce((a, hit) => a + this.#push(hit), 0)
      this.coneSpeed = (cone - this.cone) / STEP
      this.cone = cone
      const f = new Float32Array(data, i * STRIDE, 128)
      const n = new Uint32Array(data, i * STRIDE, 128)
      f.set([STEP, cone, this.coneSpeed])
      n.set(grid, 4)
      f.set([...LOW, CELL], 8)
      n.set(fine, 12)
      f[16] = FINE
      n[17] = this.active
      f[18] = (performance.now() / 1000) % 100
      const jets = this.hits
        .filter((hit) => hit.age < RISE)
        .flatMap((hit) => hit.jets.map(([x, y, speed, width]) => [x, y, speed * Math.sin((Math.PI * hit.age) / RISE), width]))
      jets.slice(0, JETS).forEach((jet, k) => f.set(jet, 20 + k * 4))
    }
    this.device.queue.writeBuffer(this.uniforms, 0, data)
  }

  #sort(encoder) {
    const pass = encoder.beginComputePass()
    const each = Math.ceil(this.active / 128)
    for (const [name, groups] of [["sclear", Math.ceil(this.blocks / 256)], ["scount", each], ["sscan", 1], ["smove", each]]) {
      pass.setPipeline(this.pipes[name])
      pass.setBindGroup(0, this.bind, [0])
      pass.dispatchWorkgroups(groups)
    }
    pass.end()
    encoder.copyBufferToBuffer(this.sorted, 0, this.particles, 0, this.rest.byteLength)
  }
}

// The live scene for whoever cannot run it: the same entrance and the same song, filmed by
// film/record.py. It takes the orders of live/scene.js and answers with the same news.

const PIECE = 4 // seconds in each file
const AHEAD = 16 // seconds downloaded before they are needed
const PATIENCE = 7 // seconds in the dark before the light comes on by itself
const TYPE = 'video/mp4; codecs="avc1.64002a,mp4a.40.2"'
const MediaSource = window.ManagedMediaSource || window.MediaSource

/** Feeds a video piece by piece, in the quality that the connection can carry. */
class Stream {
  #video
  #folder
  #pieces
  #quality = navigator.connection?.saveData ? "low" : "high"
  #heads = {}
  #head = null // the quality the buffer expects
  #next = 0
  #ended = false
  #busy = false
  #closed = false

  constructor(video, folder, pieces) {
    this.#video = video
    this.#folder = folder
    this.#pieces = pieces
    this.source = new MediaSource()
    video.disableRemotePlayback = true // Safari asks for this before it lets a page feed a video
    this.source.addEventListener("sourceopen", () => {
      if (this.buffer) return
      this.buffer = this.source.addSourceBuffer(TYPE)
      this.source.duration = this.length = pieces * PIECE
      this.timer = setInterval(() => this.feed(), 250)
      this.feed()
    })
    video.src = URL.createObjectURL(this.source)
    this.jump = () => {
      if (!this.#holds(video.currentTime)) this.#next = Math.floor(video.currentTime / PIECE)
      this.feed()
    }
    video.addEventListener("seeking", this.jump)
  }

  #holds(at) {
    const { buffered } = this.#video
    for (let i = 0; i < buffered.length; i++) if (buffered.start(i) <= at + 0.1 && buffered.end(i) > at + 0.1) return buffered.end(i)
    return 0
  }

  async #get(name) {
    const answer = await fetch(`${this.#folder}/${name}`)
    if (!answer.ok) throw new Error(`${name}: ${answer.status}`)
    return answer.arrayBuffer()
  }

  #do(run) {
    return new Promise((done, failed) => {
      this.buffer.addEventListener("updateend", done, { once: true })
      try { run() } catch (error) { failed(error) }
    })
  }

  async feed() {
    if (this.#busy || this.#closed || this.source.readyState === "closed" || this.#next >= this.#pieces) return
    const at = this.#video.currentTime
    const end = this.#holds(at)
    if (end - at > AHEAD) return
    this.#busy = true
    try {
      const [piece, quality, began] = [this.#next, this.#quality, performance.now()]
      const head = (this.#heads[quality] ??= await this.#get(`${quality}.mp4`))
      const data = await this.#get(`${quality}-${piece}.m4s`)
      const took = (performance.now() - began) / 1000
      if (this.#closed) return
      // Down at once when a piece takes too long, up again when there is plenty of time.
      if (took > PIECE * 0.6) this.#quality = "low"
      else if (took < PIECE * 0.1 && end - at > 8 && !navigator.connection?.saveData) this.#quality = "high"
      if (piece !== this.#next) return // the visitor went somewhere else in the song meanwhile
      if (this.#head !== quality) await this.#do(() => this.buffer.appendBuffer(head))
      this.#head = quality
      await this.#do(() => this.buffer.appendBuffer(data))
      if (piece === this.#next) this.#next++
      if (this.#next === this.#pieces && this.source.readyState === "open") this.source.endOfStream()
      if (at > 30 && this.source.readyState === "open") await this.#do(() => this.buffer.remove(0, at - 20))
    } catch (error) {
      console.warn("A piece of the film did not load:", error)
      await new Promise((done) => setTimeout(done, 1500))
    } finally {
      this.#busy = false
    }
  }

  close() {
    this.#closed = true
    clearInterval(this.timer)
    this.#video.removeEventListener("seeking", this.jump)
    URL.revokeObjectURL(this.#video.src)
  }
}

export class Film {
  #lit = false
  #playing = false
  #waited = 0
  #kick = 0
  #wanted = null // where someone asked to go before the film was there
  #story = null // when the song starts in the film, how long it is, and its kicks
  #stream = null
  #closed = false

  constructor(video, wide, tell) {
    Object.assign(this, { video, wide, tell })
    this.turned = () => this.#load()
    this.again = () => {
      video.currentTime = this.#story.start
      video.play()
    }
    wide.addEventListener("change", this.turned)
    video.addEventListener("ended", this.again)
    this.#load()
    this.timer = setInterval(() => this.#wait(), 250)
    const loop = () => {
      if (this.#closed) return
      this.#report()
      requestAnimationFrame(loop)
    }
    loop()
  }

  async #load() {
    const folder = `/film/${this.wide.matches ? "wide" : "tall"}`
    const at = this.video.currentTime
    const story = await fetch(`${folder}/film.json`).then((answer) => answer.json())
    if (this.#closed) return
    this.#story = story
    this.#stream?.close()
    this.#stream = null
    if (MediaSource?.isTypeSupported(TYPE)) this.#stream = new Stream(this.video, folder, story.pieces)
    else this.video.src = `${folder}/index.m3u8` // an older iPhone plays the list by itself
    if (this.#wanted !== null) this.seek(this.#wanted)
    else if (at) this.video.currentTime = at
    this.tell("length", story.length)
    if (this.#lit && this.#playing) this.#start()
  }

  /** The light comes on by itself for someone who does nothing. */
  #wait() {
    if (this.#lit || !this.#playing || !this.#story || document.hidden) return
    this.#waited += 0.25
    if (this.#waited > PATIENCE) this.light()
  }

  #report() {
    if (!this.#story || !this.#lit || this.video.paused) return
    const at = this.video.currentTime - this.#story.start
    if (at < 0) return
    this.tell("time", at)
    const { kicks } = this.#story
    if (this.#kick && kicks[this.#kick - 1][0] > at + 0.5) this.#kick = 0
    while (this.#kick < kicks.length && kicks[this.#kick][0] <= at) {
      const [time, force] = kicks[this.#kick++]
      if (at - time < 0.15) this.tell("kick", force)
    }
  }

  async #start() {
    try {
      await this.video.play()
    } catch (error) {
      if (error.name !== "NotAllowedError" || this.#closed) return
      // No sound without a touch, and on a phone that saves battery no video either.
      if (this.video.muted) return this.tell("refused", "")
      this.video.muted = true
      this.#start()
    }
  }

  light() {
    if (!this.#lit) this.tell("lit", "")
    this.#lit = true
    if (this.#playing) this.#start()
  }

  play() {
    this.#playing = true
    if (this.#lit) this.#start()
  }

  pause() {
    this.#playing = false
    this.video.pause()
  }

  mute(on) { this.video.muted = on }

  /** Moving through the song skips what is left of the entrance. */
  seek(to) {
    this.#wanted = this.#story ? null : to
    if (!this.#story) return
    const was = this.#lit
    this.#lit = true
    if (!was) this.tell("lit", "")
    this.video.currentTime = this.#story.start + to
    if (this.#playing) this.#start()
  }

  close() {
    this.#closed = true
    clearInterval(this.timer)
    this.wide.removeEventListener("change", this.turned)
    this.video.removeEventListener("ended", this.again)
    this.video.pause()
    this.#stream?.close()
  }
}

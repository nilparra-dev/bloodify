// The one thing blood-web has no command for: a video, and the live scene that takes its place where
// the graphics card can carry it. This hook (see `View.hook` in blood-web) obeys play, pause, mute,
// seek and light from hero.blood and reports the time of every frame shown.
//
// `data-scene` on <html> tells style.css which of the two to show: "trial", "live" or "film".
const roomy = matchMedia("(min-width: 1025px) and (pointer: fine)")
const calm = matchMedia("(prefers-reduced-motion: reduce)")

export default {
  mounted(video, ctx) {
    const page = document.documentElement
    const tell = () => { if (!ctx.scene) ctx.push("time", String(video.currentTime)) }
    const loop = () => {
      if (!video.paused) tell()
      video.requestVideoFrameCallback ? video.requestVideoFrameCallback(loop) : setTimeout(loop, 33)
    }
    video.addEventListener("seeked", tell)
    loop()

    const film = () => {
      ctx.scene = null
      page.dataset.scene = "film"
      ctx.push("film", "")
    }
    const live = async () => {
      page.dataset.scene = "trial"
      const { open } = await import("./live/scene.js")
      ctx.scene = await open(document.getElementById("scene"), (event, data) => {
        if (ctx.gone) return
        if (event === "gone") return film()
        if (event === "dark") page.dataset.scene = "live"
        ctx.push(event, String(data))
      })
      if (ctx.gone) return ctx.scene?.close()
      if (!ctx.scene) return film()
      roomy.addEventListener("change", () => ctx.scene?.close(), { once: true })
    }
    if (navigator.gpu && roomy.matches && !calm.matches) {
      live().catch((error) => {
        console.warn("The live scene did not start, so here is the film:", error)
        film()
      })
    } else film()
  },
  destroyed(video, ctx) {
    ctx.gone = true
    ctx.scene?.close()
  },
  onPort(video, data, ctx) {
    const [order, value] = data.split(" ")
    if (ctx.scene) {
      if (order === "mute") ctx.scene.mute(value === "1")
      else if (order === "seek") ctx.scene.seek(Number(value))
      else ctx.scene[order]?.()
      return
    }
    if (order === "play") video.play().catch((error) => { if (error.name === "NotAllowedError") ctx.push("refused", "") })
    if (order === "pause") video.pause()
    if (order === "mute") video.muted = value === "1"
    if (order === "seek") video.currentTime = Number(value)
  },
}

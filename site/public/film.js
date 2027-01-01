// The one thing blood-web has no command for: a video, and the live scene that takes its place where
// the graphics card can carry it. This hook (see `View.hook` in blood-web) obeys play, pause, mute,
// seek and light from hero.blood, and reports the same from both: `dark`, `lit`, `length`, `time` and `kick`.
//
// `data-scene` on <html> tells style.css which of the two to show: "trial", "live" or "film".
import { Film } from "./film/player.js"

const wide = matchMedia("(min-width: 1025px)")
const mouse = matchMedia("(pointer: fine)")

export default {
  mounted(video, ctx) {
    const page = document.documentElement
    const tell = (event, data) => { if (!ctx.gone) ctx.push(event, String(data)) }

    const film = () => {
      ctx.scene = null
      ctx.film = new Film(video, wide, tell)
      page.dataset.scene = "film"
      tell("film", "")
    }
    const live = async () => {
      page.dataset.scene = "trial"
      const { open } = await import("./live/scene.js")
      ctx.scene = await open(document.getElementById("scene"), (event, data) => {
        if (event === "gone") return ctx.gone || film()
        tell(event, data)
      })
      if (ctx.gone) return ctx.scene?.close()
      if (!ctx.scene) return film()
      page.dataset.scene = "live"
      tell("live", "") // only now, because the answer is an order for the scene
      wide.addEventListener("change", () => ctx.scene?.close(), { once: true })
    }
    if (navigator.gpu && wide.matches && mouse.matches) {
      live().catch((error) => {
        console.warn("The live scene did not start, so here is the film:", error)
        film()
      })
    } else film()
  },
  destroyed(video, ctx) {
    ctx.gone = true
    ctx.scene?.close()
    ctx.film?.close()
  },
  onPort(video, data, ctx) {
    const [order, value] = data.split(" ")
    const shown = ctx.scene || ctx.film
    if (order === "mute") shown?.mute(value === "1")
    else if (order === "seek") shown?.seek(Number(value))
    else shown?.[order]?.()
  },
}

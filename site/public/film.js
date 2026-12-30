// The one thing blood-web has no command for: a video. This hook (see `View.hook` in blood-web)
// obeys play, pause, mute and seek from hero.blood and reports the time of every frame shown.
export default {
  mounted(video, ctx) {
    const tell = () => ctx.push("time", String(video.currentTime))
    const loop = () => {
      if (!video.paused) tell()
      video.requestVideoFrameCallback ? video.requestVideoFrameCallback(loop) : setTimeout(loop, 33)
    }
    video.addEventListener("seeked", tell)
    loop()
    ctx.push("ready", "")
  },
  onPort(video, data, ctx) {
    const [order, value] = data.split(" ")
    if (order === "play") video.play().catch((error) => { if (error.name === "NotAllowedError") ctx.push("refused", "") })
    if (order === "pause") video.pause()
    if (order === "mute") video.muted = value === "1"
    if (order === "seek") video.currentTime = Number(value)
  },
}

# Website

The page for [bloodify.udyat.dev](https://bloodify.udyat.dev), written in Blood with [blood-web](https://github.com/anomalyco/blood-web), the way blood-lang.org is made. Blood draws the HTML when the site is built and runs the interactive parts in the browser as WebAssembly.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File site\build.ps1 -Serve
```

This builds `site\dist` and serves it at <http://localhost:4173>. `dist` is plain files: any static host works. The build needs what the app needs, plus `wasm-ld`, which comes with LLVM. `-Serve` also needs Python 3.

| Path | What it holds |
|---|---|
| `builder/` | The page around the interactive parts, and the program that writes `dist` |
| `app/` | The interactive parts, one file each: `hero`, `chart` and `facts`. `main` lists them |
| `app/motion.blood` | Springs and the tab spotlight, from blood-lang.org |
| `app/demo.blood` | The songs of `packages/music/demo.blood`, with the same names and covers |
| `style.css` | Colours, type and layout. The tokens at the top are those of blood-lang.org |
| `public/` | Files copied as they are: fonts, pictures, the song, the film and `film.js` |
| `public/live/` | The live scene of the first screen, for WebGPU |
| `film/` | The programs that make the film, the bottles and the test tubes |

The only JavaScript of ours is `public/film.js`, the live scene and the player of its film. blood-web has no command for a video or for WebGPU, so `film.js` is a hook that passes play, pause, mute, seek and light to whichever of the two is showing and reports its time.

The numbers on the page are those of [docs/benchmarks.md](../docs/benchmarks.md). When they change, change `app/chart.blood`, the first screen in `app/hero.blood`, the two sections in `builder/main.blood` and the glass in `film/bottles.py`.

## Publishing

`.github/workflows/site.yml` builds the site and publishes it to Cloudflare Workers whenever `site/` changes on `main`. It can also be run by hand from the Actions tab. `wrangler.jsonc` says where it is served, and `headers.txt` holds our response headers.

Its token is in the `site` environment of the repository, which only takes deployments from `main`. It can edit Workers and read R2.

The films come from the private R2 bucket `bloodify-site`, as one file named after its hash. To change them, film the scene again and run `tar -cf film.tar tall wide` in `public/film/`. Name the file after the first eight characters of its SHA-256, upload it to the bucket, and put the new name and hash in the workflow.

## The live scene

The first screen simulates and draws its blood on the visitor's graphics card, with the kicks it hears in `public/media/song.mp3`. Another song needs no other change. That one is by Nil Parra and is not under the MIT licence.

`scene.js` runs it. `blood.js` and `sim.wgsl` move the blood, `entrance.js` lights the tube and pours, `song.js` finds the kicks, `sound.js` plays everything, and `draw.wgsl`, `post.wgsl` and `stain.wgsl` make the picture.

Before showing anything it times a few frames with the speaker full. Above 26 ms a frame, the visitor sees the film. So do phones, windows narrower than 1025 pixels, browsers without WebGPU and Intel graphics inside the processor. It also changes to the film if it falls under 24 frames a second later on. For someone who asks for less motion, the room stays dark and still until they turn on the light.

Chrome on Windows gives a page the graphics card that saves power, so a laptop with two cards shows the film. To see the live scene on one, start Chrome with `--force_high_performance_gpu`.

## The film

Phones and computers that cannot run the live scene see it filmed, at 60 frames a second: the dark room, the light, the blood that falls and the whole song, wide for computers and upright for phones. `film/record.py` runs the scene of `public/live/` by a clock of its own, writes down the sounds it asks for and draws each frame many times over. It says how to run it. After changing the scene or the song, film it again.

The films are about 220 MB, so they are not in the repository. `public/film/player.js` takes the same orders as the live scene. It downloads pieces of four seconds as they are needed, and changes to a smaller picture when the connection is slow.

`film/render.py` draws the bottles and the test tubes with FrameForge, from the shapes in `film/bottles.py`.

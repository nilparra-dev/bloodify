# Website

The page for [bloodify.udyat.dev](https://bloodify.udyat.dev), written in Blood with [blood-web](https://github.com/anomalyco/blood-web), the way blood-lang.org is made. Blood draws the HTML when the site is built and runs the interactive parts in the browser as WebAssembly.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File site\build.ps1 -Serve
```

This builds `site\dist` and serves it at <http://localhost:4173>. `dist` is plain files: any static host works, as long as it answers byte ranges, which the player needs to move through the film. The build needs what the app needs, plus `wasm-ld`, which comes with LLVM. `-Serve` also needs Python 3.

| Path | What it holds |
|---|---|
| `builder/` | The page around the interactive parts, and the program that writes `dist` |
| `app/` | The interactive parts, one file each: `hero`, `chart`, `drop`, `keys` and `facts`. `main` lists them |
| `app/motion.blood`, `app/ink.blood` | Springs, the tab spotlight and the ink water, from blood-lang.org |
| `app/demo.blood` | The demo library of `packages/music/demo.blood`, with the same names and covers |
| `style.css` | Colours, type and layout. The tokens at the top are those of blood-lang.org |
| `public/` | Files copied as they are: fonts, pictures, the film and `film.js` |
| `film/` | The programs that make the film, its song and the two glasses |

`public/film.js` is the only JavaScript of ours. blood-web has no command for a video, so this hook passes play, pause, mute and seek to it and reports its time.

The numbers on the page are those of pull requests 7, 11 and 13, measured with `scripts\compare.ps1` and `scripts\measure.ps1`. When they change, change `app/chart.blood`, the first screen in `app/hero.blood`, the two sections in `builder/main.blood` and the glasses in `film/render.py`.

## The film

The blood is a fluid simulation. `film/score.py` holds the kicks of the song, `film/sim.py` throws the blood with them, `film/music.py` makes the song from the same list, and `film/render.py` draws each frame with FrameForge. Each file says how to run it. If the kicks change, copy them to `KICKS` in `app/hero.blood`, which lights the page with them.

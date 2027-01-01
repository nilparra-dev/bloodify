# Benchmarks

Bloodify 0.1.1 beside other Spotify clients. Bloodify was measured on 1 January 2027 and the others the day before, on the same PC.

## Open, without music

| | Bloodify 0.1.1 | spotifast 0.19.0 | psst (June 2025) | Spotify 1.3.14 |
|---|---|---|---|---|
| Window appears | 42 ms | 144 ms | 489 ms | 697 ms |
| Window has content | 67 ms | 144 ms | 511 ms | 1,676 ms |
| RAM | 52 MB | 86 MB | 193 MB | 783 MB |
| RAM after Windows takes back what is not in use | 4 MB | 8 MB | 50 MB | 25 MB |
| Committed memory | 96 MB | 114 MB | 222 MB | 931 MB |
| Graphics memory | 0 MB | 80 MB | 52 MB | 166 MB |
| Processor, % of one core | 0 | 0.8 | 0.5 | 0.3 |
| Processes | 4 | 4 | 1 | 7 |

- Bloodify gives unused memory back to Windows after ten seconds and then shows about 9 MB. The 52 MB are from four seconds after opening, before that happens, which is the fair number beside the others.
- One step of Windows' processor clock is about 0.3% here, so the four are level when idle.
- The idle processor use and the RAM after Windows takes back what is not in use come from a build of the same day, before the last change to the covers in Home.
- Scrolling Home to the end loads more covers. In the demo it adds about 13 MB of committed memory, and most of it goes back on returning to the top. The others were not measured that way.
- Bloodify 0.1.0 committed 123 MB.

## With music

| | Bloodify 0.1.1 | Spotify 1.3.14 |
|---|---|---|
| First sound after play | 263 ms | 447 ms |
| Pause | 310 ms | 294 ms |
| Processor, window open | 1.1% | 7.5% |
| Processor, minimised | 0.5% | 3.2% |
| Committed memory | 105 MB | 795 MB |
| RAM | 30 MB | 649 MB |

Bloodify had already given memory back when its RAM was read. spotifast and psst were not measured with music.

## Scrolling

Bloodify's demo, processor use while the wheel turns, in % of one core. The other clients were not measured.

| | 1400x900 | 1920x1102 |
|---|---|---|
| Home | 30 | 31 |
| Playlist | 33 | 35 |

## Size

The installer takes 4.5 MB. Installed, Bloodify takes 11.5 MB and Soloist 22.2 MB. Spotify takes 460 MB.

## How it was measured

- Intel Core i5-11400H, 16 GB of RAM, Windows 10, plugged in, 125% scale. The published installer, and the latest version of each client.
- Every client was signed in to the same account. Child processes are included, so Bloodify and spotifast count Soloist.
- `scripts\compare.ps1` with three starts of each of the others, and the median. Bloodify 0.1.1 had one start. `scripts\measure.ps1` with `-Play` once, and with `-Scroll`.
- The programs had been open earlier that day. The first start after turning on the PC is slower.
- Bloodify's demo, over nine starts, showed its window in 32 ms.

One and three starts are few. They keep the requests low, because Bloodify and spotifast share one Spotify request limit. `--demo` sends none.

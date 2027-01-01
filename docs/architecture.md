# Architecture

Bloodify is one desktop program over a few packages. `music` holds the types and the service contracts. The other packages implement or use them, and don't know about each other.

```text
apps/desktop ──► spotify, soloist, storage, design ──► music
      └────────► windows_host ──────────────────────► music
      └────────► ui, ui.app (vendor, from Blood 0.0.26)
```

| Package | Does |
|---|---|
| `music` | Types, contracts, in-memory layers and demo data. No I/O |
| `design` | Tokens, fonts, icons and components |
| `spotify` | Sign-in, library, search and starting a list, over the Web API |
| `soloist` | Playback. Installs Soloist, keeps it running and talks to it over a local WebSocket |
| `storage` | Settings, library cache, covers, request limit and log, all on disk |
| `windows_host` | HTTP, credentials, hashing, processes, zip files, tray, media controls and windows, over Windows APIs |

Each package has a README with its own details.

## Live and demo

Every service has two layers with the same contract: a live one, and one in memory in `music`. `main.blood` picks the set. `--demo` and the tests use the in-memory layers, so the interface runs unchanged without a network, an account or files.

## Requests and answers

The interface never waits. Six services work this way: `Account`, `Catalog`, `Player`, `Settings`, `LibraryCache` and `ArtworkStore`.

1. A feature calls a service from `on` and gets a `RequestId` at once.
2. The live layer does the work on its own threads and queues the answer.
3. The shell calls `poll` on each service, and sends each answer to the page or panel that owns it.

Every request has an owner. Opening a page creates a new owner and leaving it cancels the old one. An answer for an owner that no longer exists is dropped, so a slow answer can't appear on the wrong page.

Soloist also reports changes that nobody asked for, such as a new song. Those have no owner and go to every page and panel. They never complete a request: each `Player` request is answered by exactly one `Command`.

`Http`, `Secrets`, `Hashing`, `Processes`, `Archives` and `Desktop` are the system services that the live layers use. Blood doesn't let other threads call them, so the `spotify` and `soloist` workers queue those calls and `poll` runs them on the interface thread. Unzipping Soloist and checking its signature can therefore hold `poll` for a moment.

### When the shell polls

| Situation | Every |
|---|---|
| A request is waiting for its answer | 16 ms |
| Soloist is starting, downloading or pairing, or a sign-in is open | 50 ms |
| Soloist is ready, or the window is hidden | 1 second |
| Anything else, and the demo with nothing pending | never |

The one-second timer is only a safety net. Background work calls `music.Wake.notify()`, which wakes the window at once, so an idle window uses almost no processor time.

The shell uses `ui.app.Runner` instead of `ui.app.run` because it needs its own timer, a minimum window size and messages from outside the window.

## Failures

Services fail with a `Problem`, never with a status code or a sentence. `text.problem_line` turns it into text, and `current_notice` picks the one banner to show.

Spotify limits requests in two ways, and both answer `429`. `RateLimited` is short. `QuotaExhausted` means the developer app has used up its allowance, which can take hours to come back. During either wait the live `Catalog` answers every request with the time left and sends nothing. A wait of a minute or more, and any quota wait, is saved in the `rate-gate` file, so a restart doesn't spend more requests.

## Asking Spotify for less

- Answers to reads stay in memory for five minutes. Editing the library or signing out clears them.
- Library loads only the open tab. Hearts are checked only for the rows on screen, and each check is remembered until the app closes.
- Home draws its last content from disk and refreshes each section when it is due: recent songs after 30 minutes, top songs and artists after 6 hours, playlists after 24.
- Spotify sometimes sends a song as its music video, with a frame of the video as cover. `spotify` finds the real cover with a search, and the library cache remembers it.

## Playback

Soloist's `play` takes one address, so playing a song alone would stop after it. `Catalog.start_playback` asks the Web API to start the list at that song on the device named Bloodify. If that fails, the player bar plays the song alone.

Soloist is always right about what is playing. The player bar shows a command at once and corrects itself with Soloist's next report. Soloist can report its stream quality but not change it, so the app sends people to the Spotify app for that.

Soloist versions expire 90 days after their build date. During the last 14 days, `soloist` installs a new one when nothing is playing.

## The shell

`apps/desktop/shell` owns the window and everything that is shared: navigation, polling, the title bar, the sidebar, the banner, the tray, the media controls and the log. Each feature is one field in `App`, one arm in `update` and one draw call.

- **Pages** (`home`, `library`, `collection`, `artist`, `search`, `setup`, `settings`) receive `Msg.Page` when they open, close, resize, or get an answer or an image. Playlists, albums and liked songs all use `collection`.
- **Panels** (`player`, `queue`, `palette`, `viewer`, `updates`) live as long as the window.

### Starting

The first frame waits only for the settings and the cached library. Soloist, the session and the tray come after it. `windows_host.prewarm()` loads Windows' font system on another thread before that.

Only one copy runs. A second launch shows the open window, or hands it the command from a taskbar button.

### Hidden and idle

A window in the tray draws nothing and uploads no covers. It keeps polling once a second for playback, tray and media key events. Ten seconds after the start, and when the window is hidden, the app gives unused memory back to Windows.

### What is remembered

Volume, shuffle, repeat and window placement are in `Preferences`. The last song and the last lists played are in the library cache, and signing out deletes them. The saved volume and modes are given to Soloist once, when it is ready. Only then does the app follow Soloist's changes, so its defaults never replace the saved ones.

The saved window position is checked against the monitors that exist. If it is outside all of them, the window opens in the centre of the main one.

## Covers

Only the window can turn pixels into an image, and only the shell touches the window.

1. A feature asks `ArtworkStore` for a cover, by address and size.
2. The store finds it in memory or on disk, or downloads and scales it.
3. The shell uploads the pixels and sends the image id to every feature. Each takes the ones it asked for.
4. When there are too many images, the shell releases the least used ones that are not on screen.

`Artwork.image_for` picks the address. Spotify's API stops at 640 pixels, but the address of an album or playlist cover also leads to a larger copy, which Bloodify asks for when it needs one. If that copy is missing, the store falls back to the smaller ones.

Home holds only the large covers within half a window of showing, and lets go of the others. The shell finds its sections with `Runner.rect_of` and sends `CoversNear` when other covers come near.

Covers are kept at the size they are drawn, because the window has no smaller copies to scale from. Raise `ARTWORK_ROW_POINTS` or `ARTWORK_CARD_POINTS` before drawing one larger.

## Long lists

`collection` reserves a row for every song from the start, so nothing moves while the rest load. It draws only the visible rows and asks for the next songs before the end comes into view. Redrawing a row allocates no memory.

Messages and selection use the song's index, not its row, because a filter or a sort changes the rows. Spotify only knows the original order, so a sorted list is played by sending its songs.

## Updates

Once a day, the live app looks at this repository's releases. It accepts a version only if its manifest is signed with the key built into the app and the installer matches the manifest. The next launch installs it, checks that the new version starts, and goes back to the previous one if it doesn't. [apps/desktop/updates/README.md](../apps/desktop/updates/README.md) has the steps and the files.

## Tests

`scripts\check.cmd` runs the types, the linter and every test. Tests run without a window, a network, a real clock or an account. Each package tests its own rules, and `apps/desktop` tests the interface on the demo library, including that a list of 10,000 songs draws only its visible rows.

Sign-in, real playback, the tray, media keys, the installer and a published update are tried by hand on a real PC.

# Architecture

Bloodify is one desktop program over a small set of packages. `music` holds the domain types and the contracts every other package implements or uses. The other packages depend on it, never on each other.

```text
apps/desktop ──► spotify, soloist, storage, design ──► music
      └────────► windows_host ──────────────────────► music
      └────────► ui, ui.app (Blood, pinned at 0.0.26)
```

| Package | Holds today | May use |
|---|---|---|
| `packages/music` | Types, the twelve service contracts, an in-memory layer for each service, demo data | nothing of ours, `caps: []` |
| `packages/design` | Tokens (palettes, type scale, font registration, spacing, radii, layout and control sizes, focus ring), bundled Inter and OpenMono fonts, outline icons, interface and music components | `music`, `ui` and `ui.app` for drawing and font registration, `caps: []` |
| `packages/spotify` | Live `Account` and `Catalog` layers (`spotify.Live`) over `Http`, `Secrets`, `Hashing` and `Desktop` | `music`, standard Net, Clock and Threads, `caps: [.Net, .Clock, .Scheduler]` |
| `packages/soloist` | Live `Player` layer (`soloist.Player.Live`): Soloist download, install, key setup, process supervision, WebSocket and playback | `music`, standard Fs, Net, Clock, Env and Threads, `caps: [.Clock, .Env, .Fs, .Net, .Scheduler]` |
| `packages/storage` | Live `Settings`, `LibraryCache` and `ArtworkStore` layers (`storage.Live`), account cleanup and bounded diagnostic log | `music`, the `image` package and standard Fs, Clock, Env and Threads, `caps: [.Fs, .Clock, .Env, .Scheduler]` |
| `packages/windows_host` | Live layers for the six system services over Win32, WinHTTP, CNG, Credential Manager and WinRT (`Http.WinHttp`, `Secrets.CredMan`, `Hashing.Cng`, `Processes.Win32`, `Archives.Zip`, `Desktop.Windows`), `NativeSys` for the C symbols, and monitor work-area and window-rectangle helpers for placement. The only package with C sources | `music`, the `zip` package, `NativeSys` and standard Fs and Threads, `caps: [.Fs, .Scheduler]`, `ffi` |
| `apps/desktop` | Entry point, interface text, shell and one folder per feature, including the updater folder | all of the above, `ui`, `ui.app`, `ui.tokens`, `caps: [.Clock, .Env, .Fs, .Net, .Process, .Scheduler, .Stdio]` |

The desktop app starts on the live layers without a flag. `--demo` provides the in-memory layers instead, so the shell and every feature run unchanged in both modes.

### Live layers and capabilities

The desktop root provides the live layers and the host services they need:

```blood
provide {
    ui.WindowHost,
    std.sys.Host,
    std.sys.Threads.Live,
    windows_host.NativeSys,
    windows_host.Http.WinHttp,
    windows_host.Secrets.CredMan,
    windows_host.Hashing.Cng,
    windows_host.Processes.Win32,
    windows_host.Archives.Zip,
    windows_host.Desktop.Windows,
    desktop.updates.Transport.Live,
    spotify.Live,
    soloist.Player.Live,
    storage.Live,
} {
    match desktop.updates.apply_pending_on_startup() {
        .Some(code) => code
        .None => desktop.shell.launch(true)
    }
}
```

Before the demo/live branch, `main` checks `desktop.updates.is_update_probe()`; when true it provides `{ std.sys.Host }`, calls `desktop.updates.mark_healthy()` and returns 0 without opening a window. `--demo` provides `{ ui.WindowHost, std.sys.Host, windows_host.NativeSys, desktop.updates.Transport.Live, music.memory.Demo }` and calls `launch_with_timings(false, timings, started_ns)`; the updater's transport is present so the feature compiles, but demo ticks return early without network or writes. The native helper is only used for monitor lookup when the real window is shown. `std.sys.Host` covers the standard filesystem, environment, stdio, network, clock and process services, and demo mode uses it only to find the bundled fonts; the twelve in-memory layers keep account, catalog, player, settings, cache, artwork and Windows services off the network and out of app data. `std.sys.SystemFs` can stand in for `std.sys.Host` when only the filesystem is needed, as the `windows_host` README shows.

Each workspace manifest declares the smallest `caps` its code needs, and `apps/desktop/package.blood` holds the union in its own `caps` and passes each live package the same set in `Dep { caps: [...] }`. The live packages declare `.Net`, `.Clock` and `.Scheduler` for `spotify`; `.Clock`, `.Env`, `.Fs`, `.Net` and `.Scheduler` for `soloist`; `.Fs`, `.Clock`, `.Env` and `.Scheduler` for `storage`; and `.Fs` and `.Scheduler` for `windows_host`. The desktop root also needs `.Process` for the updater helper and probe process. `windows_host` keeps `test_caps: [.Env, .Net]` for its tests, which also use the environment and loopback HTTP. `apps/desktop` also grants `windows_host` `allow_ffi: true` so the compiler reaches its C sources. `music` and `design` keep `caps: []`.

## Contracts

`packages/music` has no I/O and no host access. Every type and service from the contracts lives there with `///` documentation:

- **Types:** `Uri`, `Artwork`, `Track`, `Album`, `Artist`, `Playlist`, `Page<T>`, `Playback`, `Queue`, `Session`, `PlayerSetup`, `Problem`. Supporting types (`PageCursor`, `PlaybackContext`, `AvailableActions`, `Preferences`, `CachedLibrary`, `SearchResults`, `LibraryPresence`, `ArtworkCacheInfo`, `ArtworkBitmap`, `MediaArtwork`, `AuthenticodeStatus`) are in the same package.
- **Services the interface talks to:** `Account`, `Catalog`, `Player`, `Settings`, `LibraryCache`, `ArtworkStore`.
- **System services:** `Http`, `Secrets`, `Hashing`, `Processes`, `Archives`, `Desktop`.

Product name, version, IDs and URLs live once in `packages/music/product.blood`.

### Requests, answers and ownership

The six interface services are asynchronous without callbacks. A call submits work and returns a `RequestId` at once. The answer is queued inside the service and taken from `poll(max)`. Every request carries an `OwnerId`; a page visit allocates a new owner with `new_owner()` and passes it to each call.

- **Cancellation:** `cancel(owner)` removes everything queued for that owner and tells the live layer to stop the work. `cancel_request(id)` does the same for one request. `Account` and `Catalog` also expose `cancel_request`.
- **Late answers:** an answer carries the `RequestId` (and so the owner) it belongs to. The shell wraps each drained answer in `ServiceAnswer` and routes it by owner: answers for the shell owner reach shell state and the chrome features, answers for the current page owner and ownerless player snapshots reach every routed page through `PageMsg.Answer`, and answers for retired or unknown owners are dropped after completing any tracked request. That drop makes a late answer harmless even if a live layer could not stop it in time. Each feature also keeps the owner it was opened with.
- **Bounded queues:** the in-memory layers queue at most `MEMORY_QUEUE_LIMIT` (256) events and drop the oldest past that. `poll(max)` drains at most `max` events. Live layers are expected to keep the same bound.
- **Ownerless events:** Soloist reports playback, queue and setup changes on its own. `PlayerEvent.Playback`, `.Queue`, `.Setup` and `.Failed` carry no owner and are delivered to the routed pages and the chrome features. `.Command` answers carry the request and its owner.
- **Library check:** `Catalog.library_contains(owner, uris)` takes a batch of URIs and answers one `LibraryPresence { uri, present }` per URI in input order, saying whether a track is in liked songs, an album is saved or an artist is followed. `GET /me/library/contains`.
- **Artwork cache:** `ArtworkStore.cache_info(owner)` answers `ArtworkStoreEvent.CacheInfo` with bytes on disk, entries and the byte limit in force, and `ArtworkStore.clear_cache(owner)` deletes every cached file and answers `Cleared`. Both are tagged requests that obey `cancel(owner)` like `get`. `ARTWORK_DISK_LIMIT_BYTES` is 512 MiB, the default behind `Preferences.cache_limit_mb` = 512.

### Paging

`PageCursor { offset, limit }` asks for a slice, `Page<T> { items, total, next }` carries the answer and the cursor for the next slice. `PageCursor.window(total, fallback_limit, max_limit)` is the one place limits and offsets are clamped. It enforces `MAX_PAGE_SIZE` (10,000) for catalog pages and `SEARCH_PAGE_SIZE` (10) for each kind in a search result, which is Spotify's own search maximum. A zero limit falls back to the service default (`DEFAULT_PAGE_SIZE`, 100).

### Problem mapping

Services fail with `Problem`, never with raw statuses or strings: `Offline`, `RateLimited { retry_after_ms }`, `NotAllowed` (the 403 that means the account is not on the Personal app's allow list), `SessionExpired`, `NotFound`, `Unexpected { detail }`. `Problem.from_http(status, detail, retry_after_ms)` maps 401, 403, 404 and 429; everything else becomes `Unexpected` with the status in its detail. `is_transient()` is true for `Offline` and `RateLimited`. Text for users lives in `apps/desktop/text.blood`, not in the error.

### Playback, session and setup

- `Playback` is a snapshot: status, item, context, `position_ms`, `synced_at_ms`, `speed`, volume, shuffle, repeat, `AvailableActions` and the device name. `position_at(now_ms)` extrapolates from the last sync and its speed and stops when paused or when the sync time is unknown. Soloist stays the truth: the interface may show a command at once and corrects itself from the next `.Playback` event.
- `PlayerEvent` folds Soloist's individual events (`playback_state`, `track_changed`, `position_sync`, `volume_changed`, `options_changed` and so on) into full snapshots. The live layer is responsible for that fold; screens only read `Playback`, `Queue` and `PlayerSetup`.
- Every `Player` request, including `setup`, `playback`, `queue`, install, key, start, retry and every command, is answered by exactly one `PlayerEvent.Command` carrying its request id. The query calls use the command names `Setup`, `PlaybackQuery` and `QueueQuery`. Snapshots (`Playback`, `Queue`, `Setup`) and `Failed` are unsolicited, carry no owner and never complete a tracked request.
- `Queue` holds at most `QUEUE_PREVIOUS_LIMIT` (10) previous and `QUEUE_UPCOMING_LIMIT` (80) upcoming items, which is all Soloist shares.
- `Catalog.start_playback` starts a playlist, an album, Liked Songs, an artist or a given run of songs. It lives in `Catalog` because only the Web API can do it. It fails at once while a rate limit is active, so the player bar can play the song alone through `Player.play`. `Catalog.devices` and `Catalog.move_playback` list the Spotify Connect devices and move the music between them. There are no reorder or remove calls because Soloist has none.
- `Session` is an enum: `NeedsClientId`, `SignedOut`, `SigningIn { url }`, `Active { account_id, display_name }`, `Expired`. `Account.session` and `Account.sign_in` take the saved client ID, so `Account` never has to read `Settings`. The shell keeps the client ID in `Preferences` and passes it in.
- `PlayerSetup` is an enum: `NotInstalled`, `Downloading { received_bytes, total_bytes }`, `NeedsKey`, `NeedsPairing { device_name }`, `Starting`, `Ready`, `BuildExpired`, `Failed { problem }`. `download_progress()` turns the byte counts into `0..=1`.
- `Problem` and `PlayerSetup` are the two places failures become states a person can act on. Every failure has a `PlayerSetup` or `Problem` variant that says what is needed next.
- `Preferences` stores the window placement (`window_x` and `window_y` as the top-left on the virtual desktop, `window_w`, `window_h` and `window_placed`, false until a position is saved). `Preferences.sanitized` clamps the width to 880..=16384 and the height to 560..=16384, and clears `window_placed` when the saved size was out of range or the position lies outside -32768..=32767 on either axis.

### System services

`Http` and `Processes` deliver their results on a `std.sync.Sink<T>` owned by the caller (`HttpEvent`, `ProcessEvent`). Each live layer creates a bounded `Channel` per need, passes `ch.sink()` to the service, and drains the channel from its own background work. Two layers never compete for each other's answers. `Secrets`, `Hashing`, `Archives` and `Desktop`'s actions are synchronous calls meant for background work; `Desktop.poll_events` drains tray, media key and second-instance events. `Hashing.verify_p256_sha256(public_key, message, signature)` verifies an ECDSA P-256 SHA-256 signature over Windows CNG for app updates: `public_key` is a 65-byte uncompressed SEC1 point (`0x04 || X || Y`) and `signature` is the 64-byte raw IEEE P1363 `r || s` form. It answers `.Ok(true)` only for a valid signature, `.Ok(false)` for an invalid signature or wrong lengths, and `.Err` only for a provider failure; the in-memory layer answers `.Ok(false)`. Keys and signatures are never logged. `Desktop.system_prefers_dark()` tells the shell what `ThemeMode.FollowWindows` resolves to. `Desktop.update_media` takes a `MediaState` with title, artist, album, playback and button flags, and optional decoded RGBA8 artwork for the system media controls. `Desktop.set_clipboard` copies plain text to the Windows clipboard and `Desktop.set_start_with_windows` adds or removes the current user's startup entry. `Desktop.verify_authenticode(path)` checks a file's Authenticode signature without launching it and answers `Valid`, `Unsigned` or `Invalid`; a missing file answers `Problem.NotFound`. Official Soloist Windows builds carry a valid signature from Spotify AB (verified 30 December 2026), so `product.SOLOIST_REQUIRES_SIGNATURE` is true and the installer must reject any download whose signature does not verify. `windows_host.monitor_work_areas` reports each monitor's physical frame and work rectangle with its DPI scale, and `windows_host.window_rect` reads a native window's outer rectangle, for the shell's placement and restore logic. `HttpRequest.allow_redirects` defaults to true; setting it false returns a 3xx response unchanged. A cross-origin redirect that still carries a body or a method other than GET or HEAD is refused, and the Soloist download sets `allow_redirects: false` to stay on the allowlisted host.

## Background work to messages

Nothing in `on` or `draw` blocks. Service calls do work off the interface thread in live layers (network, disk, Soloist) and queue their answers. The shell owns the only bridge from those queues back into `on`, in `apps/desktop/shell/background.blood`.

**The choice.** The app uses `ui.app.Runner` directly instead of `ui.app.run`:

- `ui.app.run` owns its `Shell` and only draws its own one window. It offers no way to declare a repeating wake, a minimum window size or a window change callback, and no way to inject a message from outside the event stream.
- `Runner.next` takes our own `shell(state, mut sh)`, `draw` and `update`. The shell declares the window (`WindowSpec` with a minimum of 880 x 560, the theme and motion), `sh.on_change` for size changes, `sh.on_quit` for shutdown, and one repeating timer named `background` whose interval comes from `pump_interval_ms(s)`.
- With `Runner`, answers reach `on` as ordinary messages. Right after a feature reports started requests, the shell sends itself `.Shell(.Pump)` through `cmds.send`. `ui.app` dispatches that message in the same turn, before drawing, so answers already queued (all of demo mode) arrive without a frame of loading state. When a live layer takes longer, `Background.busy()` keeps the 16 ms timer declared and the poll loop wakes for it until the answers arrive and the count reaches zero.
- `Shell.fd` was not used. On Windows `watch_fd` is unsupported, so `ui.app` falls back to surfacing FD wakes by polling every 4 ms for as long as any FD is declared. A real timer that is declared only while work is pending gives the same wake without pretending a fake descriptor is readable.

**The queues.** Each service has its own bounded queue. One pump call drains at most `PUMP_BATCH` (32) events per service, and `Desktop.poll_events(32)` in live mode. If a service fills its batch the pump sends itself another `.Pump` so a flood cannot starve input or block one turn.

### Live pump

In live mode the shell keeps calling `poll` on the six interface services while the app runs, not only while tracked requests are in flight. Several transitions advance only inside `poll`:

- Ownerless Soloist snapshots (`Playback`, `Queue`, `Setup` and `Failed`) arrive without a request.
- Soloist crash restarts and the 14-day update preparation continue in the background after setup has been answered.
- Spotify sign-in completes after `SigningIn { url }` is delivered; the callback and code exchange still need `poll`.
- A `429` gate and queued background work resume when `poll` advances them.

The timer is adaptive. `pump_interval_ms` returns 16 ms while any request is tracked, 250 ms in live mode while the window is hidden to the tray so tray commands, media keys and playback events still arrive without spinning, 50 ms in live mode while the window is visible and the player setup is `Starting`, `NeedsPairing`, `Downloading` or `Ready`, or while the session is `SigningIn`, and `.None` otherwise so an idle or resting visible window sleeps on input. Demo mode never keeps the slow tick and only ticks while tracked requests are outstanding.

The shell also polls `Desktop.poll_events` from the launcher loop after each `Runner.next` turn, so the tray fallback, media keys and `SecondInstance` are handled even while a resting live window has no pump timer. Tray commands normally arrive on a bounded `Channel<DesktopEvent>` owned by the launcher and drained after each turn; when that sink is closed or full they remain in `poll_events`. The live launcher claims the single-instance lock and releases it on exit.

The known limit is that the `music` system services `Http`, `Secrets`, `Hashing`, `Desktop`, `Processes` and `Archives` are not shareable. The `spotify` and `soloist` workers hand calls to them to the UI thread through bounded host queues that `poll` drains. Soloist install may block `poll` briefly while `Archives.extract` or `Desktop.verify_authenticode` runs.

**Owners and lateness.** `Background` records the two startup requests for the shell owner (preferences and cached library; demo mode adds the three player snapshot queries), and each feature reports how many requests it submitted (`Outcome.requests`); the shell adds them to the in-flight table under the owner the feature was given. Only an answer that carries a `RequestId` removes one entry for its owner; ownerless snapshots are forwarded but not counted. Navigating cancels the old owner at every service, removes its entries (`Background.forget`) and allocates a fresh owner before telling the routed pages they were entered. `poll_services` routes each drained answer by owner without knowing which feature asked: shell-owner answers update shell state (sidebar playlists, session, preferences) and go to the chrome features, current page-owner answers and ownerless player snapshots go to the routed features, and retired or unknown owners are completed if tracked and dropped. That drop is what makes a late answer harmless.

A feature never touches `Background` or the services' queues. It calls a service, returns `Outcome.requested(n)`, and the shell does the bookkeeping. Feature messages carry data or simple intents; service answers arrive as `PageMsg.Answer(ServiceAnswer)` on routed pages and `Msg.Service(ServiceAnswer)` on chrome features, and each feature decides which answers are its own. Adding a request and its answer needs no shell edit. Artwork answers are the one large payload: the copy sent to pages and chrome strips the decoded pixels (`feature_copy`), the bitmap moves once into the upload queue or media controls, and `send_chrome`/`send_pages` clone for every receiver except the last, which is moved.

## The desktop app

`apps/desktop` is one package with one application message type:

- `main.blood` handles `--update-probe` before anything else, reads `--demo`, `--timings` and `--debug`, provides either the demo block or the live block above, then calls `shell.launch_with(live, options, started_ns)` when no staged update is being applied.
- `text.blood` holds every user-facing sentence in English. Views read from it. `problem_line(Problem)` is the one mapping from failures to sentences.
- `shell/message.blood` declares `desktop.Msg` (one variant per feature, including `Updates`) and `ShellMsg` (navigation, pump, resize, palette, sidebar playlist selection and scroll, search track play, image upload delivery, retry, preference and session changes from Settings, quit).
- `viewer/` shows one cover large over the window. A page sends `viewer.Msg.Open` with the artwork and the image it already has.
- `player/stage.blood` draws the now playing screen between the title bar and the player bar. `State.lift` follows a drag of the cover and `State.expanded` is where it rests; `enter_route` closes it, so a page never opens behind it.
- `shell/sleep.blood` holds the sleep timer. A timer that was replaced fires with an old number and does nothing.
- `shell/nav.blood` holds `Route` and `Nav`: current route, page owner, and back and forward stacks capped at `MAX_HISTORY` (64). `Route` has `Home`, `Library`, `Search`, `Playlist { uri }`, `Album { uri }`, `LikedSongs`, `Artist { uri }`, `Setup` and `Settings`; playlist, album and liked songs all draw `collection`.
- `shell/diagnostics.blood` turns service answers, setup and session changes and page names into log lines. `observe_answer` queues them, equal lines in a row are counted, and the launcher writes them to `bloodify.log` after each turn in live mode. `--debug` adds successful answers and the console. The last line of a normal run is `app closed`, so the next run can report one that was cut short.
- `shell/app.blood` holds `App`, one field per feature, `App.new()` and `App.new_live()` with the two requests the first frame needs (preferences and cached library), `update` with one arm per feature, `draw` with one call per feature, the notice banner from `current_notice`, and `launch(live)`. Live mode starts the three player snapshot queries after the first frame; demo mode starts all five together. `--timings` prints `args`, `fonts`, `state` and `first-frame` startup steps, slow-frame lines over 33.4 ms, and frame summaries every 120 samples and on exit.
- `updates/` holds the updater chrome feature (`State`, `Msg`, `on`, `take_settled`), the `Transport` service and `Transport.Live` layer, manifest and semver rules, bounded files under `%LOCALAPPDATA%\Bloodify`, and the probe/helper script.
- `shell/background.blood` owns `Background`, `poll_services`, `observe_answer` and answer routing. `shell/notice.blood` holds the offline, expired-session and stopped-player flags and their automatic clearing.
- `shell/sidebar.blood`, `shell/page.blood`, `shell/layout.blood`, `shell/textfit.blood` draw the title bar and sidebar, the shared empty state, the layout arithmetic and single-line text cutting measured with `v.measure_text`.
- `shell/system.blood` holds the system integration models: the tray menu with stable item ids, the media state mapping, desktop event actions, and window placement validation against monitor work areas.

### System integration

The shell keeps the Windows shell in step with playback without letting any feature touch the desktop services.

- **Media controls.** `observe_answer` mirrors every real `PlayerEvent.Playback` snapshot, setup snapshot and player failure. `sync_integration` maps it to `MediaState` (title, artist, album, playing, next/previous flags) and calls `Desktop.update_media` only when the state changes; it calls `clear_media` when the setup is not `Ready`, the player failed, stopped, has no track or is `Idle`, and on quit. When the track has artwork the shell requests it from `ArtworkStore` under the shell owner at 256 px, keeps the latest request id, and fills `MediaArtwork` from the answer when it matches; stale answers are ignored. Media keys map Play/Pause to play or pause from the last real snapshot, Next and Previous to skip commands, and Stop to pause while playing. They are handled from `poll_events` in the pump and the launcher loop.
- **Tray.** The menu is rebuilt from playback and setup state with fixed ids: `now_playing`, `play_pause`, `next`, `previous`, `like`, `shuffle`, `sleep_15`, `sleep_30`, `sleep_60`, `sleep_song`, `sleep_off`, `open` and `quit`; the current song is a disabled label and the toggle label follows the playing state. Menu changes bump a generation and the launcher calls `Desktop.show_tray` again with the same bounded channel. Open and a tray icon click restore and focus the window; Play/Pause and Next send Player commands; Quit saves geometry, shuts the player down, hides the tray and media controls and quits.
- **Taskbar.** The launcher calls `windows_host.show_taskbar` when `taskbar_state` changes: four buttons under the preview and the song as its tooltip. Windows makes a new taskbar button each time the window comes back from the tray, and `wh_taskbar.c` puts the buttons on it again. `set_taskbar_tasks` fills the icon's right-click menu once per launch. A task starts the program with `--command=<id>`; `main` hands the id to the running copy through its hidden window and exits, or opens the app when there is none. The receiver takes only `previous`, `play_pause`, `next` and `like`. All of these arrive as `DesktopEvent.TrayCommand`.
- **Close, tray and window placement.** The window is declared with `ClosePolicy.Ask` and `Shell.on_close`; close hides the window when live, close-to-tray is on and the tray was shown, and quits otherwise. Hidden live windows still tick at 250 ms, and the geometry timer stops while hidden. Outer window coordinates come from `windows_host.window_rect`; width and height are the logical content size from `Runner.window`. A visible window checks its rectangle once a second, sends `GeometryObserved`, and `SaveGeometry` writes `window_x`, `window_y`, `window_w`, `window_h` and `window_placed` after 600 ms of quiet, on hide and on quit. After preferences load, the saved rectangle is validated with `place_window` against the current monitors' physical frames and DPI scales: a position outside every current monitor centers on the primary work area, the size stays at least 880x560 and within the target work area, and the result is applied through `Window.set_logical_size` and `Window.set_panel_origin`. A `Resized` scale change notifies pages and triggers a re-clamp, so moving between display scales or losing a monitor keeps the window usable. The live launcher also applies `start_with_windows` once after preferences load, idempotently matching the settings toggle.
- **Sleep, network and audio.** The launcher compares the wall clock across turns; a jump over 5 seconds re-polls player setup, playback, queue and account session and forces the media state to be published again. Network changes have no direct event in the contracts: the offline banner stays and Retry, or the next successful answer, clears it. Audio output device changes stay with Soloist and Windows; the shell republishes SMTC state after resume and on every playback change.

### Updates and installer

The updater is a chrome feature wired into the shell as `App.updates` and `desktop.Msg.Updates`. It checks the GitHub Releases feed at most once a day in live mode. `launch` sends one `Tick` after the first healthy live turn and also calls `mark_healthy()` once; `declare` adds an hourly `updates` timer in live mode so an idle window still checks when due. `.Pump` sends a `Tick` too, which is how a started request is polled. Each GET runs through `Transport.Live` over `music.Http` on the shell owner and returns `Outcome.requested(1)`. When an answer lands, `take_settled()` reports it and the shell's `.Updates` arm calls `Background.complete` once per settled request, so an update check cannot leave the 16 ms pump timer running. `send_chrome` forwards every shell-owner answer and ownerless player snapshot to the updater, which keeps `playing` from the latest real `Playback` snapshot; `send_image_ready` forwards image ids, which it ignores. Demo mode provides `Transport.Live` but ticks return early without network or file writes.

The updater accepts only a published, non-prerelease release with `update.json` and `update.json.sig`. The manifest must verify with the built-in ECDSA P-256 public key in `updates/public_key.blood`, its `installer_url` must be an HTTPS release download from this repository, and the installer must match the manifest's size and SHA-256. Verified installers are staged atomically under `%LOCALAPPDATA%\Bloodify\updates\staging` with a `pending.json` marker; state, results and backups stay in the same folder. On the next live launch, `apply_pending_on_startup()` checks whether `pending.json` exists, verifies the staged file and starts a detached PowerShell helper, returning `.Some(0)` so the current process exits. The helper waits for the old process, rechecks the staged installer's SHA-256 before running it, saves a rollback copy, runs the installer with `/VERYSILENT /NORESTART /SUPPRESSMSGBOXES /CLOSEAPPLICATIONS`, launches `%LOCALAPPDATA%\Programs\Bloodify\Bloodify.exe --update-probe`, and waits for `healthy.json` carrying the new version rather than for exit code 0. It promotes the installer on success or restores the previous installer or executable on failure, and relaunches the app. `apply-result.json` holds `healthy`, `rolled_back` or `failed`, which the next boot turns into `Phase.Updated`, `RolledBack` or `Failed`.

The installer (`installer\bloodify.iss`, built by `installer\build-installer.ps1`) is a per-user Inno Setup 6 install with no elevation: it places `Bloodify.exe`, `assets\fonts`, `assets\logo\logo.png`, `app.ico`, notices and the readme under `%LOCALAPPDATA%\Programs\Bloodify` and adds Start menu entries. User data stays in `%LOCALAPPDATA%\Bloodify`; uninstalling removes Soloist and caches and keeps settings and update state unless `/REMOVEDATA=1` is passed. The private update signing key stays outside the repository in the owner's secret store and is supplied to the release workflow as the `UPDATE_SIGNING_KEY_PEM` GitHub secret; the workflow builds and optionally signs the installer with the `WINDOWS_CODESIGN_PFX_*` secrets, generates and signs `update.json`, and creates a draft GitHub Release whose uploaded installer asset name matches `installer_url` in the manifest. Drafts and prereleases are never offered to the updater. See `apps/desktop/updates/README.md`, `installer/README.md` and [docs/releasing.md](releasing.md).

### Startup, account and notices

`App.new()` submits only the two requests the first frame needs, preferences and the cached library, under the shell owner. Live mode starts the three player snapshot queries after the first frame so Soloist setup cannot delay the cached library; demo mode starts all five together because the in-memory answers cost nothing. It does not know the saved client ID yet, so it waits for `Settings.Loaded` before calling `Account.session(owner, client_id)`. `LibraryCache.Loaded` fills the sidebar from the cached snapshot while `sidebar.from_cache` is true, before any network answer. When the session is `Active`, the shell enters the routed pages and requests `Catalog.playlists` for the sidebar, then stores the refreshed snapshot through `LibraryCache.store`. While the account is not signed in, live mode leaves the pages unentered and shows the account banner, so Home does not call the catalog without a session. Demo mode keeps the same visible startup with the in-memory layers.

`launch()` claims the single-instance lock, opens the runner, registers the bundled fonts and builds the state before the first turn. The tray is first shown on the next loop pass after the first turn's sync, not before the first frame. A visible window reads its geometry only when due: the first turn, a resize, the one-second geometry timer and visible pump ticks. A hidden window (close to tray) returns from `draw` without building nodes and skips geometry polling, artwork uploads and idle updater ticks, while its 250 ms pump still drains playback, media, tray and desktop events.

Settings sends `ShellMsg.PreferencesChanged(preferences)` after a successful save so the shell applies theme and other preferences at once, and `ShellMsg.SessionChanged(Session)` after its own account answers so the shell follows sign-in and sign-out. A live shell refreshes `Desktop.system_prefers_dark()` every 80 live pumps so `FollowWindows` follows a Windows theme change. On sign-out, `storage.clear_account()` removes the library cache and artwork files, `ArtworkStore.clear_cache` and `LibraryCache.clear` clear the in-memory copies, and the shell empties the sidebar.

`Notices` has three failure flags: offline, session expired and player stopped. Every answer passes through `observe_answer`: successful tagged answers clear offline, an expired session or `Problem.SessionExpired` sets the session flag and an `Active` session clears it, `PlayerSetup.Failed`/`BuildExpired` and `PlayerEvent.Failed` set the player flag and a ready or starting setup clears it. `current_notice` chooses one banner in priority order: session expired, offline, player stopped, then `SigningIn`, `SetupRequired`, `SignedOut` while the account is not active. The banner has one action for Retry, Sign in or Open Setup; player stopped offers Retry and Open Setup. Demo mode never shows account prompts. The Setup page draws no banner, because the guide explains the same problems itself.

### Feature folders

Every feature has the same surface, and the shell already wires it:

```blood
pub struct State { ... }        // State.new() builds it
pub enum Msg { ... }
pub fn draw(state: State, pal: design.Palette, screen: shell.Screen, mut v: ui.View<desktop.Msg>)
pub fn on(mut state: State, move msg: Msg, ctx: shell.Ctx, mut cmds: ui.Cmds<desktop.Msg>) -> shell.Outcome
```

- Routed pages (`home`, `library`, `collection`, `artist`, `search`, `setup`, `settings`) receive `Msg.Page(PageMsg)` with `Entered { owner, route }`, `Left`, `Resized`, `Answer(ServiceAnswer)` and `Image(ImageReady)`. A page ignores the routes, answers and image ids that are not its own.
- Chrome features (`player`, `queue`, `palette`) are drawn by the shell's own calls (`player.draw_bar`, `queue.draw_panel`, `palette.draw`), get the long-lived shell owner in `Ctx.owner`, and receive shell-owner answers and ownerless player snapshots through `Msg.Service(ServiceAnswer)` and artwork ids through `Msg.Image(ImageReady)`. `player` and `queue` read player snapshots; `palette` reads catalog search answers.
- `Ctx` carries the request owner and window size. `Screen` carries window size for drawing. Palettes are passed as a read borrow.
- Drawing reads state only. Anything that starts work runs in `on` and returns the number of requests in `Outcome`.
- A feature reaches other features only through `desktop.Msg`. The player bar's Queue button sends `Msg.Queue(queue.Msg.Toggle)`; the shell routes it.

`home` draws recently played songs and the user's playlist cards, with a skeleton while both sections load and separate loading, empty, failed and offline states. Its artwork requests go through `ArtworkStore` and the shell's upload bridge. `settings` draws theme, start with Windows, close to tray, account, client ID, player status, cache, version and third-party notices, and saves every change through `Settings.save`. `Ctx.live` tells features whether the app is on live layers so account cleanup runs only when there are real files. The player bar and queue panel read their snapshots from `ServiceAnswer`, and the player bar sends play, pause, previous and next commands with an optimistic status change. Page dialogs and menus send `Player.Msg.ModalChanged(true/false)` so the bar's window shortcuts stay quiet while they are open; the palette records the last focus target requested through `cmds.focus` and restores it on close, falling back to no focus when none was recorded because focus moved only by pointer or Tab is not observable from `View`.

The window uses `Toolbar.Unified`, so the app draws the 36 pt title bar with its name, Back and Forward, and Windows only paints the window buttons at the right end. Windows drags the window from the whole strip; after the first frame the launcher passes `HISTORY_BUTTONS` to `windows_host.set_titlebar_controls`, which answers `WM_NCHITTEST` as client area there so the two buttons get their clicks. The interface shows only the Bloodify name, without the Spotify logo. The playlist list uses `v.list` with a cached `ui.VList` rebuilt only when the playlist count or viewport height changes; rows borrow names, use index click targets, expose full-name labels, selected flags and focus rings, and redraw and scroll with no heap allocations after warm-up.

### Artwork images

`ui.app` draws images from a `ui.ImageId`, and only `Window.upload_image` on the runner's live window creates one. Features never touch the window. The shell owns the bridge from `ArtworkStore` answers to image ids:

1. A feature calls `music.ArtworkStore.get(ctx.owner, url, want_px)` in `on` and counts the request with `Outcome.requested(1)`. It keeps the URL and request id in its state.
2. `route_answer` still sends `ServiceAnswer.ArtworkStore(.Ready { request, outcome, .. })` to its owner as before. When `outcome` is `.Ok(bitmap)`, it also copies the bitmap's URL, size and pixels into `App.pending_uploads`, a FIFO capped at `MAX_PENDING_UPLOADS` (128, every cover one page can ask for). A bitmap past the cap drops the oldest pending one. A failed answer queues nothing, so the feature keeps its placeholder.
3. After each live turn in `launch()`, the shell drains pending uploads. It looks up the key (URL, width and height) in `ImageRegistry`, an LRU that aims for `MAX_UPLOADED_IMAGES` (128) entries. A hit reuses the existing id and marks it most recently used. A miss uploads the pixels through `runner.with_window(ui.app.MAIN, ...)` and `Window.upload_image`. A closed window or an upload that returns `ImageId.none()` drops the bitmap. After the uploads, a registry over the limit drops its least recently used ids and releases them with `Window.release_image`. It keeps any id listed by `images_in_use`, because the window gives a released id to the next upload. The pending pixels are dropped after upload. The registry keeps only the key, the id and the last-use stamp.
4. The shell sends itself `ShellMsg.ImageUploaded(ImageReady { request, image, tone })` with `Runner.send`. That update broadcasts `PageMsg.Image(ImageReady)` to every routed page and `Msg.Image(ImageReady)` to the chrome features. When the run loop ends, the shell releases every remaining registry id with `Window.release_image` before `runner.close()`.

`tone` is the main colour of the cover, worked out by `design.cover_tone` from the pixels before they are dropped. Playlist, album and artist pages and the now playing screen pass it through `design.tint`, which mixes it into the panel only as far as the muted text keeps 4.5:1.

A feature compares `ImageReady.request` with the artwork request it is waiting for. On a match it stores `image` and passes `image: .Some(id)` to `design.artwork`, `design.song_row` or `design.collection_header`. Otherwise it ignores the message. Demo mode uses the in-memory `ArtworkStore`, which draws a two-colour cover for each demo artwork URL and answers `NotFound` for any other. Headless tests call `App.new()` and `update` directly without `launch()`, so they never upload and only the bounded queue is exercised.

### The collection page

`collection` draws playlist, album and liked songs routes with one list model:

- The sidebar loads `Catalog.playlists(shell_owner, 50)` at startup, so in demo mode it lists the 40 demo playlists. Each row shows the cover, asked for under the shell owner when the row comes on screen, and the owner. Clicking one sends `ShellMsg.SidebarPlaylist(index)`.
- `Nav.go` changes the route. `enter_route` retires the old owner, allocates a new one, and sends every routed page `PageMsg.Entered`. `collection` opens a playlist with `Catalog.playlist` and `playlist_tracks`, an album with `Catalog.album` and `album_tracks`, and liked songs with `Catalog.liked_songs`. The first page uses `PAGE_SIZE = 200`, and `draw_page` maps `Playlist`, `Album` and `LikedSongs` to `collection`. A playlist whose contents Spotify does not share opens with its own "Songs are not available" state instead of an empty list.
- `VList` is built for the full `total` rows at 48 pt each, so pages that arrive later never move the list. Rows above and below the viewport are measured with `LIST_OVERSCAN = 96` pt, and `v.list` realizes only `at.first..at.end`.
- The list attaches `v.on_input_masked` for wheel, pointer and key input. A wheel event sends `Msg.Scrolled(dy)`, `on` calls `VList.scroll_by(dy)`, reads `shown().end` into `need_end`, and asks for the next page when the visible end is within `LOAD_AHEAD_ROWS` (80) of the loaded songs. Rows whose page has not arrived draw empty 36 pt rows.
- `shell/memory.blood` keeps what survives a restart. Volume, shuffle and repeat go in `Preferences`; the last song and the lists played go in `CachedLibrary`, which signing out deletes and which keeps those two after the library in it is stale. The player bar gives each setting to Soloist once, when its action becomes available, and only then follows changes, so Soloist's own defaults never overwrite the saved ones.
- A filter or a sort fills `State.order` with track indexes. Messages, the selection and the menu always carry track indexes; `track_at` and `row_of` translate to and from rows. While a list is arranged, pages keep loading up to `ARRANGE_MAX` (2,000) songs, and playing sends the songs in the order shown because Spotify only knows its own.
- A window resize sends `PageMsg.Resized`. `collection` rebuilds `VList` from `collection_list_h(window_h)` and restores the offset, so the scroll position survives and the end of the list stays reachable.
- Clicking selects a row, `Shift` selects a range, `Ctrl` toggles a row, and double-click or `Enter` plays from that song within the collection. Right-click opens the song menu. Playlist pages you own can rename the playlist and remove, reorder or add songs, with a toast and Undo for removals. Menus and dialogs send `Player.Msg.ModalChanged` so window shortcuts stay quiet, move focus into the dialog and return it to the trigger on close.
- Rows draw the index first, then the artwork (left out on album pages, where every song shares the cover above), the playing indicator in place of the index for the current track, the index in the numbers font otherwise, a truncated title, a truncated artist, a saved heart and the duration right-aligned. Labels, durations and artwork URLs are cached when songs arrive. `fitted_text_box` and `fit_bytes` cut titles and artists on a character boundary with a borrowed prefix and ellipsis, without building a fitted string.

The headless scene test in `apps/desktop/shell_demo_tests.blood` opens the playlist from the sidebar, sends wheel input over the list, checks that pages load ahead, and checks that the realized node count stays under 600 for 10,000 rows. Other headless tests cover album and liked songs routes, selection, playlist edits, undo and focus moves.

## Design tokens

`packages/design/tokens.blood` is the only place colours, type sizes, weights, spacing, radii and layout sizes are written down.

- `Palette` has the colour roles `backdrop`, `panel`, `card`, `raised`, `selected`, `raised_strong`, `groove`, `plate`, `track`, `text`, `text_muted`, `text_faint`, `border`, `border_strong`, `hover`, `pressed`, `button_edge`, `accent`, `accent_text`, `scrim`, plus the strength of control shadows and two input flags: `pointer_down` and `keyboard`. The launcher reads them from `windows_host.input_state()` after each turn and sends `ShellMsg.InputChanged`; a press stays drawn at least 70 ms so a quick tap is seen. `dark()` and `light()` hold the exact values. `resolve(ThemeMode, windows_is_dark)` picks one, and `is_dark` does the same for the window chrome. `scrim` is the black 55% overlay behind the command palette; no view writes a literal colour. Light `text_faint` is `#6e6e6e` (5.1:1 on white, 4.9:1 on `#fafafa`) for placeholders and disabled text; unplayable rows that remain interactive use `text_muted`.
- `on_accent()` is white for text on the accent red.
- Type sizes are 12, 13, 14, 16, 20 and 28. Weights are 440, 530 and 670. `TEXT_SCALE` (1.0 by default) multiplies type sizes and the fixed heights that hold text through `font`, `font_aligned`, `numbers_font` and `text_scaled`; `font_numbers` is the one token that names the font for times and durations. Nothing else names OpenMono. `packages/design` bundles Inter Regular, Medium, Bold and Display, cut without hinting from the variable font by `assets/make-fonts.py`, and OpenMono Regular in `assets/fonts`, and `install_fonts` registers the four face slots on the runner. `launch()` calls it before the first frame, looking for `assets\fonts` in the working directory, the executable folder and its parent. If none of those has the files it calls `design.install_system_fonts` so the same faces fall back to Segoe UI and Consolas instead of drawing nothing.
- Spacing is a 4 px scale (`SPACE_1` to `SPACE_12`, `space(steps)`). Radii are 4, 6, 8 and 12. Layout sizes are title bar 36, sidebar 264, sidebar item 36 and playlist row 56, panel margin 8, page edge 20, page header 52, song row 48 with artwork and 36 without, player bar 80, smallest window 880 x 560 and the queue breakpoint 1040, scaled by `TEXT_SCALE` where they hold text. Presses, sliding parts and overlays move on the springs in the motion tokens.
- The palette uses `Preferences.theme` and `Desktop.system_prefers_dark()`. `FollowWindows` refreshes when preferences load or change, after a Settings save and periodically on the live pump, so the next frame picks the new palette and window chrome.
- The overlay scrim token is `Palette.scrim`; the palette draws its backdrop from it instead of a literal colour.
- Beside the tokens, `icons.blood` draws 38 outline icons with `ui.canvas`, `components.blood` holds the interface controls and `music.blood` the artwork, song row, collection header, sidebar item, seek bar, volume slider and playing indicator. `fit_bytes` and `fitted_text_box` cut single-line text without allocating a fitted string; `SongRowSpec` and `CollectionHeaderSpec` take `view str` text and a caller-prepared row `label`, and static or disabled rows keep their full accessible name while disabled rows expose an inert button role. Home, Settings, the sidebar and the notice banner draw with these components and tokens.

## Tests

`scripts/check` runs `blood check`, `blood lint`, `blood lint --fix --dry-run` and `blood test --engine native`. The 128 tests cover only failures that would hurt:

| Group | Tests | Protects |
|---|---|---|
| music (8) | `uri_tests`, `demo_tests`, `format_tests`, `memory_tests` | URI parsing, product identity and demo library, formatting and Problem mapping, playback position, catalog paging and closed pages, catalog edits and search, in-memory services round trip |
| design (8) | `design_tests` | Token contrast, labelled and decorative icons, keyboard button activation, switch state and role, search field keys, song row names and disabled roles, seek bar preview and single commit, readable text over any cover colour |
| spotify (9) | `spotify_tests` | PKCE and authorize URL, token rotation and damaged records, defensive catalog parsing, HTTP status mapping, duplicate joins, cancellation and the gate, live session restore and sign-out, proactive refresh with 401 retry and 403 mapping, playback started inside a list and a sign-in without the current scopes, the release cover for a song that came as its music video |
| storage (8) | `storage_tests` | Settings round trip and damaged-file recovery, library cache versioning and staleness, artwork serving, cutting to a square, deduplication and memory and disk caching, LRU eviction, cache clearing, info and cancellation, account cleanup, log limit and redaction |
| soloist (5) | `soloist_tests` | WebSocket handshake and accept key, masked frames and fragmentation, decoder limits, protocol event folding and position extrapolation, build dates, expiry, backoff, key rules and download host |
| windows_host (9) | `windows_host_tests` | SHA-256, P-256 signature verification and random bytes, Credential Manager round trip, archive extraction and refusals, process streams, exit codes, stop and kill, loopback HTTP, timeout and cancellation, redirects, desktop validation |
| updates (8) | `updates_tests` | Manifest and semver rules, release URL allowlist, signature and checksum policy, verified staging, daily check gate across restarts, playback gate, helper script text, health marker and startup apply without a marker |
| desktop pointer (3) | `interaction_tests` | Opening and closing the now playing screen by click, drag and `Esc`; play buttons on cards and song numbers; every page laid out without overlaps at 880, 1120 and 1920 points |
| desktop demo (28) | `shell_demo_tests` | Sidebar to playlist, wheel scrolling, pages ahead and bounded realized nodes; sidebar playlist virtualization and zero-allocation redraw; an ownerless snapshot does not complete a pending request; upload queue cap, image reuse and eviction that spares images on screen; live pump intervals online, signing in, resting and busy; notice set, clear and priority; cached playlists before the account session answers; Settings toggles save and update the shell; sign-out clears session, cache and account files; Home loads and plays a recent song; tray menu ids and labels; media state mapping and artwork validation; media key and tray command mapping; close-to-tray hide and restore; window placement against fake monitor work areas; startup re-sync decision and resume gap; update tick settlement through the shell and inert demo tick with playback snapshots reaching the updater; hidden draw skips nodes and idle update ticks; live startup defers player queries until after the first frame; frame timing statistics |
| desktop features (42) | `artist_tests`, `collection_tests`, `home_tests`, `library_tests`, `palette_tests`, `player_tests`, `queue_tests`, `search_tests`, `setup_tests` | Feature pages, selection, paging, playback commands and shortcuts, setup flow, palette search and focus restore, collection modal and focus moves, home labels and contrast, narrow queue overlay, text fitting |

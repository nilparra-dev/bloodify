# Agents

Bloodify is a native Windows desktop player for Spotify Premium, written in Blood 0.0.26. `docs/architecture.md` explains the packages, the service contracts and the background path. Read it before changing contracts or the shell.

## Commands

The repository root is the workspace. Blood 0.0.26 is pinned in `workspace.blood`, and `scripts/toolchain.ps1` resolves it together with Clang and the Visual Studio C++ tools.

```powershell
scripts\check.cmd        # blood check, lint, fixable-lint dry run, native tests
scripts\build.cmd        # builds build\Bloodify.exe and prints its path
scripts\dev.cmd          # builds, runs with --debug --timings and keeps the output in build\dev.log (owner only)
scripts\compare.ps1      # Bloodify beside Spotify, spotifast and psst; stops while rate-gate waits (owner only)
scripts\measure.ps1      # start time, memory, processor use and wake-ups; stops while rate-gate waits (owner only)
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\toolchain.ps1
```

- `.toolchain\` and `build\` are gitignored. `toolchain.ps1` never installs anything: if Clang 16 or newer or the Visual Studio C++ tools are missing, it names what is missing and exits non-zero.
- Run `scripts\check.cmd` before every commit. It must pass without edits or skipped checks.
- Do not launch the app, take screenshots or automate the screen from an agent session. The owner runs `build\Bloodify.exe --demo` or `build\Bloodify.exe` and reviews it. `--timings` adds `timings:` lines for startup steps, slow frames and frame summaries; a normal run prints none. To investigate a report, read `%LOCALAPPDATA%\Bloodify\bloodify.log` and `build\dev.log` first.
- Without `--demo` the app starts on the live layers. Testing live sign-in, playback or Soloist needs a real account, a real browser and a real PC; automated tests stay on `music.memory.Demo` and headless scenes.

## Where things live

| Path | Owner and rules |
|---|---|
| `packages/music` | Domain types, the thirteen service contracts, `product.blood`, in-memory layers (`memory_*.blood`), demo data (`demo.blood`). No I/O, `caps: []`. Every public type and service has a `///` comment. |
| `packages/design` | Tokens (colours, type sizes and weights, `TEXT_SCALE` and `text_scaled`, spacing, radii, layout and control sizes, motion and the overlay scrim), bundled Inter and OpenMono fonts and their registration, outline icons and interface and music components. `caps: []`. Views use these tokens, never literal colours or sizes. `fit_bytes`/`fitted_text_box` cut text without building a fitted string; `SongRowSpec` and `CollectionHeaderSpec` borrow `view str` fields. |
| `packages/spotify` | Live `Account` and `Catalog` layers (`spotify.Live`) over `Http`, `Secrets`, `Hashing` and `Desktop`. `caps: [.Net, .Clock, .Scheduler]`. Never imports `soloist`, `storage`, `design` or `windows_host`. |
| `packages/soloist` | Live `Player` layer (`soloist.Player.Live`) for Soloist download, install, key setup, process supervision, WebSocket and playback. `caps: [.Clock, .Env, .Fs, .Net, .Scheduler]`. Same import rule. |
| `packages/storage` | Live `Settings`, `LibraryCache` and `ArtworkStore` layers (`storage.Live`), account cleanup, the saved Spotify request gate (`rate-gate`) and bounded diagnostic log. `caps: [.Fs, .Clock, .Env, .Scheduler]`. Same import rule. |
| `packages/windows_host` | Live `Http`, `Secrets`, `Hashing`, `Processes`, `Archives` and `Desktop` layers over Win32, WinHTTP, CNG, Credential Manager and WinRT (`Http.WinHttp`, `Secrets.CredMan`, `Hashing.Cng`, `Processes.Win32`, `Archives.Zip`, `Desktop.Windows`) and `NativeSys` for the C symbols. `caps: [.Fs, .Scheduler]`, `test_caps: [.Env, .Net]`. It is the only package allowed `ffi` with C sources. |
| `apps/desktop/shell` | Program entry wiring for demo and live providers, font registration, layout, title bar, sidebar with the virtual playlist list, player bar host, navigation, background pump, notice banner and the one `update` and `draw`. The app root declares `caps: [.Clock, .Env, .Fs, .Net, .Process, .Scheduler, .Stdio]` and grants each live dependency its capabilities. |
| `apps/desktop/text.blood` | Every user-facing sentence, in English. Views read strings from here. |
| `apps/desktop/<feature>` | One folder each: `home`, `library`, `collection`, `artist`, `search`, `player`, `queue`, `palette`, `setup`, `settings`. Each owns its `State`, `Msg`, `draw` and `on`. `viewer` is a chrome feature that shows one cover large. |

## Filling a feature folder

The shell already holds one field, one `update` arm and one draw call per feature. A feature folder needs no shell edit as long as it keeps this surface:

```blood
pub struct State { ... }          // State.new() builds it
pub enum Msg { ... }              // routed pages include Page(desktop.shell.PageMsg)
pub fn draw(state: State, pal: design.Palette, screen: desktop.shell.Screen, mut v: ui.View<desktop.Msg>)
pub fn on(mut state: State, move msg: Msg, ctx: desktop.shell.Ctx, mut cmds: ui.Cmds<desktop.Msg>) -> desktop.shell.Outcome
```

- Routed pages (`home`, `library`, `collection`, `artist`, `search`, `setup`, `settings`) react to `Msg.Page`: `Entered { owner, route }`, `Left`, `Resized`, `Answer(ServiceAnswer)` and `Image(ImageReady)`. Ignore entries for routes you do not own, and ignore routes, answers and image ids that are not yours. `Ctx.live` is true on live layers and false in `--demo` and demo tests.
- Chrome features (`player`, `queue`, `palette`) add `Service(desktop.shell.ServiceAnswer)` to their `Msg` for shell-owner answers and ownerless player snapshots, and `Image(desktop.shell.ImageReady)` for uploaded artwork ids.
- To show artwork, call `music.ArtworkStore.get(ctx.owner, url, want_px)` in `on`, count the request, keep the request id and URL in state, and when `ImageReady` arrives with that request pass `image: .Some(ready.image)` to `design.artwork`. Get `url` and the size from `music.Artwork.image_for(artwork, want_px)` with `want_px` from `music.ARTWORK_ROW_PX`, `ARTWORK_CARD_PX` or `ARTWORK_LARGE_PX`. The shell uploads, deduplicates and releases the window images; see `docs/architecture.md`.
- Start requests in `on`, never in `draw`. Return `Outcome.requested(n)` with the number of requests submitted. The shell records them and pumps their answers in the same turn.
- Answers reach any feature without a shell edit: the shell routes each service answer by owner as `PageMsg.Answer` to the routed pages or `Msg.Service` to the chrome features, and the feature chooses the answers it owns. Keep its request ids and pending flags in its state.
- Pass `ctx.owner` to every service call so leaving the page cancels its requests. Use `owner` from `Entered` for the current page.
- Keep one state enum per page (`Loading`, `Ready`, `Empty`, `Failed { problem }`) instead of separate booleans.
- Put new sentences in `text.blood` and new colours or sizes in `design.tokens`.
- Lists that can grow use `v.list` with a `ui.VList`, never a column of all rows. `collection/collection.blood` and the sidebar playlist list are the references.
- Rows with cached text pass `view str` fields and a prepared `label` to `SongRowSpec`; static rows still carry a name and disabled rows keep the `Button` role, name and `DISABLED` flag. Lists send index messages (for example `ShellMsg.SidebarPlaylist(u64)`) instead of cloning a URI per row.
- Page dialogs and menus send `Player.Msg.ModalChanged(true/false)` so the player bar's window shortcuts stay quiet; the narrow queue overlay is a full-window modal that blocks input. The shell records the last target requested through `cmds.focus` for palette focus restore; focus moved only by pointer or Tab is not observable from `View`, so closing the palette then falls back to `ui.Id.none()`.
- A feature reaches another feature only through `desktop.Msg`.

## Live mode

- `main.blood` handles `--update-probe` first (provides `std.sys.Host`, calls `desktop.updates.mark_healthy()` and returns 0 without a window), then provides `ui.WindowHost`, `desktop.updates.Transport.Live` and `music.memory.Demo` for `--demo`, or `std.sys.Host`, `std.sys.Threads.Live`, `windows_host.NativeSys`, `desktop.updates.Transport.Live`, the six `windows_host` layers, `spotify.Live`, `soloist.Player.Live`, `storage.Live` and `ui.WindowHost` without the flag. The live branch applies a staged update with `desktop.updates.apply_pending_on_startup()` before `shell.launch(true)`.
- The updater is the `desktop.updates` chrome feature (`App.updates`, `desktop.Msg.Updates`). The shell sends it ticks from `.Pump`, once after the first healthy live launch turn and from an hourly live timer (`UPDATES_TICK_INTERVAL_MS`), forwards shell-owner answers and image ids, and completes its tracked transport requests from `take_settled()`. `launch` calls `desktop.updates.mark_healthy()` once after the first live turn. `apply_pending_on_startup()` returns early when `pending.json` is absent; the detached helper rechecks the staged installer's SHA-256 before running it and accepts only a healthy marker carrying the new version, not a probe exit code. Demo ticks make no requests or file writes.
- `launch` claims the single-instance lock, calls `design.install_fonts(mut runner, base_dir)` before the first frame, finding `assets\fonts` through `font_base(updates.current_exe_path())` in the executable folder, its parent or the working directory (`std.os.args()` leaves the program out and `std.path.parent_view` ignores backslashes, so use `parent_view_in(.Windows, ...)` on native paths), and falls back to `design.install_system_fonts(mut runner)` when the files are missing. Packaged builds put `assets\fonts` next to the executable. The first frame waits only on preferences and the cached library; live mode requests player setup, playback and queue after that frame, and the tray appears on the next loop pass. A visible window reads geometry only when due: first turn, resize, the one-second geometry timer and visible pump ticks. A window hidden to the tray builds no draw nodes and skips geometry polling, artwork uploads and idle updater ticks, while wakes and its 1,000 ms pump still drain playback, media, tray and desktop events.
- In live mode the shell keeps calling `poll` on the six interface services while the app runs, not only while tracked requests are in flight. The pump timer is 16 ms while any request is tracked, 50 ms in live mode while the visible window waits for a player setup of `Starting`, `NeedsPairing` or `Downloading` or for a session that is `SigningIn`, 1,000 ms in live mode once the player is `Ready` or the window is hidden, and `.None` otherwise. Background work wakes the window with `music.Wake.notify()`; the 1,000 ms tick only covers a lost wake, so never rely on it. `Desktop.poll_events` is drained on each pump and after each launcher turn. Ownerless Soloist snapshots, crash restarts, the 14-day update preparation, sign-in callback completion after `SigningIn`, and `429` gates advance only in `poll`.
- `shell/system.blood` keeps tray, media controls and window placement in step with playback: `Desktop.update_media`/`clear_media` follow real `Playback` and setup snapshots with 256 px artwork from `ArtworkStore`; the tray menu is refreshed through `Desktop.show_tray` with a bounded `Channel` and stable item ids; close hides to the tray when `close_to_tray` is on; `window_x`/`window_y`/`window_w`/`window_h`/`window_placed` are saved debounced and restored against current monitor work areas. The launcher claims the single-instance lock in live mode, applies `start_with_windows` once after preferences load, detects sleep by a wall-clock gap and re-polls the services, and stops the geometry timer while hidden. Features reach none of these services directly.
- `LibraryCache.load` fills the sidebar before the account refresh. The shell starts `Account.session` once preferences arrive, enters the routed pages and requests `Catalog.playlists` when the session is `Active`, and shows a shell-owned banner for offline, expired session, stopped player and account setup or sign-out. Demo mode keeps the same visible pages without account prompts.
- On sign-out, Settings calls `storage.clear_account()` in live mode after `Account.sign_out` answers `SignedOut`, clears `ArtworkStore` and `LibraryCache` through their services, and sends `ShellMsg.SessionChanged` so the shell empties the sidebar.
- The `music` system services `Http`, `Secrets`, `Hashing`, `Desktop`, `Processes` and `Archives` are not shareable. The `spotify` and `soloist` workers hand calls to them to the UI thread through bounded host queues that `poll` drains. Soloist install may block `poll` briefly while `Archives.extract` or `Desktop.verify_authenticode` runs.

## Contracts

Types and services in `packages/music` are shared by every package and the tests. Treat a contract change as its own small commit with the callers and tests updated in the same commit. In-memory layers in `memory_*.blood` implement the same contracts as the live layers, and demo mode and tests both use them.

- Product name, version, IDs and URLs live only in `packages/music/product.blood`. `VERSION` matches `apps/desktop/package.blood`. Read "Version numbers" in `docs/releasing.md` before touching a version.
- Failures are `music.Problem` values. Map HTTP statuses with `Problem.from_http` and turn them into sentences in `text.problem_line`.
- All interface services answer through `poll(max)` with events tagged by `RequestId` and its `OwnerId`. Bounded queues only.
- `Catalog.library_contains` checks a batch of track, album and artist URIs against liked songs, saved albums and followed artists. `GET /me/library/contains`.
- `Hashing.verify_p256_sha256(public_key, message, signature)` verifies an ECDSA P-256 SHA-256 signature for app updates. `public_key` is a 65-byte uncompressed SEC1 point (`0x04 || X || Y`, 32 bytes per coordinate, big-endian) and `signature` is the 64-byte raw IEEE P1363 `r || s` form (32 bytes each, big-endian). Answers `.Ok(true)` only when it verifies, `.Ok(false)` when invalid or the lengths or key shape are wrong, and `.Err` only for a provider failure; never traps and never logs keys or signatures. The in-memory layer answers `.Ok(false)`.
- `ArtworkStore.cache_info` answers `CacheInfo` with disk bytes, entries and the byte limit (`ARTWORK_DISK_LIMIT_BYTES`, 512 MiB, matching the default `Preferences.cache_limit_mb` = 512). `ArtworkStore.clear_cache` deletes the cached files and answers `Cleared`. Both obey `cancel(owner)`. One artwork job accepts at most 32 waiters and the store holds at most 256 jobs, queued results and pending operations; requests past a bound answer `Problem.Unexpected` at once. The memory cache holds 8 MiB of decoded bitmaps.
- Cover URLs come from `music.Artwork.image_for(a, want)`: it picks the smallest Spotify image at least `want` wide (or the largest), uses the size code in a Spotify CDN address when an image has no width, and moves a request larger than that copy to the larger copy the address offers (`82c1` for the original album upload, `0004` for a 1280 px playlist cover; artist images top out at 640). Pages ask for `music.ARTWORK_ROW_PX` (192), `music.ARTWORK_CARD_PX` (512) or `music.ARTWORK_LARGE_PX` (1024). `ArtworkStore` decodes rows and cards with `music.artwork_pixels` for the scale the shell gives `set_display_scale`, 80 and 320 pixels at 125%, because the window has no mipmaps and keeps two copies of each image. Rows are drawn at most 64 points wide and cards 256. When a download or decode fails with a missing or unusable image, `ArtworkStore` retries the next smaller CDN copy from `music.artwork_fallback_url` before answering the failure; answers and cache keys keep the requested URL.
- `Playback.audio_quality` holds the tier and lossless source bit depth Soloist reports in `playback_state`. The setup pairing step, Settings' Streaming quality row and the now playing card and screen show it. Soloist has no local command to change stream quality, so the user chooses Lossless or Very high for the device in the Spotify app.
- `Desktop.open_spotify` opens the installed Spotify app, or answers `Problem.NotFound`. The setup guide uses it because Soloist signs in only when the user picks it in a Spotify app. Soloist refuses `activate` and every other command until then. `Desktop.spotify_installed` picks the guide's first set of steps.
- `Desktop.announce_player(pid)` announces Soloist under the computer's own name while it waits for approval, because Soloist lists at most eight addresses and phones miss a PC with more. The worker withdraws it with `stop_announcing` once signed in.
- Failures reach the log through `App.diagnostics`: `observe_answer` queues lines and the launcher writes them after each turn in live mode. Give new `Problem` values a short `detail`, and never put a song, playlist, search or account in one.
- Spotify `429` bodies with `"reason": "QUOTA_EXCEEDED"` are `Problem.QuotaExhausted`; other `429`s are `Problem.RateLimited`. The live `Catalog` gate is wall-clock time and answers queued and new jobs at once with the remaining wait. The shell saves waits of a minute or more, and every quota wait, in `%LOCALAPPDATA%\Bloodify\rate-gate` through `storage` and calls `Catalog.restore_gate` after `Settings.load`. Do not retry a quota wait early or hide it from the banner.
- Successful live read answers stay in memory for `READ_CACHE_TTL_MS` (5 minutes), up to `READ_CACHE_MAX` (64) entries keyed by `catalog_key`; edits, sign-out and a new sign-in clear them. `library_contains` answers are also cached per URI up to `PRESENCE_CACHE_MAX` (4096) and saves update their entry. `Catalog.stats()` reports HTTP requests and cache hits, logged on live exit. Do not put per-content data in logs.
- Library requests only the active tab at `PAGE_SIZE = 50`. Collection checks hearts only for visible rows in `SAVE_BATCH = 40` URIs per call, and the live layer reuses those membership answers for the run. Do not go back to scanning every loaded song or fetching all four Library tabs at once.
- `CachedLibrary` keeps Home's recent plays, top tracks, top artists and a fetch timestamp per section beside the library lists. Home restores them through `Home.Msg.Restore`, renders cached sections at once and requests only sections past `RECENT_TTL_MS`, `TOP_TTL_MS` or `PLAYLISTS_TTL_MS` (Reload forces all). The shell records successful Home sections in `cached_base`; keep the snapshot format version in step with `CACHE_VERSION`.
- `Desktop.set_clipboard` copies plain text to the Windows clipboard and `Desktop.set_start_with_windows` adds or removes the current user's startup entry. `Desktop.verify_authenticode(path)` checks a file's Authenticode signature without launching it and answers `Valid`, `Unsigned` or `Invalid` (`Problem.NotFound` when the file is missing).
- `product.SOLOIST_REQUIRES_SIGNATURE` is true. Official Soloist Windows builds carry a valid Authenticode signature from Spotify AB (verified 30 December 2026), and the installer must reject any download without a valid one.
- `Preferences` stores window placement in `window_x`, `window_y`, `window_w`, `window_h` and `window_placed`. `Preferences.sanitized` clamps the size to 880..=16384 by 560..=16384 and clears `window_placed` when the saved size was out of range or the position is absurd.
- Routes are `Home`, `Library`, `Search`, `Playlist`, `Album`, `LikedSongs`, `Artist`, `Setup` and `Settings`. `draw_page` sends playlist, album and liked songs to `collection`, which opens all three, and `setup` ignores entries for other routes.
- `HttpRequest.allow_redirects` defaults to true; false returns a 3xx response unchanged. A cross-origin redirect that still carries a body or a method other than GET or HEAD fails closed. The Soloist download disables redirects.
- The storage log redacts the word after a sensitive word and keeps redacting through a sensitive scheme word, so `Authorization: Bearer x` hides both values.
- Taskbar buttons, right-click tasks and the tray share the ids in `shell/system.blood`. A new one needs an arm in `tray_action`; one that another launch may send also needs a place in `k_commands` in `wh_taskbar.c`.
- The window is `Toolbar.Unified`: the app draws its own title bar (`draw_titlebar`, `design.TITLEBAR_H`) and Windows only paints the window buttons. Everything in that strip drags the window except `shell.HISTORY_BUTTONS`, which `windows_host.set_titlebar_controls` hands to the native window. Move the rectangle when you move the buttons.
- Interface text and artwork carry only the Bloodify name. Do not add the Spotify logo or wordmark.
- `ui` blends alpha in linear light, so a translucent white at 8% looks far stronger than in a design tool. Build translucent tokens with `veil` and opaque ones with `Color.over_srgb`.
- `ui` pins single-line text to the top of boxes taller than 2.2 times its size. Controls with a label use `design.label_pad`.
- No control draws a border or ring after a click. Pass `focus_for: pal.focus_target(id)`, which is empty unless the person is moving with Tab, and never set `pressed_border`. Text fields leave `focus_for` out, because `ui` rings an edited field even after a click.
- Controls that sink when pressed read `design.press_amount`. The launcher fills `Palette.pointer_down` and `Palette.keyboard` from `windows_host.input_state()`. Durations, springs and sink sizes are tokens in `design.tokens`.
- Do not fade in a panel that takes focus as it opens: `ui` refuses focus to invisible nodes. Fade the backdrop and let the panel rise.
- `ui.app.Runner.window_handle` is the toolkit's own handle. Native calls need `windows_host.app_window()`.
- Resize the open window with `windows_host.place_window`, never with `ui.Window.set_logical_size`: the toolkit stretches the native window without telling the interface, which keeps drawing at the old size.
- Draw edges `pal.hair` wide, one physical pixel at any scale. `BORDER_W` only reserves room in layouts.
- The logo comes from `assets/logo/master.png`; `assets/make-icon.py` makes the icon and `logo.png` from it. The shell uploads it at the window's scale and pages read it from `Screen.logo`, drawing it with `design.logo`.
- `ui`, `ui.app` and `ui.*` are our copies in `vendor/`, changed for start time and memory. `vendor/README.md` lists the changes; add yours there and keep each in its own commit.
- The window is drawn with the processor, one 64-pixel tile at a time, and only the tiles that changed. Something that changes on every frame costs in proportion to its area, so keep endless animations small. `BLOOD_UI_RENDERER=gpu` draws with Direct3D instead; compare both when a pixel looks wrong.
- `main` calls `windows_host.prewarm()` before anything else that opens a window: it creates the DirectWrite factory on another thread, and the Direct3D device too when `BLOOD_UI_RENDERER=gpu`, so the toolkit finds them made.
- Text is drawn without ClearType: `windows_host.use_plain_text()` runs before the window opens and saves about 50 MB. Set `BLOOD_UI_CLEARTYPE=1` to compare.
- The Inter files come from `assets/make-fonts.py`. Inter's own static files are hinted and look wrong at 125%.
- `Screen.now` says what plays. Mark songs with `now.is_song` and lists with `now.plays_list`, and send `Player.Msg.PlayOrPause` or `Player.Msg.ToggleList` from anything that shows a pause symbol, so a click does what the symbol says.
- A play button over a card is a sibling drawn on top, never a child of the clickable card. `design.cover_card` does it.
- The toolkit sends no click from a control with `on_drag`. `player.drag_msg` turns a press that stays put into one.
- `v.is_hovered` is true only for the exact control under the pointer, so a card with a button on it asks for both ids.
- Page headers are the first row of their list and scroll with it. Collection rows are counted with `shown_rows`, never with `list.shown()` directly.
- Song covers whose address contains `/image/ab6742d3` are stills of music videos, not covers. `spotify` replaces them with a slow search, whose results the shell keeps in `CachedLibrary.song_releases`.
- Every page fills the window. Check a page at 880 and at 1920 points wide.
- `design.TEXT_SCALE` multiplies type sizes and the fixed heights that hold text through `font`, `font_aligned`, `numbers_font` and `text_scaled`; light `text_faint` is `#6e6e6e` for placeholders and disabled text.
- To play a song inside a list, send `Player.Msg.PlayFrom { start, track }`. Soloist's `play` takes one address, so a song's own address plays that song alone. `Catalog.start_playback` starts the list through the Web API on the device named `product.NAME`, and the player bar falls back to `Player.play` when that fails.
- Personal apps get no follower counts, top tracks, related artists or recommendations. The artist page finds songs with a search for `artist:"name"` and keeps the ones by that artist.
- `Player.ToggleDevices` draws its menu from the shell's root through `player.draw_devices`, because an overlay only covers the box it is drawn in.
- Pages save their own copy of `Preferences`, so the shell owns volume, shuffle, repeat and the window: `adopt_preferences` puts its values back after a page saves. A new setting that the shell changes belongs there too.
- While `player.State.resting` is true the bar shows the song from the last run, not one Soloist has. Play goes through `PlayStart.Resume`.
- `OAUTH_SCOPES` is kept with the stored tokens. Changing it makes every saved sign-in answer `Session.Expired`, because a refresh never adds a permission.
- A feature that keeps a `ui.ImageId` lists it in its `images_in_use`, and `shell.images_in_use` collects them. The window reuses released ids, so an id released while a screen still holds it draws another cover.
- Soloist announces queue changes with 10 songs in the same event that answers `get_queue`. The worker asks for the full queue after each announcement and publishes only that answer.
- Every `Player` request is answered by exactly one `PlayerEvent.Command` tagged with its request id; snapshots are unsolicited, ownerless and never complete a request.

## Code and commits

- Blood is pre-alpha and its syntax is not Rust. Read `blood guide language` or the examples before writing new forms. Run `blood pkg search` and `blood map --sig` before writing a reusable helper.
- Write `pub` or `priv` on every top-level item. `let` is mutable, there is no `let mut`. Use `///` comments, never `/* */`.
- Keep packages inside their capabilities. `music` and `design` have `caps: []`; the live packages declare the smallest sets their code needs, and `apps/desktop/package.blood` holds the union and grants the same sets in each `Dep { caps: [...] }`. Only `windows_host` declares `ffi`.
- Do not use Blood's TLS or cryptography for live code; HTTPS, SHA-256, random bytes and ECDSA P-256 verification come from Windows through `windows_host`. The SHA-256 in `memory_hashing.blood` serves tests and demo mode only, and its signature verification always answers `false`.
- Tests follow `test-audit`: name a failure that would hurt before adding one, extend an existing test first, and keep the total small. No network, real clock or sleeps.
- Commits use Conventional Commits (`type(scope): summary`), imperative and lowercase, about 70 characters or fewer. Never credit an AI tool in commits, comments or docs.
- Keep `README.md`, `AGENTS.md` and `docs/architecture.md` in step with behaviour in the same commit.
- Bloodify is released under the MIT licence in `LICENSE`. Keep `THIRD-PARTY-NOTICES.md` current when adding third-party code or fonts.

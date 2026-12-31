<img src="assets/app-icon.png" alt="Bloodify" width="128">

# Bloodify

Bloodify is a native Windows desktop player for Spotify Premium, written in Blood 0.0.26. It gives you your library, playlists, albums, liked songs and artists in one window, with search, a command palette on `Ctrl+K`, a now playing screen, a queue panel, controls in the Windows taskbar and tray, media keys and signed background updates.

Bloodify is not made or endorsed by Spotify or by the makers of Blood.

To see the app without an account, build it and run the demo library:

```powershell
scripts\build.cmd
build\Bloodify.exe --demo
```

`--demo` runs on the in-memory services from `packages/music`. It needs no network, Spotify account, credentials or app data files, and the updater never checks or writes anything. The demo sidebar lists 40 invented playlists, Home shows demo recently played songs and playlists, and the player bar starts paused on a demo song and answers play, pause, previous and next in memory.

## What you need

- Windows 10 or 11 on x86-64.
- For live use:
  - A Spotify Premium account. Free accounts cannot play through Soloist.
  - Your own Spotify developer app client ID from a Personal app. Register the redirect address `http://127.0.0.1:8989/callback`.
  - Your own Soloist API key from <https://developer.spotify.com/dashboard/soloist>.
  - The Spotify app on this PC or on a phone on the same network, to approve the player once. You can uninstall it afterwards.
  - A web browser for Spotify sign-in and the Spotify developer dashboard.
- `--demo` needs none of the live items above.

The client ID and Soloist key are personal. One Spotify Personal app works for its owner and up to five accounts added by hand, so everyone else brings their own client ID and key.

## Install

Build the app and the per-user installer from the repository root:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
```

The installer is written to `build\installer\Bloodify-0.1.0-setup.exe`. It needs Inno Setup 6 and needs no administrator rights. It installs `Bloodify.exe`, the bundled fonts, the logo, the icon and notices under `%LOCALAPPDATA%\Programs\Bloodify` and adds Start menu entries. User data stays in `%LOCALAPPDATA%\Bloodify`. The uninstaller removes the app, Soloist and the cache, and asks before removing settings and saved sign-in. Silent uninstalls keep settings and saved sign-in unless `/REMOVEDATA=1` is passed.

You can also run `build\Bloodify.exe` straight from the repository after `scripts\build.cmd`. The app looks for `assets\fonts` next to `Bloodify.exe`, one folder above it or in the current directory, and falls back to Segoe UI and Consolas when the files are missing.

There is no code-signing certificate yet, so builds and installers are unsigned. Windows SmartScreen may warn you when you run them. Choose "More info" and "Run anyway" only if you trust the build.

## First run

Live mode opens the guided setup. It walks through three steps, saves your progress after each one, and finishes on your library.

1. **Before you start.** The guide lists what you need: Spotify Premium, a browser, and the Spotify app on the same network as this PC. Select **Get started**.
2. **Connect your account.**
   - **Create my own registration.** Open the Spotify developer dashboard with the button, create an app, and add the exact redirect address `http://127.0.0.1:8989/callback`. The page has a copy button for the address. Copy the client ID from the dashboard and paste it into the guide (32 hexadecimal characters). Nothing opens until you select **Sign in with Spotify**. Then your browser opens Spotify's authorize page. Approve access there and the guide finishes the step by itself.
   - **Someone shared a client ID with me.** Use this when the app's owner added your Spotify account to their Personal app and sent you the client ID. Paste the client ID, sign in with your own Spotify account, and continue.
   - If the redirect address is missing from your app, Spotify rejects sign-in. The guide explains what to fix and lets you try again.
3. **Turn on playback.** Soloist is Spotify's player without a window, and Bloodify downloads the official Windows build from Spotify on your PC. Open the key page, create a Soloist API key, and paste it into the guide. Bloodify passes the key to Soloist on standard input and does not keep it. If the download or install fails, the guide says why and offers a retry. If Soloist does not start, you can try again or paste a different key. Download progress is indeterminate.
4. **Connect the player.** Spotify asks you to approve a new player once, from its own app. Select **Open Spotify**, click the devices icon at the bottom right of Spotify, next to the volume, and choose **Bloodify**. Then open **Bloodify**'s settings in the same device menu and choose **Lossless** or **Very high** so Soloist streams at the best quality your account offers. The guide notices and moves on. **Use my phone instead** shows the steps for a phone on the same network, and is what the guide shows when this PC has no Spotify app. You can select **Not now** and finish later from **Set Up Playback**.
5. When the step saves, the app opens your library. If your session expires or playback needs attention later, the app sends you back to the step that needs action.

## Using it

- **Home** opens with shortcuts to the lists you played last, including other people's playlists. Spotify shares only the last 50 plays, so Bloodify remembers older lists on this PC. Below are your recent songs, each one once, beside the ones you repeat most this month, then your top artists and your playlists. Point at a song, a shortcut or a cover to play or pause it without opening it.
- **Sidebar** lists your playlists with their covers and marks the one that is playing.
- **Your Library** lists playlists, albums, followed artists and liked songs, with a filter, sorting and a **New playlist** button. Open a playlist, album or liked songs collection to see its songs.
- **Collections** load songs as you scroll, including a 10,000-song playlist. A list shows the total length once it has loaded, the album and the day each song was added when the window is wide enough, and a shuffle button. Click a column title to sort by it, again to reverse it and once more to go back. **Find in this list** filters by title, artist or album. Sorting and filtering look at up to 2,000 songs, and an album has a heart to save it. Double-click a song or press `Enter` to play it and then the songs after it. From Liked Songs that covers up to the next 100 songs. `Ctrl` and `Shift` select several songs. Right-click a song for play, add to queue, save or remove from Liked Songs, add to a playlist, go to the album or artist, remove or reorder it in a playlist you own, and copy its link. You can rename a playlist you own. Removing songs offers Undo. Click the number of a song to play or pause it, and the cover at the top to see it large. The top of the page takes the colour of the cover and scrolls away with the songs, leaving a bar with the name and the play button. An artist page plays the artist, lists a few of their songs and shows albums and singles as covers with a filter.
- **Search** finds songs, albums, artists and playlists in groups of ten and loads more on demand. It waits for a pause in typing, cancels the previous request and ignores answers from older queries.
- **Command palette** on `Ctrl+K` searches your cached library first and adds Spotify results when they arrive. `Up` and `Down` move, `Enter` plays or opens, `Ctrl+Enter` queues the highlighted song, and `Esc` closes and returns focus. It also runs commands: play, pause, next song, shuffle on or off, dark or light theme, follow the Windows theme, open settings, set up playback and sign out.
- **Where you left off:** volume, shuffle and repeat come back when you open the app, and the bar shows the last song, ready to go on from the same second. Signing out deletes the song and the remembered lists.
- **Now playing screen:** click the small cover in the player bar to open a card above the bottom-left corner with a larger cover, the song, the artist, the album and where it plays from. Click outside, click the cover or press `Esc` to close it. Drag the small cover up to open the full now playing screen; drag it down, click it again or press `Esc` to close it.
- **Player bar** shows artwork, title, artist, a save button for Liked Songs, previous, play/pause, next, a seek bar that jumps on release, shuffle and repeat controls, the queue button, mute and volume. The title opens the album and the artist opens their page. The devices button lists your Spotify Connect devices and moves the music to the one you pick. The device name appears only when Spotify reports a device other than Bloodify. Controls that Soloist cannot use are disabled.
- **Stream quality:** Settings and the now playing card and screen show the tier Soloist reports, such as Lossless · 24-bit, and name the device setting to change in the Spotify app when the tier is lower.
- **Covers:** covers are decoded for high-DPI screens: small covers at 192 px, cards and headers at 512 px and the large cover at 1024 px. Large covers use the larger copy in Spotify's image address when the API only offers 640 px and fall back to the API image when that copy is missing.
- **Keyboard shortcuts:** `Space` plays or pauses (it types a space in a text field), `Ctrl+Left` and `Ctrl+Right` change song, and `Ctrl+Up` and `Ctrl+Down` change volume.
- **Queue** shows the current song, previous songs and what is up next. Spotify shares up to 80 songs to come and has no way to reorder or remove them.
- **Settings** holds appearance (dark, light or follow Windows theme, start with Windows, close to tray), playback status and the stream quality Soloist reports, account sign-in and sign-out, your client ID, artwork cache usage with a clear button, the version and third-party notices. Signing out removes the cached library, artwork and saved Spotify sign-in.
- **Taskbar:** point at the Bloodify icon to get previous, play/pause, next and like under the preview. Right-click it for the same actions. Windows keeps those after you close the app, and then they open it.
- **Tray and media keys:** the tray icon names the current song. Its menu offers play/pause, next, previous, like, shuffle, open, quit and a sleep timer that pauses after 15, 30 or 60 minutes or when the song ends. A middle click on the icon plays or pauses. Closing the window hides it to the tray when **Close to tray** is on. Windows system media controls show the song, artist and artwork and respond to media keys. A second launch focuses the open window. Window size and position are restored against the monitors that exist.
- **App updates** run in the background in live mode. The app checks this repository's GitHub Releases once a day, accepts only a published release whose `update.json` verifies against the public key built into the app, and checks the installer's size and SHA-256. When an update is staged, the next launch installs it silently. A health probe confirms the new version started, and the helper restores the previous version if it did not. Draft releases and prereleases are never offered, and `--demo` never checks.

## Limits

- Windows 10 and 11 on x86-64 only.
- Spotify Premium is required. Bloodify checks the client ID format, not your subscription.
- Playback quality is chosen per device in the Spotify app, not in Bloodify. Settings and the now playing screen show the tier Soloist reports, and Spotify's Soloist can report a lower tier than the device setting asks for.
- Every person needs their own Spotify app registration and Soloist API key. A Personal app covers its owner and up to five added accounts.
- Soloist is not bundled. The app downloads Spotify's official Windows build from Spotify, checks its Authenticode signature, and keeps it in `%LOCALAPPDATA%\Bloodify`. Soloist builds expire 90 days after their build date. The app prepares a fresh build during the last 14 days and asks you to download one if a build expires.
- Not supported: podcasts, audiobooks, video, lyrics, downloads or offline playback, social features, recommendations and an equalizer.
- Spotify shares up to 80 queue items, and other apps cannot reorder or remove them.
- Spotify's Personal app quota limits total Web API requests per developer account and is not published. When it is used up, Bloodify pauses requests until the time Spotify gives, shows that time in a banner, and keeps it across restarts.
- Home keeps its last snapshot and redraws it on the next start without asking Spotify; stale sections refresh on their own interval. Read answers live in memory for five minutes. Your Library loads only the open tab, and hearts are checked only for the rows on screen and reused for the session. Liked songs still stay in memory only and are not written to the disk cache.
- Playing from Liked Songs queues up to 100 songs, because Spotify has no address for that list.
- Liked songs are kept in memory only and are not saved in the library cache.
- Soloist install progress is indeterminate because the download does not report a total size.
- The installer is unsigned, so Windows SmartScreen may warn you. There is no code-signing certificate yet.
- GitHub Actions CI runs on GitHub-hosted Windows runners. The release workflow has not run end to end yet.
- Live sign-in, real Soloist playback, the tray and media keys, installing and uninstalling, and the signed update and rollback path need a real PC, browser and Spotify account. The automated tests use demo and in-memory layers only.

## Licence

Bloodify is released under the [MIT licence](LICENSE). Bundled fonts and adapted third-party code keep their own licences in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Code signing policy

Free code signing is provided by [SignPath.io](https://about.signpath.io/), with a certificate from [SignPath Foundation](https://signpath.org/).

- Committers and reviewers: [Nil Parra](https://github.com/nilparra-dev).
- Approvers: [Nil Parra](https://github.com/nilparra-dev).
- Releases are built from this repository by its GitHub Actions workflow. Only those installers are submitted for signing, and each signing request needs manual approval.

## Development

Prerequisites:

- Blood 0.0.26, pinned in `workspace.blood`.
- Clang 16 or newer with `lld-link`.
- Visual Studio 2022 with the C++ desktop workload and a Windows 10 or 11 SDK.
- Inno Setup 6 to build the installer.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\toolchain.ps1
scripts\check.cmd        # blood check, lint, fixable-lint dry run and native tests
scripts\build.cmd        # builds build\Bloodify.exe and prints its path
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
```

`scripts\toolchain.ps1` finds or downloads Blood 0.0.26 into the gitignored `.toolchain\` folder, verifies its SHA-256 and loads the Visual Studio environment for native linking. It never installs a compiler or the C++ tools. `scripts\check.cmd` must pass before a commit.

`build\Bloodify.exe --timings` (with or without `--demo`) prints `timings:` lines for startup steps, slow frames and frame summaries. A normal run prints none.

`scripts\dev.cmd` builds the app, runs it with `--debug --timings` and keeps what it prints, crash messages included, in `build\dev.log`. Add `--demo` for the demo library.

The live app writes failures with their reason, sign-in and player setup steps and page names to `%LOCALAPPDATA%\Bloodify\bloodify.log`, up to 256 KiB. It never writes songs, playlists, searches, accounts, tokens or keys. A quota wait or long rate limit is logged with whether Spotify called it quota or rate limit and the local time requests resume. On exit it logs how many Spotify requests it made and how many answers came from its cache. `--debug` adds successful answers and prints the log; use `scripts\dev.cmd` to see it, because the program opens no console window. When the previous run crashed or was ended by force, the next one says so in its first line.

Tests are headless and run with `blood test --engine native` from `scripts\check.cmd`. The 128 tests cover token and state rules, parsing of Spotify responses and Soloist messages, storage and cache recovery, native Windows helpers, the updater's manifest and rollback rules, and the interface on demo data. They use no real network, clock, process or account.

Repository layout:

```text
apps/desktop/          the program: entry, text, shell and one folder per feature
apps/desktop/updates/  signed background app updates, probe and rollback helper
packages/music/        domain types, service contracts, in-memory layers and demo data
packages/design/       tokens, bundled fonts, icons and components
packages/spotify/      live Account and Catalog layers over the Spotify Web API
packages/soloist/      live Player layer for Soloist install, supervision and playback
packages/storage/      live Settings, LibraryCache and ArtworkStore layers
packages/windows_host/ live Windows system services, the only package with C sources
assets/                logo, app icon and bundled fonts with their licences
installer/             per-user Inno Setup script and build script
scripts/               toolchain, check and build
docs/                  architecture and release guide for maintainers
.github/workflows/     CI check and draft release workflow
```

More detail:

- [docs/architecture.md](docs/architecture.md): packages, service contracts, the background path and tests.
- [docs/releasing.md](docs/releasing.md): cutting a release, the installer, signed updates, rollback and manual publishing.
- [SECURITY.md](SECURITY.md): supported versions, private reports and how secrets are handled.
- [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md): notices for Switchblade, Inter, OpenMono and bundled Blood packages.
- [installer/README.md](installer/README.md) and [apps/desktop/updates/README.md](apps/desktop/updates/README.md): installer and updater details.

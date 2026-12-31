# Changelog

## [Unreleased]

### Changed

- Home draws its last recent plays, top songs, top artists and playlists from the disk snapshot without asking Spotify, and each section refreshes only when its own time is up. Answers from Spotify also stay in memory for five minutes, so returning to a playlist, album, artist, search or Home does not request the same page again. The log records the requests made and cache hits at exit.
- Your Library asks Spotify only for the tab you open, 50 rows at a time. Song rows check their heart only when they come on screen, and Bloodify remembers each check for the rest of the session, so scrolling a long playlist no longer sends a request for every loaded song.
- Clicking the small cover in the player bar opens a card above the bottom-left corner with a larger cover, the song, the artist, the album and where it plays from instead of taking over the window. Drag the cover up for the full now playing screen.
- Settings, the cover preview card and the now playing screen show the stream quality Soloist reports, such as Lossless · 24-bit, and point to the device's quality setting in the Spotify app when the tier is lower. The pairing step mentions choosing Lossless or Very high.
- Covers are decoded for the screen that shows them, up to 192 px in rows, 512 px in cards and headers and 1024 px for the large cover. Large cover requests move to the larger Spotify CDN copy (the original album or playlist upload when available) and fall back down the size chain when a copy is missing. The in-memory artwork cache holds 8 MiB.
- Bloodify rests when nothing happens. Open without music it uses close to no processor time, down from about 2% of one core, and wakes about 90 times a second instead of 370, most of them from Soloist.
- The window opens with its content in about 45 ms in the demo, down from about 105, and in about 60 ms with an account. A large cover cache no longer slows the start. Bloodify now draws it with the processor and only where something changes, so it needs no graphics driver or graphics memory. Scrolling uses more processor time than before, from a third of one core to two thirds in a window that fills a 1920 px screen, only while the list moves.
- Soloist runs without a hidden Windows console, which is one process and about 8 MB of reserved memory less.
- Lists of thousands of songs no longer hitch as more songs arrive.
- Songs that Spotify sends as their music video no longer delay Home on every start, because the cover found for them is remembered.
- Pages load sooner: Home is usually complete in about a third of a second instead of nearly a full one, because requests to Spotify keep their connection and run at the same time.
- Bloodify uses less memory: text no longer goes through ClearType, covers are kept at the size they are drawn, and what only the start needed goes back to Windows after ten seconds.

### Fixed

- Closing Bloodify while it is minimized no longer makes it forget where the window was.
- Opening Bloodify from the Start menu or the Explorer no longer shows a black console window beside it, and the app window appears sooner.
- When Spotify's Personal app quota is used up, Bloodify now says when requests will work again instead of leaving pages loading. The wait survives a restart, the log names the quota separately from a short rate limit, and pages fail at once instead of waiting hours.

## [0.1.0] - 2026-12-30

The first release of Bloodify, a native Windows desktop player for Spotify Premium written in Blood 0.0.26. This release is ready for supervised testing on a real Windows PC and Spotify account. Live sign-in, playback, the installer and the signed update path have not been exercised end to end yet, as noted below.

### Added

- Bloodify is released under the MIT licence.
- A guided first run that checks what you need, connects your Spotify account, turns on Soloist playback, pairs this device from the Spotify app and saves progress after each step. The account step supports your own Personal app registration and a client ID shared with you by the app's owner.
- Home with recently played songs and your playlists. Your Library lists playlists, saved albums, followed artists and liked songs with filtering and sorting.
- Playlist, album and liked songs pages with scrolling lists, artwork, multi-select, play from a song, saving, queueing, adding to playlists, copying links, playlist renaming, removing with Undo and reordering songs in playlists you own.
- Artist pages with albums, singles, follower counts and follow or unfollow.
- Search across songs, albums, artists and playlists, ten results per kind at a time with load more. A command palette on `Ctrl+K` searches your library first, then Spotify, and runs playback, theme, settings, setup and sign-out commands.
- Playback through Spotify's Soloist: player bar with artwork, save, transport, seek, shuffle, repeat, queue, device name and volume. The queue panel shows the current song, previous songs and up next.
- Keyboard shortcuts: `Space` for play and pause, `Ctrl+Left` and `Ctrl+Right` for previous and next, `Ctrl+Up` and `Ctrl+Down` for volume. Lists use `Enter` to play and dialogs close with `Esc`.
- Settings for dark, light and follow-Windows themes, start with Windows, close to tray, account sign-in and sign-out, client ID, artwork cache size and clearing, version and third-party notices.
- Tray menu with the current song and playback actions, Windows media controls and media keys, single-instance focus, window placement restore across monitors and DPI scales, and sleep and resume handling.
- A per-user installer with no administrator prompt, Start menu entries and an uninstaller that removes the app, Soloist and caches and asks before removing settings and saved sign-in. Silent uninstalls remove everything with `/REMOVEDATA=1`.
- Background app updates that check GitHub Releases daily, verify a signed `update.json` manifest with a public key built into the app, stage the installer, install on the next launch, probe the new version for health and roll back if it does not start.
- `--demo`, which runs the whole interface on an in-memory library with 40 invented playlists, including a 10,000-song playlist, without a network, account or app data. `--timings` prints startup and frame timings for measurement.

### Changed

- Home opens with shortcuts to the lists you played last, including playlists you have not saved. Recent songs sit beside the ones on repeat this month, followed by your top artists and your playlists.
- Playlists, albums and Liked Songs have column titles that sort the list, a filter, a shuffle button and the total length. Wide windows add the album and the day each song was added. Albums can be saved with a heart.
- The app opens where you left it: volume, shuffle, repeat and the last song at the same second. Before, the volume went back to the player's default every time.
- Home keeps its content on screen while it refreshes, and remembers the lists you played before Spotify's 50-song history.
- Artist pages have a play button, some of the artist's songs and their releases as covers with a filter for albums and singles.
- A devices button in the player bar moves the music to another of your Spotify devices and back.
- Names of playlists, albums and artists are larger on their pages.
- The app draws its own title bar with the Bloodify name, Back and Forward. The Windows accent colour no longer paints over the top of the window.
- The Spotify logo is gone from the sidebar. The sidebar has icons, and its sections line up with the page and the player bar.
- In the player bar, shuffle and repeat sit beside play, the elapsed and total times sit at each end of the seek bar, and volume is at the right edge. The device name shows only when music plays somewhere other than Bloodify.
- Song lists put the number before the cover, keep every row the same height and start on the same line as the page title. Album pages leave out the repeated cover.
- Your Library fits its filter, tabs and sorting in two lines. Settings puts each button beside the text it belongs to.
- Buttons have a hairline edge, a short shadow and, on the red ones, light at the top. They sink when pressed and spring back. Grey buttons have a clearer edge and change colour again while held, red ones run from a lighter top to a darker bottom and darken, buttons with text beside each other are the same height, larger buttons have more room around the text, and disabled ones look disabled in the dark theme. Switches and the selected tab slide, slider thumbs grow while held, and dialogs and the command palette rise into place.
- Settings groups its options in cards with icons. Every page has a header with a line under it.
- Tabs and the theme setting share one selector: a light track with the choice on a dark plate, sized to its labels.
- Search fields are a filled box with a magnifier and no edge until you type in them. A button or `Esc` empties them.
- Settings uses the whole width of the window, and Home shows more playlists per row in large windows.
- A Quick find field at the top of the sidebar opens the command palette.
- The command palette is one panel: the search line on top, a thin rule and the results below, with the letters that match in red. It grows and shrinks with its results and the search line stays in place.
- `--demo` draws covers for its invented albums and playlists.
- Bloodify has a new logo: a bone-coloured B with blood running down it. It is the app icon, and it shows on the welcome screen and in Settings.
- The icon beside the clock is Bloodify's own instead of the Windows default.
- You can approve the player from a phone, so Spotify does not have to be installed on it. Before, phones could not find PCs with many network adapters, such as those of VPNs and virtual machines.
- Bloodify keeps a log of failures and their reasons in `%LOCALAPPDATA%\Bloodify\bloodify.log`. It never names songs, playlists, searches or accounts.

### Fixed

- Playing a song in a playlist, an album or Liked Songs goes on with the songs after it. Before, only that song was sent to the player. This needs a new Spotify permission, so the app asks you to sign in once more.
- Covers no longer change to another song's after many of them have been shown.
- Home lists each recently played song once, even when you played it several times or from both a single and its album.
- The interface fills the window when the app opens at the size you left it. Before, it could stay small inside a larger invisible window and then save the wrong size.
- The queue shows up to 80 songs to come instead of 10.
- Artists no longer say "0 followers". Spotify does not share that number with personal apps.
- Soloist installs. Every install stopped after the download, because the app asked for a larger file limit than its own unzip step accepts.
- Pasting a client ID no longer opens the browser by itself. Sign-in starts when you select **Sign in with Spotify**.
- If Soloist does not start, the guide lets you paste a different API key. Before, a mistyped key left you stuck.
- The setup guide tells a failed install from a rejected key and shows the reason.
- The last setup step uses Spotify on this PC, with a button that opens it and a picture of the icon to click. Before, it gave steps for a phone that did not match what Spotify shows.
- The last setup step no longer shows "Something went wrong" on arrival or stays on "Starting Soloist".
- Setup steps stay still in windows at least 700 points tall instead of moving under the touchpad.
- Inter and OpenMono now load wherever the app is started from. Before, they loaded only from the repository folder, and an installed copy fell back to Segoe UI and Consolas.
- The update helper receives the path of the running app instead of an empty one.
- Clicking a button, slider or field no longer draws a blue or white outline around it. The outline shows only when moving with Tab.
- The window opens again at the size and position you left it. Before, they were never saved.
- The text cursor in search and other fields is as tall as the text instead of filling the field.
- Small text keeps its shape at 125% and 150% scale. Inter now comes in the exact weights of the design, with a finer cut for large titles.
- Edges are exactly one pixel wide at every scale.
- The heart keeps its shape when you save a song.
- Labels are centred in buttons and switches.
- Borders, hover fills and the dimmed background behind dialogs have the strength the design asks for.
- The last search result no longer covers the first section heading.
- Home shows the covers of recently played songs when many arrive at once.
- Long playlists no longer shift while songs load, and columns no longer run under the open queue.

### Security

- Spotify tokens are stored only in Windows Credential Manager and are never logged or written to files.
- The Soloist API key is passed to Soloist on standard input and is not kept by Bloodify.
- HTTPS, SHA-256, random bytes and ECDSA P-256 verification use Windows APIs instead of Blood's TLS and cryptography.
- The Soloist download comes only from Spotify's HTTPS host with redirects disabled and must carry a valid Authenticode signature from Spotify AB.
- The diagnostic log is size-limited and redacts tokens, keys, URLs and email addresses.

### Testing and known limits

- The 128 automated tests pass on Windows. They cover parsing, storage, protocol, update policy and the interface on demo data. Live sign-in with a real Spotify account, real Soloist playback, the tray and media keys, a clean install and uninstall, and a published signed update with rollback still need testing on a real PC and account.
- Windows 10 and 11 on x86-64 only. Spotify Premium is required. Every user needs their own Personal app client ID and Soloist API key. One Personal app covers its owner and up to five added accounts.
- Soloist is downloaded from Spotify, not bundled. Its builds expire 90 days after their build date, and the app refreshes them during the last 14 days or asks you to download a new one. Install progress is indeterminate.
- Not included: podcasts, audiobooks, video, lyrics, downloads or offline playback, social features, recommendations and an equalizer.
- Spotify shares up to 80 queue items, and the queue cannot change their order. Liked songs are kept in memory only.
- The installer and app are unsigned, so Windows SmartScreen may warn you. CI runs on GitHub-hosted Windows runners; the release workflow has not been run end to end.

Bloodify is not made or endorsed by Spotify.

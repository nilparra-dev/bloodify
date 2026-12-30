# Changelog

## [1.0.0] - 2026-12-30

The first release of Bloodify, a native Windows desktop player for Spotify Premium written in Blood 0.0.26. This release is ready for supervised testing on a real Windows PC and Spotify account. Live sign-in, playback, the installer and the signed update path have not been exercised end to end yet, as noted below.

### Added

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

### Security

- Spotify tokens are stored only in Windows Credential Manager and are never logged or written to files.
- The Soloist API key is passed to Soloist on standard input and is not kept by Bloodify.
- HTTPS, SHA-256, random bytes and ECDSA P-256 verification use Windows APIs instead of Blood's TLS and cryptography.
- The Soloist download comes only from Spotify's HTTPS host with redirects disabled and must carry a valid Authenticode signature from Spotify AB.
- The diagnostic log is size-limited and redacts tokens, keys, URLs and email addresses.

### Testing and known limits

- The 104 automated tests pass on Windows. They cover parsing, storage, protocol, update policy and the interface on demo data. Live sign-in with a real Spotify account, real Soloist playback, the tray and media keys, a clean install and uninstall, and a published signed update with rollback still need testing on a real PC and account.
- Windows 10 and 11 on x86-64 only. Spotify Premium is required. Every user needs their own Personal app client ID and Soloist API key. One Personal app covers its owner and up to five added accounts.
- Soloist is downloaded from Spotify, not bundled. Its builds expire 90 days after their build date, and the app refreshes them during the last 14 days or asks you to download a new one. Install progress is indeterminate.
- Not included: podcasts, audiobooks, video, lyrics, downloads or offline playback, social features, recommendations and an equalizer.
- Spotify shares only the next 10 queue items, so the queue cannot show more or change the order. Liked songs are kept in memory only.
- The installer and app are unsigned, so Windows SmartScreen may warn you. GitHub Actions CI and release workflows are blocked on this account until billing is fixed. There is no licence file yet.

Bloodify is not made or endorsed by Spotify.

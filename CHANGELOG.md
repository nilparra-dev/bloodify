# Changelog

## [Unreleased]

### Changed

- Bloodify reserves about 23 MB less memory: 99.5 MB with Soloist, from 123.
- Home loads the covers of your playlists as you reach them, so it takes less memory until then.

## [0.1.0] - 2026-12-31

The first version.

### Added

- Playback of your Spotify Premium library through Soloist, Spotify's official player, up to lossless quality.
- A setup guide that connects your account, installs Soloist and approves the player from this PC or a phone.
- Home, with the lists you played last, recent songs, the ones you repeat most, your top artists and your playlists.
- Your Library, with playlists, albums, artists and liked songs, a filter and sorting.
- Playlist, album, liked songs and artist pages. Lists sort by column, filter and play on from the song you choose. You can edit your own playlists and undo a removal.
- Search for songs, albums, artists and playlists, and a command palette on `Ctrl+K`.
- A player bar with a seek bar, shuffle, repeat, volume, the queue and your other Spotify devices, and a now playing screen with the cover in large.
- Media keys, Windows media controls, taskbar buttons and a tray menu with a sleep timer.
- Dark and light themes, or the one Windows uses.
- English and Spanish. The app follows the language of Windows, and Settings can change it.
- The app opens where you left it: song, second, volume, shuffle, repeat and window position.
- An installer that needs no administrator rights and says what it will do first.
- Signed updates that install on their own and go back to the previous version if the new one doesn't start. Settings has a button to look for one now and shows what changed.
- `--demo`, which opens an invented library without a network or an account.

### Security

- The Spotify sign-in is kept only in Windows Credential Manager. Bloodify never keeps the Soloist key.
- Soloist is downloaded only from Spotify and must carry Spotify's signature.
- The log never names songs, playlists, searches or accounts.

### Known limits

- The installer is not signed, so Windows SmartScreen may warn you.
- Podcasts, audiobooks, video, lyrics and downloads are not supported.

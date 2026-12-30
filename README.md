# Bloodify

Bloodify is a native Windows desktop player for Spotify Premium, written in Blood 0.0.26. It opens a window with a library sidebar, a content panel and a player bar. The live packages for Spotify, Soloist, storage and Windows services exist, but the app shell is not wired to them yet, so the app currently runs on an in-memory demo library.

## What it needs

- Windows 10 or 11 on x86-64.
- Blood 0.0.26, Clang 16 or newer with `lld-link`, and Visual Studio 2022 with the C++ desktop workload and a Windows 10 or 11 SDK. `scripts\toolchain.ps1` finds them (or downloads Blood 0.0.26 into `.toolchain\`) and says what to install when something is missing.
- For the finished product: a Spotify Premium account, a Spotify developer app registration (client ID) and a Soloist API key. Demo mode needs none of these.

## Run the demo

```powershell
scripts\build.cmd
build\Bloodify.exe --demo
```

Without `--demo` the app prints that live services are not connected and exits with a non-zero status. It does not fake them.

`--demo` provides the twelve in-memory layers from `packages/music`: account, catalog, player, preferences, library cache, artwork store, HTTP, secrets, hashing, processes, archives and desktop. No network, credentials or disk files are used. The sidebar lists 40 invented playlists. Open "The Long Haul: 10,000 Songs" and scroll it; the list is drawn with `v.list`, so only the visible rows enter the frame. The player bar starts paused on a demo song and answers play, pause, previous and next in memory. `Ctrl+K` opens the command palette placeholder and `Queue` toggles the queue panel.

All other pages are empty states until their feature folders are filled.

## Check and build

```powershell
scripts\check.cmd        # blood check, blood lint, fixable-lint dry run, native blood test
scripts\build.cmd        # builds build\Bloodify.exe and prints its path
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\toolchain.ps1
```

`scripts\toolchain.ps1` copies an installed Blood 0.0.26 or downloads the Windows archive from GitHub, verifies its SHA-256 (`99ce754484151e748bb0a02d67c5e2889c25ba56f1b1a805a28bc4d96d3f3cbb`), and extracts it into the gitignored `.toolchain\` folder. It then finds Clang 16 or newer and the Visual Studio C++ tools (through `vswhere` or the standard Visual Studio 2022 folders) and loads the vcvars64 environment so native linking works. It never installs a compiler or the C++ tools.

CI runs `scripts\check.ps1` on `windows-latest` for every push and pull request.

## Layout

```text
apps/desktop/          the program: entry, text, shell and one folder per feature
packages/music/        domain types, service contracts, in-memory layers and demo data
packages/design/       tokens, bundled fonts, icons and components
packages/spotify/      live Account and Catalog layers over the Spotify Web API
packages/soloist/      live Player layer for Soloist install, supervision and playback
packages/storage/      live Settings, LibraryCache and ArtworkStore layers
packages/windows_host/ live Windows system services, the only package with C sources
scripts/               toolchain, check and build
docs/architecture.md   packages, contracts, the background path and tests
THIRD-PARTY-NOTICES.md notices for Switchblade, fonts and bundled Blood packages
```

## Limits today

- The app still runs only in demo mode (`--demo`). The live layers exist, but the shell is not connected to them yet, so without `--demo` the app prints a message and exits.
- Sign-in, playback through Soloist, search and the library pages are not connected in the app yet.
- Artwork and the bundled fonts are not drawn or loaded by the shell yet; song rows use the compact 36 px height without artwork.
- Transport buttons show text labels until the shell uses the design kit and icon set.
- The repository has no licence file yet.

Bloodify is not made or endorsed by Spotify.

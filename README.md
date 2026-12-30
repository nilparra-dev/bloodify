# Bloodify

Bloodify is a native Windows desktop player for Spotify Premium, written in Blood 0.0.26. It opens a window with a library sidebar, a home page for recently played songs and your playlists, a content panel, a player bar and a settings page. It runs on the live Spotify, Soloist, storage and Windows layers, or on the in-memory demo library with `--demo`.

## What it needs

- Windows 10 or 11 on x86-64.
- Blood 0.0.26, Clang 16 or newer with `lld-link`, and Visual Studio 2022 with the C++ desktop workload and a Windows 10 or 11 SDK. `scripts\toolchain.ps1` finds them (or downloads Blood 0.0.26 into `.toolchain\`) and says what to install when something is missing.
- For live mode: a Spotify Premium account, your own Spotify developer app registration (client ID), and your own Soloist API key. Demo mode needs none of these.

Bloodify is not made or endorsed by Spotify.

## Run it live

```powershell
scripts\build.cmd
build\Bloodify.exe
```

Soloist is not bundled. The app downloads Spotify's official Windows build on the user's PC and accepts it only when its host and Authenticode signature verify.

First run:

1. Open Settings or Set Up Playback and paste your client ID from the Spotify developer dashboard. Register `http://127.0.0.1:8989/callback` on the app; the app checks the client ID has 32 hexadecimal characters before saving it.
2. Sign in. The app opens the Spotify authorize page in your browser and catches the callback on `127.0.0.1`.
3. Open Set Up Playback, paste your Soloist API key from `https://developer.spotify.com/dashboard/soloist`, and pick the Bloodify device in the Spotify app to pair.

The client ID and Soloist key are personal. One Spotify registration works for its owner and up to five invited accounts, so every other user brings their own client ID and key.

The app looks for `assets\fonts` in the current directory, next to `Bloodify.exe`, or one folder above it (the repository root when running from `build\`). Copy `assets\fonts` next to the executable in any packaged build. If the font files are missing, the app falls back to Segoe UI and Consolas.

## Run the demo

```powershell
build\Bloodify.exe --demo
```

`--demo` provides the twelve in-memory layers from `packages/music`: account, catalog, player, preferences, library cache, artwork store, HTTP, secrets, hashing, processes, archives and desktop. No network, credentials or app data files are used, and the updater does not check or touch its files. The sidebar lists 40 invented playlists, Home shows demo recently played songs and playlists, the player bar starts paused on a demo song and answers play, pause, previous and next in memory. `Ctrl+K` opens the command palette and `Queue` toggles the queue panel.

## Install, updates and releases

`installer\build-installer.ps1` builds a per-user Inno Setup installer into `build\installer\Bloodify-<version>-setup.exe` without administrator rights. It installs `Bloodify.exe`, `assets\fonts`, `app.ico`, notices and the Start menu entries under `%LOCALAPPDATA%\Programs\Bloodify`; user data stays in `%LOCALAPPDATA%\Bloodify`. Uninstalling keeps settings and update state unless it is run with `/VERYSILENT /REMOVEDATA=1`. Optional code signing uses `BLOODIFY_SIGN_CERT_PFX` and `BLOODIFY_SIGN_CERT_PASSWORD`, or `BLOODIFY_SIGNTOOL_CMD`; without a certificate Windows SmartScreen may warn users.

In live mode the app checks the repository's GitHub Releases once a day, also while the window sits idle. It accepts an update only when `update.json` verifies against the public key in `apps\desktop\updates\public_key.blood`, the installer URL is an HTTPS download from this repository's releases, and the installer matches the manifest's size and SHA-256. A verified installer is staged in `%LOCALAPPDATA%\Bloodify\updates\staging` and applied on the next launch by a detached PowerShell helper that runs the installer silently, launches `Bloodify.exe --update-probe` to confirm the new version starts, and rolls back to the previous version if it does not. Demo mode never checks for updates. The private signing key stays outside the repository at `C:\dev\bloodify-secrets\update-signing-key.pem`; the release workflow reads it from the `UPDATE_SIGNING_KEY_PEM` GitHub secret and checks that it matches the built-in public key.

To cut a release, bump `VERSION` in `packages\music\product.blood` and `version` in `apps\desktop\package.blood`, commit, and push a `vX.Y.Z` tag (or run the Release workflow manually). The workflow runs the check and build, builds and optionally signs the installer, signs `update.json`, and creates a **draft** GitHub Release with the installer, `update.json` and `update.json.sig`. Review the draft and publish it; drafts and prereleases are ignored by the updater. See `installer\README.md` and `apps\desktop\updates\README.md`.

## Check and build

```powershell
scripts\check.cmd        # blood check, blood lint, fixable-lint dry run, native blood test
scripts\build.cmd        # builds build\Bloodify.exe and prints its path
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\toolchain.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
```

`scripts\toolchain.ps1` copies an installed Blood 0.0.26 or downloads the Windows archive from GitHub, verifies its SHA-256 (`99ce754484151e748bb0a02d67c5e2889c25ba56f1b1a805a28bc4d96d3f3cbb`), and extracts it into the gitignored `.toolchain\` folder. It then finds Clang 16 or newer and the Visual Studio C++ tools (through `vswhere` or the standard Visual Studio 2022 folders) and loads the vcvars64 environment so native linking works. It never installs a compiler or the C++ tools.

`build\Bloodify.exe --timings` (with or without `--demo`) prints `timings:` lines for startup steps, slow frames and frame summaries; a normal run prints none.

CI runs `scripts\check.ps1` on `windows-latest` for every push and pull request.

## Layout

```text
apps/desktop/          the program: entry, text, shell and one folder per feature
apps/desktop/updates/  signed background app updates, probe and rollback helper
packages/music/        domain types, service contracts, in-memory layers and demo data
packages/design/       tokens, bundled fonts, icons and components
packages/spotify/      live Account and Catalog layers over the Spotify Web API
packages/soloist/      live Player layer for Soloist install, supervision and playback
packages/storage/      live Settings, LibraryCache and ArtworkStore layers
packages/windows_host/ live Windows system services, the only package with C sources
assets/fonts/          Inter and OpenMono files with their licences
installer/             per-user Inno Setup script and build script
.github/workflows/     CI check and draft release workflow
scripts/               toolchain, check and build
docs/architecture.md   packages, contracts, the background path and tests
THIRD-PARTY-NOTICES.md notices for Switchblade, fonts and bundled Blood packages
```

## Limits today

- Live mode has not been run against a real Spotify account, browser sign-in or Soloist process in the automated tests. Those need a real person on a real PC.
- The tray icon, media keys, system media controls, close to tray, start with Windows, window placement and single instance handling are wired into the shell and need a real desktop session to be verified.
- Updates, the release workflow and the installer rollback path have not been exercised against a published GitHub Release or a real Windows install. GitHub Actions billing is currently blocked on this account, and without a code-signing certificate Windows SmartScreen may warn users.
- Podcasts, audiobooks, video, lyrics, downloads and an equalizer are out of scope for 1.0.
- The repository has no licence file yet.

<div align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo/name-dark.png">
    <img alt="Bloodify" src="assets/logo/name-light.png" width="400">
  </picture>
</div>

Bloodify is a native Windows player for Spotify Premium, written in [Blood](https://github.com/anomalyco/blood). It has your playlists, albums, liked songs and artists, with search, a queue, media keys and a command palette on `Ctrl+K`.

Bloodify is not made or endorsed by Spotify or by the makers of Blood.

<img src="assets/screenshot.png" alt="Bloodify's Home in the dark theme, with its demo library">

| Open, without music | Bloodify 0.1.1 | Spotify 1.3.14 |
|---|---|---|
| Window has content | 67 ms | 1,676 ms |
| RAM | 52 MB | 783 MB |
| Installed size, with Soloist | 34 MB | 460 MB |

[Benchmarks](docs/benchmarks.md) has the method, the numbers with music and two other clients, including where Bloodify does not win.

## What you need

- Windows 10 or 11, 64-bit (x86-64).
- Spotify Premium.
- A free Spotify developer app and a Soloist API key, both your own. Soloist is Spotify's official player without a window, and Bloodify uses it to play music. The app guides you through creating both.

## Install

Download the installer from the [latest release](https://github.com/nilparra-dev/bloodify/releases/latest) and open it. It installs for your user, without administrator rights, and Bloodify keeps itself up to date.

The installer is not signed, so Windows SmartScreen may warn you. The release page says how to check that GitHub built your download from this code.

[Using Bloodify](docs/using-bloodify.md) covers the setup, the shortcuts and what each part does.

## Build it yourself

You need Clang 16 or newer with `lld-link`, Visual Studio 2022 with the C++ desktop workload and a Windows SDK. The installer also needs [Inno Setup 6](https://jrsoftware.org/isinfo.php). The scripts download Blood 0.0.26.

```powershell
scripts\build.cmd
build\Bloodify.exe --demo
```

`--demo` opens an invented library, with no account or network. Without it, Bloodify opens the setup guide.

To install it for your user, without administrator rights:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
```

The installer is saved in `build\installer`.

## Limits

- It does not play podcasts, audiobooks or video, and has no lyrics, downloads or offline mode.
- You choose the sound quality in the Spotify app, not in Bloodify.
- Spotify limits how many requests each developer app can make. When the limit is used up, Bloodify says when it can continue.
- Soloist is downloaded from Spotify on your PC. Each version expires after 90 days, and Bloodify replaces it before then.

## Privacy

Bloodify talks to Spotify, and to GitHub once a day to look for updates. Your sign-in is kept in Windows Credential Manager. The log stays on your PC and never names songs, searches or accounts. [SECURITY.md](SECURITY.md) has the details and how to report a problem.

## Development

```powershell
scripts\check.cmd    # types, linter and tests
scripts\dev.cmd      # builds, runs and saves the output in build\dev.log
```

- [AGENTS.md](AGENTS.md): the rules for changing the code.
- [docs/architecture.md](docs/architecture.md): how the parts fit together.
- [docs/releasing.md](docs/releasing.md): how to publish a version.
- [site/README.md](site/README.md): the website.

## Licence

[MIT](LICENSE). Fonts and adapted code keep their own licences, listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

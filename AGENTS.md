# Bloodify

A native Windows player for Spotify Premium, written in Blood 0.0.26. Read [docs/architecture.md](docs/architecture.md) before changing a contract, a live layer or the shell.

## Layout

| Path | Holds |
|---|---|
| `packages/music` | Domain types, service contracts, in-memory layers, demo data and `product.blood`. No I/O |
| `packages/design` | Tokens, fonts, icons and components |
| `packages/spotify` | Sign-in and the Spotify Web API |
| `packages/soloist` | Playback through Soloist: install, process and WebSocket |
| `packages/storage` | Settings, library cache, covers and log |
| `packages/windows_host` | Everything that calls Windows. The only package with C code |
| `apps/desktop` | The program: `shell`, one folder per feature and `updates`. Its rules are in [apps/desktop/AGENTS.md](apps/desktop/AGENTS.md) |
| `vendor` | Our changed copy of Blood's `ui` packages. See `vendor/README.md` |
| `installer`, `scripts`, `assets` | Installer, build and check scripts, logo and fonts |
| `site` | The website, a workspace of its own. `scripts\check.cmd` does not cover it, so run `site\build.ps1`. See `site/README.md` |

## Commands

```powershell
scripts\check.cmd        # types, linter and tests. Run it before every commit
scripts\build.cmd        # builds build\Bloodify.exe
scripts\dev.cmd          # builds, runs and saves the output in build\dev.log
scripts\measure.ps1      # start time, memory and processor use
scripts\measure.ps1 -Scroll  # processor use of a moving list, in the demo
scripts\compare.ps1      # the same, beside other Spotify clients
```

- Don't launch the app, take screenshots or run `dev`, `measure` or `compare` unless asked. They open and close programs and use a real Spotify account.
- To investigate a failure, read `%LOCALAPPDATA%\Bloodify\bloodify.log` and `build\dev.log` first.

## Blood

- Blood is pre-alpha and is not Rust. Read `blood guide language` before writing a form you haven't seen in this repository.
- Run `blood pkg search` and `blood map --sig` before writing a helper that may already exist.
- Write `pub` or `priv` on every top-level item. `let` is already mutable. Comments are `//` and `///`, never `/* */`.

## Packages

- Packages depend on `music` and never on each other. Only `apps/desktop` joins them. `design` also uses `ui`.
- `music` and `design` keep `caps: []`. Any other package declares the fewest capabilities it needs, and `apps/desktop/package.blood` grants the same ones.
- Name, version, IDs and URLs live only in `packages/music/product.blood`. `VERSION` must match `apps/desktop/package.blood`.
- A contract change is its own commit, with its callers, in-memory layer and tests.
- Every public type and service in `music` has a `///` comment.
- Use Windows for HTTPS, hashing, random bytes and signatures, through `windows_host`. Blood's own cryptography only serves tests and the demo.
- List each change to `vendor` in `vendor/README.md` and give it its own commit, so it can be applied again on a new Blood release.

## Services

- Calls answer later, through `poll(max)`. Pass the page's owner to every call, so leaving the page cancels its requests.
- Queues, caches and logs always have a limit.
- Work that finishes in the background calls `music.Wake.notify()`. Without it the answer waits up to a second for the next timer.
- Failures are `music.Problem` values with a short `detail`. Never put a song, playlist, search, account, token or key in a `detail` or a log line.
- Don't retry a Spotify `429` early or hide it. `QuotaExhausted` can last hours and survives a restart.
- Ask Spotify only for what is on screen: the open tab, and hearts for visible rows. Requests per app are limited.
- Changing `OAUTH_SCOPES` makes everyone sign in again.
- Reject any Soloist download without a valid signature from Spotify (`product.SOLOIST_REQUIRES_SIGNATURE`).

## Tests

- Before adding a test, name the failure it prevents. Extend an existing test when you can.
- No network, real clock, sleeps or accounts. Use `music.memory.Demo` and headless scenes.
- Live sign-in, playback, the tray and the installer need a real PC. Say so when a change affects them and wasn't tried.

## Commits

- `type(scope): summary`, imperative, lowercase, about 70 characters. Never credit an AI tool.
- Update the docs in the same commit as the behaviour, and `CHANGELOG.md` when users notice it.
- Text is short and plain. Docs say what is true now, not who decided it or when.
- Add third-party code or fonts to `THIRD-PARTY-NOTICES.md`.

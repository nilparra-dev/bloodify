# updates

Background app updates for Bloodify. It checks the repository's GitHub Releases once a day, accepts only a release whose `update.json` manifest verifies with the public key compiled into the app, downloads the installer to `%LOCALAPPDATA%\Bloodify\updates`, and installs it on restart through a detached PowerShell helper with a startup health probe and rollback. App updates are independent of Soloist updates.

The folder is a chrome feature (`State`, `Msg`, `on`) plus a small transport service. It compiles inside `apps/desktop` and the shell wires it as `App.updates` and `desktop.Msg.Updates`. The wiring section below records that surface for maintainers.

## Files

| File | Holds |
|---|---|
| `updates.blood` | `State`, `Msg`, `Phase`, `State.new()`, `on`, `take_settled()`, the check/download/signature state machine and staging |
| `transport.blood` | `Transport` service and `Transport.Live` layer: one bounded `music.Http` GET at a time, channel owned by the layer |
| `model.blood` | Semantic version parsing and ordering, release feed and manifest parsing, URL allowlist, signature decoding, daily gate |
| `store.blood` | Paths, bounded JSON files, atomic writes, pending marker validation |
| `apply.blood` | `--update-probe`, `mark_healthy()`, startup apply, helper arguments, detached helper launch and the PowerShell helper |
| `public_key.blood` | 65-byte uncompressed SEC1 P-256 public key for update manifests |
| `updates_tests.blood` | Headless tests with scripted transport and hashing layers, MemFs, a test clock and no process launch |

## Flow

```text
Tick (shell pump, once a day, live mode)
  -> GET product.RELEASES_URL (max 512 KiB, 15 s)
  -> pick newest release with draft=false, prerelease=false and update.json + update.json.sig assets
  -> GET update.json (max 64 KiB, 15 s)
  -> GET update.json.sig (max 4 KiB, 15 s)
  -> decode 64-byte signature; Hashing.verify_p256_sha256(SIGNING_PUBLIC_KEY, manifest bytes, signature)
  -> parse manifest: semver version, allowed https installer_url, sha256 hex, optional size_bytes/notes/minimum_version
  -> require version > product.VERSION and current version >= minimum_version
  -> GET installer (max size_bytes or 64 MiB, 120 s)
  -> check length and Hashing.sha256(installer) == manifest sha256
  -> write staging\Bloodify-Setup-<version>.exe and updates\pending.json
  -> on restart or next launch: verify staged file, launch detached helper, exit
  -> helper: wait old pid, recheck staged SHA-256, save rollback copy, silent install, launch --update-probe,
             wait for healthy marker with the new version
     healthy -> promote installer backup, clear markers/backups/script, open app
     failed  -> rerun previous installer or restore previous exe, clear pending marker, relaunch app
```

Every GET is issued on the shell owner (`ctx.owner`) through `Transport.Live` with `music.Http.send`, so it runs off the interface thread. `Outcome.requested(1)` counts each GET. The shell pump sends `updates.Msg.Tick`. The answer is read with a non-blocking `Transport.poll()` on a later tick; `take_settled()` reports how many requests just finished so the shell can complete its in-flight entries.

Rejections (bad signature, URL outside this repository's releases, bad manifest, non-newer version, size mismatch, checksum mismatch) end in `Phase.Rejected { detail }` or `Phase.UpToDate`, never write `pending.json` or a staged installer, and are recorded in `updates.json` with a short detail. Network and HTTP failures end in `Phase.Failed { detail }` and are retried on the next daily check.

## Manifest and signature

`update.json` is UTF-8 JSON:

```json
{
  "version": "1.1.0",
  "installer_url": "https://github.com/nilparra-dev/bloodify/releases/download/v1.1.0/Bloodify-Setup-1.1.0.exe",
  "sha256": "64 lowercase hex digits of the installer",
  "size_bytes": 12345678,
  "notes": "Optional release notes.",
  "minimum_version": "1.0.0"
}
```

Required fields are `version`, `installer_url` and `sha256`. `size_bytes`, `notes` and `minimum_version` are optional; when present they are validated (`size_bytes` in `1..=64 MiB`, `minimum_version` a semantic version no newer than `version`). Unknown fields are ignored.

`update.json.sig` is the exact 64-byte raw IEEE P1363 `r || s` ECDSA P-256 SHA-256 signature over the exact bytes of `update.json`, encoded as 128 hex characters or standard base64. The parser also accepts surrounding whitespace. The signature is checked before the manifest is parsed, and no key or signature is logged.

`installer_url` must start with `https://github.com/nilparra-dev/bloodify/releases/download/` (derived from `music.product.RELEASES_URL`), contain only ASCII letters, digits, `-._~/`, no `..`, no empty path segment, and end in an asset name. Release asset URLs from the GitHub API get the same check.

## Keys

- **Public key:** `public_key.blood` holds the 65-byte uncompressed point (`0x04 || X || Y`) compiled into the app. The release workflow checks that the signing key secret produces this exact public key.
- **Private key:** kept outside the repository in the owner's secret store. It is a PKCS#8 P-256 PEM. Never commit it, paste it into a prompt, or write it into a log.
- **GitHub secret:** `UPDATE_SIGNING_KEY_PEM` holds the PEM contents. The workflow fails when it is missing and when it does not match the public key compiled into the commit being built. Rotating the key before a published release means updating `public_key.blood`, replacing the secret and removing the old key from the owner's secret store. Rotating it after a public release needs a bridge release whose app embeds the new public key but whose manifest is signed with the old key, so existing installs accept it. The current workflow refuses that combination and the bridge release has to be signed by hand; see `docs/releasing.md`.
- **Code signing (optional):** `WINDOWS_CODESIGN_PFX_BASE64` and `WINDOWS_CODESIGN_PFX_PASSWORD` sign the installer with `signtool`. Without them the workflow skips signing and SmartScreen may warn users.

The generated release signature can be base64 or hex; the in-app parser accepts both.

## Local files

Everything is under `%LOCALAPPDATA%\Bloodify`:

| File | Purpose |
|---|---|
| `updates.json` | Last check time in Unix milliseconds, last status, available/staged version, short detail. At most 4 KiB; damaged or oversized reads as empty |
| `updates\pending.json` | Pending marker: `version`, `previous_version`, `installer_path`, `sha256`, `size_bytes`, `staged_ms`. Validated on read: semver versions, 64 hex sha256, size in range, installer directly inside `updates\staging` |
| `updates\staging\Bloodify-Setup-<version>.exe` | Downloaded installer, written atomically only after the checksum matches |
| `updates\healthy.json` | Probe health marker: `{"version":"<current version>"}` |
| `updates\apply-result.json` | Helper outcome (`healthy`, `rolled_back`, `failed`), read and removed on the next boot |
| `updates\apply-update.ps1` | Generated helper script, ASCII only, paths passed as arguments, deleted by the helper |
| `updates\current-installer.exe` | Installer of the currently installed version, promoted after a healthy update for the next rollback |
| `updates\backup\Bloodify.exe` | Copy of the previous executable when no previous installer is available yet (first update) |

## Applying and rollback

`apply_pending_on_startup()` runs before the window opens. It returns `.None` at once when `pending.json` does not exist; otherwise it validates the pending marker, rechecks the staged file's size and SHA-256, writes the helper script and launches `powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File updates\apply-update.ps1 ...` with `std.sys.spawn_io` and `detached: true`. It returns `.Some(0)` so main exits without opening the UI; the helper waits for the old process id, rechecks the staged installer's SHA-256 again before running it, installs and opens the new app.

`Msg.ApplyNow` does the same for a running app when the latest playback snapshot is not `Playing`. While `Playing` it only moves to `Phase.Deferred`; the pending marker stays and the next launch applies it before playback starts. Soloist is stopped by the shell's normal quit path and is not otherwise touched.

The helper:

1. waits up to 20 s for the old process to exit;
2. rechecks the staged installer's SHA-256 against the manifest; on mismatch it writes `failed`, clears pending/healthy/staged files and itself, and exits 1;
3. uses `updates\current-installer.exe` as the rollback installer when it exists, otherwise copies the running executable to `updates\backup\Bloodify.exe`;
4. clears a stale `healthy.json` and runs the staged installer with `/VERYSILENT /NORESTART /SUPPRESSMSGBOXES /CLOSEAPPLICATIONS`;
5. starts `%LOCALAPPDATA%\Programs\Bloodify\Bloodify.exe --update-probe` (falling back to the current executable path if missing) and waits up to 45 s for `healthy.json` whose `version` matches the new version. A probe that exits, even with code 0, does not count as healthy; after the marker appears, the probe exits or the deadline passes, the helper waits up to 5 s and stops the probe;
6. on health, copies the staged installer to `current-installer.exe`, writes `healthy` to `apply-result.json`, removes pending/healthy/backup/staged files and itself, and opens the installed app;
7. on failure, stops the probe, reruns the previous installer silently (or restores the copied executable), writes `rolled_back` (even when the restore itself fails, with the detail `rollback failed`), clears pending/healthy/staged files, deletes itself and relaunches the restored app (or the current executable when the restore failed). `boot` turns that result into `Phase.RolledBack`.

The probe process writes `healthy.json` from `mark_healthy()` in `--update-probe` mode and returns 0 without opening a window. Main also calls `mark_healthy()` once after the first healthy normal launch turn.

The installer places the app at `%LOCALAPPDATA%\Programs\Bloodify\Bloodify.exe` and `assets\fonts` next to it, matching `installed_exe_path()` in `apply.blood`. If it chooses another folder, change `installed_exe_path()` and the installer together. Update state lives in `%LOCALAPPDATA%\Bloodify`; the uninstaller keeps it when settings are kept and removes it with `/REMOVEDATA=1`.

## Shell wiring

These are the only edits needed outside this folder.

`apps/desktop/shell/message.blood`:

```blood
pub enum Msg {
    // ...
    Updates(desktop.updates.Msg)
}
```

`apps/desktop/main.blood`, at the top of `main` before the demo/live branch:

```blood
if desktop.updates.is_update_probe() {
    provide { std.sys.Host } {
        let _ = desktop.updates.mark_healthy()
    }
    return 0u8
}
```

In the live `provide` block add `desktop.updates.Transport.Live` and wrap the `desktop.shell.launch_with_timings(true, timings, started_ns)` call:

```blood
match desktop.updates.apply_pending_on_startup() {
    .Some(code) => code
    .None => desktop.shell.launch_with_timings(true, timings, started_ns)
}
```

In the demo `provide` block add `desktop.updates.Transport.Live` so the feature has its transport in demo and tests. Demo messages skip the disk boot and ticks return early without network or file writes.

`apps/desktop/shell/app.blood`:

- add `pub updates: desktop.updates.State` to `App` and `updates: desktop.updates.State.new()` to `App.new_for`;
- add `desktop.updates.Transport, music.Hashing, std.sys.Clock, std.sys.Process` to the `needs` rows of `update` and its callers (`launch` and the test helpers that call `update`), and the matching layers to `launch`'s root providers (`std.sys.Host` already provides `std.sys.Clock` and `std.sys.Process`, `windows_host.Hashing.Cng` provides `music.Hashing` and `windows_host.Http.WinHttp` provides `music.Http`); add `.Process` to the `caps` of `apps/desktop/package.blood` because the updater spawns the helper and probe process;
- add one match arm in `update`:

```blood
.Updates(m) => {
    let o = desktop.updates.on(mut s.updates, move m, shell_ctx, mut cmds)
    let settled = s.updates.take_settled()
    let done = 0u64
    while done < settled {
        s.background.complete(music.RequestId { raw: 0u64, owner: shell_ctx.owner })
        done += 1u64
    }
    finish(mut s, shell_ctx.owner, o, mut cmds)
}
```

- in the `.Pump` arm send `cmds.send(desktop.Msg.Updates(desktop.updates.Msg.Tick))` when `updates_tick_due(s)` allows it, so a hidden idle window does not rerun the daily gate;
- in `declare`, declare `sh.every("updates", std.time.millis(UPDATES_TICK_INTERVAL_MS), desktop.Msg.Updates(desktop.updates.Msg.Tick))` when `s.live` so an idle live window still checks once a day; the shell does not declare it in demo, and the updater's `ctx.live` guard returns before any request;
- in `send_chrome` add `cmds.send(desktop.Msg.Updates(desktop.updates.Msg.Service(answer.clone())))`;
- in `send_image_ready` add `cmds.send(desktop.Msg.Updates(desktop.updates.Msg.Image(ready)))`;
- in `launch`, after the first `runner.next(...)` returns true in live mode, call `let _ = desktop.updates.mark_healthy()` once and send one startup `desktop.Msg.Updates(desktop.updates.Msg.Tick)` so the first daily check does not wait for the hourly timer.

Why the completion loop: update requests use `music.Http` through `Transport`, not one of the six interface services routed as `ServiceAnswer`, so the shell would otherwise keep the request tracked forever and the pump timer running at 16 ms. `take_settled()` reports finished transport requests and `Background.complete` removes one shell-owner entry each.

## Cutting a release

1. Bump `version` in `apps/desktop/package.blood` and `music.product.VERSION` to the same value. Update `notes` in the manifest generation if needed. The full checklist is in `docs/releasing.md`.
2. Commit, tag `vX.Y.Z`, and push the tag, or run the Release workflow manually (`workflow_dispatch` creates a draft for the current package version at the selected commit).
3. The workflow runs `scripts\check.cmd`, `scripts\build.ps1`, `installer\build-installer.ps1`, optional installer signing, then generates `update.json` and `update.json.sig` and creates a **draft** GitHub Release with the installer and both manifest files. It never publishes.
4. Review the installer, manifest and signature, write user notes, then publish the draft. Published non-prerelease releases become visible to the updater; keep test releases as drafts or prereleases.

The installer script interface used by the workflow: run from the repository root with no required arguments (`powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1`). `installer\build-installer.ps1` reads `product.blood`, builds `build\Bloodify.exe` when missing, signs the app, installer and uninstaller when `BLOODIFY_SIGN_CERT_PFX` and `BLOODIFY_SIGN_CERT_PASSWORD` (or `BLOODIFY_SIGNTOOL_CMD`) are set, and writes `build\installer\Bloodify-<version>-setup.exe`. The workflow passes the optional `WINDOWS_CODESIGN_PFX_BASE64` and `WINDOWS_CODESIGN_PFX_PASSWORD` secrets to that interface, copies the produced file to `dist\Bloodify-Setup-<version>.exe`, and puts the same asset name in `update.json` and the draft release.

**Limits:** GitHub Actions billing is currently blocked on this account, so the release workflow is unverified until the owner fixes billing. No real release, signing secret, installer run or rollback on a real Windows install has been exercised from this folder. The helper needs PowerShell 5.1 or newer. Windows SmartScreen warnings are expected when no code-signing certificate is configured.

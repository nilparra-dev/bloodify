# Releasing Bloodify

Bloodify releases are Windows installers published as GitHub Releases, with a signed `update.json` manifest that the built-in updater reads. This guide covers the version bump, the local build, the installer, the release workflow, publishing by hand while GitHub Actions is unavailable, and how the app verifies and installs updates.

## Current status

No public release has been cut yet. GitHub Actions is configured for CI and releases, but billing is blocked on this account, so neither workflow has run to completion. No signed release, code-signed installer, install on a clean PC or real rollback has been exercised. Treat the first release as a supervised test on a clean Windows 10 or 11 machine.

## Version

The product version lives in two places and must match exactly:

- `packages/music/product.blood`: `VERSION`
- `apps/desktop/package.blood`: `version`

The release workflow reads both and fails when they differ or when a pushed tag is not `v<version>`. The installer build reads `NAME`, `VERSION`, `APP_ID`, `DATA_DIR_NAME` and `SPOTIFY_CREDENTIAL_TARGET` from `packages/music/product.blood`. The updater builds its manifest URL allowlist and release feed URL from `music.product.RELEASES_URL`, so a repository move is a change to `product.blood` too.

### Version numbers

The owner decided on 30 December 2026 that the first release is **0.1.0**, not 1.0.0. The files still say 1.0.0, which was never tagged or published, so nobody has a copy that the lower number would stop from updating.

- `0.1.1` for fixes, `0.2.0` for new features.
- `1.0.0` when every part has been tested, the app works on someone else's PC and the owner has decided whether to show the Spotify logo beside Spotify's content.

The change to 0.1.0 belongs to the first release commit, together with:

- `CHANGELOG.md`: move everything under `Unreleased` and `1.0.0` into one `0.1.0` section.
- `apps/desktop/updates/updates_tests.blood`: one test expects 1.0.0 not to be newer than the app's `VERSION`, and others use 1.0.0 as the installed version.
- The 1.0.0 in the installer name in `README.md` and in the examples in this guide and `installer/README.md`.

`package.lock` pins Blood packages at their own versions. Those numbers have nothing to do with the Bloodify version.

## Checklist before tagging

1. Merge the work for the release on `main`.
2. Bump `VERSION` in `packages/music/product.blood` and `version` in `apps/desktop/package.blood` together, in a commit of its own such as `chore(release): 1.0.0`.
3. Run `scripts\check.cmd`. It must pass with `blood check`, `blood lint`, `blood lint --fix --dry-run` and `blood test --engine native`, with no failures or skips.
4. Run `scripts\build.cmd` and check `build\Bloodify.exe --demo` on a clean machine or VM.
5. Run `powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1` and confirm it writes `build\installer\Bloodify-<version>-setup.exe`.
6. Install that file as a normal user, run the first-run guide with a real Spotify Premium account, play a song, restart, uninstall and reinstall over a running copy. These steps need a real PC, browser and account and are not covered by automated tests.
7. Tag the version commit `v<version>` and push the tag, or use the manual steps below.

Never move a published tag or replace an uploaded release asset. If a release is wrong, publish the next patch version.

## The installer

`installer\bloodify.iss` is an Inno Setup 6 script built by `installer\build-installer.ps1`.

- **Per user, no elevation.** `PrivilegesRequired=lowest` installs under `%LOCALAPPDATA%\Programs\Bloodify`. It adds the Start menu entries `Bloodify` and `Uninstall Bloodify`. A normal install opens Bloodify at the end. A silent install (`/SILENT` or `/VERYSILENT`) does not open it.
- **Files.** It installs `Bloodify.exe`, `app.ico`, `assets\fonts` including the font licences, `assets\logo\logo.png`, `LICENSE`, `THIRD-PARTY-NOTICES.md` and `README.md` when present.
- **Running copy.** Before replacing files, the installer runs `taskkill /F /IM Bloodify.exe /T`. Closing Bloodify closes its job object, which stops Soloist. Installing or reinstalling therefore interrupts playback.
- **User data.** Install and reinstall never touch `%LOCALAPPDATA%\Bloodify`. Settings, saved sign-in and update state survive an upgrade.
- **Uninstall.** The uninstaller stops a running Bloodify, removes the installed files and Start menu entries, and removes the `Bloodify` value from `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` when present. It always removes the downloaded Soloist, Soloist cache, artwork cache, library cache and log from `%LOCALAPPDATA%\Bloodify`: `soloist.exe`, `soloist.exe.new`, `soloist.exe.old`, `soloist.zip`, `soloist.key.saved`, `soloist\`, `soloist-cache\`, `artwork\`, `library.cache` and `bloodify.log`.
- **Settings and credentials.** An interactive uninstall shows one message box asking whether to also remove settings (including backups and update state) and the `Bloodify.SpotifyTokens` Credential Manager entry. The default is No, which keeps them for a later install. Silent uninstalls keep them unless `/REMOVEDATA=1` is passed. With Yes or `/REMOVEDATA=1`, the uninstaller deletes the `%LOCALAPPDATA%\Bloodify` folder and runs `cmdkey /delete:Bloodify.SpotifyTokens`. Nothing outside those paths and that credential target is touched.
- **Fixed install path.** The updater starts `%LOCALAPPDATA%\Programs\Bloodify\Bloodify.exe --update-probe` and reruns the installer from there. If the installer folder changes, change `installed_exe_path()` in `apps/desktop/updates/apply.blood` at the same time.
- **Code signing is optional.** Without a certificate the build prints a warning, produces an unsigned executable and installer, and Windows SmartScreen may show "Windows protected your PC". The local build reads `BLOODIFY_SIGN_CERT_PFX` with `BLOODIFY_SIGN_CERT_PASSWORD`, or `BLOODIFY_SIGNTOOL_CMD`, as described in `installer\README.md`. `BLOODIFY_SIGN_APP=0` signs only the installer. Never commit a certificate, its password or a signing command that contains secrets.

## The release workflow

`.github/workflows/release.yml` runs on a pushed `v*` tag or on `workflow_dispatch`.

1. **Check.** Runs `scripts\check.cmd`.
2. **Build app.** Runs `scripts\build.ps1`.
3. **Read version.** Reads `apps\desktop\package.blood` and `packages\music\product.blood`, requires the two versions to match, and for a tag push requires `v<version>`. A manual run uses the version on the selected commit as the release version.
4. **Build installer.** Decodes `WINDOWS_CODESIGN_PFX_BASE64` into a temporary PFX and passes `WINDOWS_CODESIGN_PFX_PASSWORD` as `BLOODIFY_SIGN_CERT_PFX` and `BLOODIFY_SIGN_CERT_PASSWORD` to `installer\build-installer.ps1`. The temporary PFX is deleted in a `finally` block. When the signing secret is absent, it builds an unsigned installer.
5. **Generate the signed manifest.** Requires the `UPDATE_SIGNING_KEY_PEM` secret. It copies `build\installer\Bloodify-<version>-setup.exe` to `dist\Bloodify-Setup-<version>.exe`, computes its SHA-256 and size, and writes `dist\update.json` with the release asset URL `https://github.com/<owner>/<repo>/releases/download/v<version>/Bloodify-Setup-<version>.exe`. Before signing, it checks that the public key derived from the private key matches the 65-byte point in `apps\desktop\updates\public_key.blood`. It signs the exact bytes of `update.json` with ECDSA P-256 and SHA-256 in the 64-byte raw IEEE P1363 `r || s` form, verifies its own signature, and writes base64 `dist\update.json.sig`.
6. **Create a draft release.** Runs `gh release create v<version>` with the installer, `update.json` and `update.json.sig`, `--draft`, the title `Bloodify <version>` and placeholder notes. For a manual run it targets the selected commit. The workflow never publishes a release.

Workflow secrets:

| Secret | Required | Use |
|---|---|---|
| `UPDATE_SIGNING_KEY_PEM` | yes | PKCS#8 P-256 private key PEM that signs `update.json` |
| `WINDOWS_CODESIGN_PFX_BASE64` | no | Base64 PFX for `signtool` |
| `WINDOWS_CODESIGN_PFX_PASSWORD` | no | Password for the PFX |

## Reviewing and publishing a draft

1. Open the draft release and download all three assets.
2. Check that the asset names are `Bloodify-Setup-<version>.exe`, `update.json` and `update.json.sig`, and that the version matches the tag and both version files.
3. Check that `update.json` has the intended `version`, `installer_url`, `sha256`, `size_bytes`, `minimum_version` and `notes`. The installer's SHA-256 and byte length must match the manifest.
4. Verify `update.json.sig` against `update.json` with the public key in `apps\desktop\updates\public_key.blood`. The tests in `apps\desktop\updates\updates_tests.blood` cover the parser and policy, and the workflow verifies its own signature before uploading.
5. Install the downloaded installer on a clean Windows 10 or 11 machine. Check the first-run steps, playback, tray, media keys and uninstall.
6. Replace the placeholder notes with the user-facing notes from `CHANGELOG.md`.
7. Publish the release as a normal release, not a prerelease. Published non-prerelease releases become visible to the updater. Drafts and prereleases are ignored, so test releases must stay drafts or prereleases.

## Publishing by hand while Actions is blocked

These steps produce the same assets as the workflow. Run them in PowerShell 7 (`pwsh`) from the repository root on Windows with the release commit checked out, `scripts\check.cmd` passing, and the update signing key available outside the repository. PowerShell 7 provides the ECDSA PEM import and `ToHexString` calls used below.

```powershell
$version = "1.0.0"
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item "build\installer\Bloodify-$version-setup.exe" "dist\Bloodify-Setup-$version.exe"
$installer = (Resolve-Path "dist\Bloodify-Setup-$version.exe").Path
$hash = (Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash.ToLowerInvariant()
$size = (Get-Item -LiteralPath $installer).Length
$url = "https://github.com/nilparra-dev/bloodify/releases/download/v$version/Bloodify-Setup-$version.exe"
$manifest = [ordered]@{
    version = $version
    installer_url = $url
    sha256 = $hash
    size_bytes = $size
    notes = "Bloodify $version"
} | ConvertTo-Json -Compress
$utf8 = [Text.UTF8Encoding]::new($false)
$manifestPath = (Join-Path (Resolve-Path dist).Path "update.json")
[IO.File]::WriteAllBytes($manifestPath, $utf8.GetBytes($manifest))
$bytes = [IO.File]::ReadAllBytes($manifestPath)

$pem = [IO.File]::ReadAllText("<path to update-signing-key.pem outside the repository>")
$ecdsa = [Security.Cryptography.ECDsa]::Create()
$ecdsa.ImportFromPem($pem)
$pubText = Get-Content -Raw "apps\desktop\updates\public_key.blood"
$embedded = [byte[]]@([regex]::Matches($pubText, '0x([0-9a-fA-F]{2})u8') | ForEach-Object { [Convert]::ToByte($_.Groups[1].Value, 16) })
$parameters = $ecdsa.ExportParameters($false)
$embeddedX = [Convert]::ToHexString([byte[]]$embedded[1..32]).ToLowerInvariant()
$embeddedY = [Convert]::ToHexString([byte[]]$embedded[33..64]).ToLowerInvariant()
if ([Convert]::ToHexString($parameters.Q.X).ToLowerInvariant() -ne $embeddedX -or [Convert]::ToHexString($parameters.Q.Y).ToLowerInvariant() -ne $embeddedY) {
    throw "The signing key does not match apps\desktop\updates\public_key.blood"
}
$signature = $ecdsa.SignData($bytes, [Security.Cryptography.HashAlgorithmName]::SHA256, [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)
$sigPath = Join-Path (Resolve-Path dist).Path "update.json.sig"
[IO.File]::WriteAllText($sigPath, [Convert]::ToBase64String($signature) + "`n", $utf8)
$ecdsa.Dispose()

gh release create "v$version" "dist\Bloodify-Setup-$version.exe" "dist\update.json" "dist\update.json.sig" --draft --title "Bloodify $version" --notes "Draft release for Bloodify $version. Review the installer, manifest and signature before publishing."
```

After `gh release create`, review and publish the draft as described above. The manifest bytes must not be reformatted after signing, because the signature covers those exact bytes. If code signing is desired for a manual release, set `BLOODIFY_SIGN_CERT_PFX` and `BLOODIFY_SIGN_CERT_PASSWORD` (or `BLOODIFY_SIGNTOOL_CMD`) before running `installer\build-installer.ps1`.

## How the updater verifies a release

The updater lives in `apps/desktop/updates/`. Its README covers the files and tests.

- **Daily check.** Live mode checks at most once every 24 hours. `updates.json` records the last check time. Demo mode never checks. The check reads `music.product.RELEASES_URL` and picks the newest release with `draft=false`, `prerelease=false` and both `update.json` and `update.json.sig` assets.
- **Signature first.** It downloads the manifest and signature with bounded sizes, decodes the 64-byte signature and verifies the exact manifest bytes against the built-in ECDSA P-256 public key in `apps\desktop\updates\public_key.blood` before parsing the manifest. The private key is never in the repository or the app. It is kept in the owner's secret store and supplied to the release process as the `UPDATE_SIGNING_KEY_PEM` GitHub secret.
- **Manifest rules.** `version` must be a newer semantic version than the running app. `minimum_version`, when present, must be no newer than `version` and no newer than the running app. `installer_url` must be an HTTPS download under `https://github.com/nilparra-dev/bloodify/releases/download/`, with a plain asset path. `sha256` must be 64 lowercase hexadecimal characters. `size_bytes`, when present, must be between 1 byte and 64 MiB. Unknown fields are ignored.
- **Download and staging.** The installer download is bounded by `size_bytes` or 64 MiB and 120 seconds. Its length and SHA-256 must match the manifest. Only then is it written atomically to `%LOCALAPPDATA%\Bloodify\updates\staging\Bloodify-Setup-<version>.exe` and recorded in `updates\pending.json`. Bad signatures, disallowed URLs, bad manifests, non-newer versions, size mismatches and checksum mismatches are rejected without writing a pending marker or staged installer.
- **Apply on next launch.** Before the window opens, `apply_pending_on_startup()` checks `pending.json`, validates the marker, rechecks the staged file's size and SHA-256, writes the helper script and starts a detached PowerShell 5.1 helper. The app exits and the helper waits up to 20 seconds for the old process to leave, rechecks the staged SHA-256 again, keeps a rollback copy and runs the installer silently with `/VERYSILENT /NORESTART /SUPPRESSMSGBOXES /CLOSEAPPLICATIONS`.
- **Health probe.** The helper starts `%LOCALAPPDATA%\Programs\Bloodify\Bloodify.exe --update-probe`. In that mode the app writes `healthy.json` with `music.product.VERSION` and exits 0 without opening a window. The helper waits up to 45 seconds for a marker whose version matches the new version. A probe that exits, even with code 0, does not count as healthy.
- **Success or rollback.** On health, the helper promotes the staged installer to `updates\current-installer.exe`, writes `healthy` to `apply-result.json`, removes markers, backups, the staged installer and itself, and opens the installed app. On failure, it stops the probe, reruns the previous installer from `current-installer.exe` or restores the copied previous executable from `updates\backup\Bloodify.exe`, records `rolled_back` in `apply-result.json`, clears the pending files and relaunches the restored app. If the restore itself fails, the result is `rolled_back` with the detail `rollback failed` and the old executable is launched. The next boot reads `apply-result.json` into `Phase.Updated`, `Phase.RolledBack` or `Phase.Failed`.
- **While playing.** Installation always happens at startup, before the window or playback opens. The updater also has `Msg.ApplyNow`, which refuses to apply during `Playing` and moves to `Phase.Deferred` until the next launch. The current interface does not show an update status screen or an Apply button, so updates install on the next launch.

## Updating or rotating the signing key

The app trusts one embedded public key at a time. The private key must stay outside the repository and outside the app.

- **Before any published release:** generate a new P-256 key pair, replace the key bytes in `apps\desktop\updates\public_key.blood`, put the private key PEM into the `UPDATE_SIGNING_KEY_PEM` secret and the owner's secret store, and delete the old key. Run `scripts\check.cmd` and the ordinary release steps. The workflow rejects a secret that does not match the embedded key.
- **After a release is published:** existing installs only accept manifests signed with the old private key. A rotation needs a bridge release whose app embeds the new public key but whose `update.json` is signed with the old private key. The standard workflow refuses this on purpose, because it requires the secret to match the embedded key, so build and sign that one release by hand. Publish the bridge release, confirm the people who run the app have updated to it, then replace `UPDATE_SIGNING_KEY_PEM` with the new private key and delete the old key from the secret store. Later releases use the new key and the normal workflow.

## Limits

- GitHub Actions billing is blocked on this account. `ci.yml` and `release.yml` are unverified until it is fixed.
- No signed release has been published or installed through the in-app updater. The manifest, signature, staging, helper arguments, health rule and rollback rules are covered by headless tests only.
- No code-signing certificate is configured, so Windows SmartScreen warnings are expected. The `WINDOWS_CODESIGN_PFX_*` secrets are unused until a certificate exists.
- The update helper needs Windows PowerShell 5.1 or newer.
- The installer is not signed with a certificate, and the in-app updater trusts the repository's GitHub Releases account and the update signing key. A compromise of the repository or the signing secret is in scope for a security report.

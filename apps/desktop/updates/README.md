# Updates

Checks this repository's GitHub Releases once a day and installs a new version the next time the app opens. **Check for updates** in Settings does not wait for the daily check, and **Restart and update** does not wait for the next launch. `--demo` never checks. [docs/releasing.md](../../../docs/releasing.md) explains how to publish one.

## Steps

1. Pick the newest release that is not a draft or a prerelease and has `update.json` and `update.json.sig`.
2. Check the signature of `update.json` with the key in `public_key.blood`, before reading anything in it.
3. Check that the version is newer and that the installer's address belongs to this repository's releases.
4. Download the installer, check its size and SHA-256, and save it with a `pending.json` marker.
5. At the next launch, check the file again, start `apply-update.ps1` on its own and close. The script waits for the app to exit, checks the SHA-256 once more and installs.
6. Start the new version with `--update-probe`. It writes `healthy.json` with its version and opens no window.
7. If that file appears within 45 seconds, open the new version. Otherwise put the previous one back and open that.

A file that fails a check is never saved as pending. A network failure is tried again at the next daily check.

A version that was put back is remembered in `updates.json`. The daily check does not install it again, but **Check for updates** does. Later versions install as usual.

The probe's exit code proves nothing, because an old copy also exits with 0. Only a `healthy.json` with the new version counts.

## Manifest

```json
{
  "version": "1.1.0",
  "installer_url": "https://github.com/nilparra-dev/bloodify/releases/download/v1.1.0/Bloodify-Setup-1.1.0.exe",
  "sha256": "64 lowercase hex digits of the installer",
  "size_bytes": 12345678,
  "notes": "### Fixed\n\n- What changed, from CHANGELOG.md.",
  "minimum_version": "1.0.0"
}
```

`size_bytes` (at most 64 MiB), `notes` (at most 4000 bytes) and `minimum_version` are optional. Unknown fields are ignored.

`update.json.sig` signs the exact bytes of `update.json` with ECDSA P-256 and SHA-256. It is the 64-byte `r || s` form, in base64 or hex.

## Files on the user's PC

In `%LOCALAPPDATA%\Bloodify`:

| File | Holds |
|---|---|
| `updates.json` | Last check, its result and the release notes |
| `updates\pending.json` | The version waiting to be installed |
| `updates\staging\` | Its installer |
| `updates\apply-update.ps1` | The script that installs it. It deletes itself |
| `updates\healthy.json` | Proof that the new version started |
| `updates\apply-result.json` | `healthy`, `rolled_back` or `failed`, read at the next launch |
| `updates\current-installer.exe` | Installer of the current version, to go back to it later |
| `updates\backup\Bloodify.exe` | The previous program, used when that installer doesn't exist yet |

## In the shell

`update.json` and the installer are fetched with `music.Http` directly, not with one of the six interface services. The shell must call `Background.complete` for each request that `take_settled()` reports, or its 16 ms timer never stops.

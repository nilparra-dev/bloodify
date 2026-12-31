# installer

`bloodify.iss` is the Inno Setup 6 script for the per-user Bloodify installer. It needs no administrator rights and asks no questions: a normal run installs, adds the Start menu entries and opens Bloodify at the end.

## Build

Requirements: Windows 10 or 11 x64, the Blood 0.0.26 toolchain that `scripts\build.ps1` uses, Windows PowerShell 5.1 and Inno Setup 6 (tested with 6.7.3). `ISCC.exe` is found through the `ISCC` environment variable, `PATH`, or the usual `%LOCALAPPDATA%\Programs\Inno Setup 6` and Program Files folders.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
```

The script builds `build\Bloodify.exe` when it is missing, reads `NAME`, `VERSION`, `APP_ID`, `DATA_DIR_NAME` and `SPOTIFY_CREDENTIAL_TARGET` from `packages\music\product.blood`, and passes them to ISCC as `/D` defines. The result is `build\installer\Bloodify-<version>-setup.exe` (for example `build\installer\Bloodify-0.1.0-setup.exe`). Pass `-Rebuild` to rebuild the app first, or `-Iscc <path>` to pick a specific compiler.

`build\Bloodify.exe` embeds the icon from `apps\desktop\app.ico` and its `VERSIONINFO` from `apps\desktop\package.blood`.

## What installs where

The default folder is `%LOCALAPPDATA%\Programs\Bloodify`; the installer never elevates.

| Installed item | Path |
|---|---|
| App | `Bloodify.exe` |
| Icon | `app.ico` |
| Logo the app shows | `assets\logo\logo.png` |
| Fonts (next to the exe, where `design.install_fonts` looks) | `assets\fonts\*`, including the font licences |
| Licence | `LICENSE` |
| Notices | `THIRD-PARTY-NOTICES.md` |
| Readme | `README.md` when present in the repository |
| Uninstaller | `unins000.exe` and `unins000.dat` |

It also adds `Bloodify` and `Uninstall Bloodify` to the user's Start menu Programs folder. Silent installs (`/SILENT` or `/VERYSILENT`) do not open the app.

User data lives in `%LOCALAPPDATA%\Bloodify` and install or reinstall never touches it, so settings and saved sign-in survive an upgrade. Soloist is not bundled; the app downloads it on first run.

Installing over a running copy runs `taskkill /F /IM Bloodify.exe /T` before files are replaced, so no prompt appears. Closing Bloodify closes its job object and stops Soloist, so installing or updating interrupts playback. Reinstalling the same or a newer installer works the same way.

## Uninstall

The uninstaller stops a running Bloodify first, then removes the installed files, both Start menu entries and the `Bloodify` value from `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` when present.

It always removes Soloist and the cache from `%LOCALAPPDATA%\Bloodify`: `soloist.exe`, `soloist.exe.new`, `soloist.exe.old`, `soloist.zip`, `soloist.key.saved`, `soloist\`, `soloist-cache\`, `artwork\`, `library.cache`, `rate-gate` and `bloodify.log`.

For settings and credentials it shows one message box asking whether to also remove settings (including backups and update state) and the `Bloodify.SpotifyTokens` credential in Windows Credential Manager. The default button is No, which keeps them for a future install. Yes removes the `%LOCALAPPDATA%\Bloodify` folder and runs `cmdkey /delete:Bloodify.SpotifyTokens`. Nothing outside those folders and that one credential target is touched.

Silent uninstalls keep settings and credentials unless `/REMOVEDATA=1` is passed:

```powershell
& "$env:LOCALAPPDATA\Programs\Bloodify\unins000.exe" /VERYSILENT /REMOVEDATA=1
```

## Code signing

Signing is optional and runs only when a certificate is configured. Without one the build prints that signing was skipped, produces an unsigned installer and executable, and **Windows SmartScreen may warn users when they run the installer** ("Windows protected your PC", with "More info" and "Run anyway").

Set one of these before running `build-installer.ps1`:

- `BLOODIFY_SIGN_CERT_PFX` and `BLOODIFY_SIGN_CERT_PASSWORD`: a PFX file path and its password. The script finds `signtool.exe` on `PATH` or in the Windows Kits 10 `bin` folder, signs `build\Bloodify.exe`, and passes a Sign Tool command to ISCC so the installer and uninstaller are signed too. `BLOODIFY_SIGN_TIMESTAMP_URL` overrides the timestamp server (default `http://timestamp.digicert.com`).
- `BLOODIFY_SIGNTOOL_CMD`: an Inno Setup Sign Tool command containing `$f` for the file, `$q` for a quote and `$$` for a literal `$`. The same command signs `build\Bloodify.exe` and is passed to ISCC for the installer and uninstaller.

Example with a PFX kept outside the repository:

```powershell
$env:BLOODIFY_SIGN_CERT_PFX = "<folder outside the repository>\bloodify-codesign.pfx"
$env:BLOODIFY_SIGN_CERT_PASSWORD = "<password>"
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
```

Set `BLOODIFY_SIGN_APP=0` to sign only the installer and leave `build\Bloodify.exe` unsigned. Do not set both signing variables, and never commit certificates, passwords or keys; `build\` and the certificate stay out of Git.

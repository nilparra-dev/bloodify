# Installer

`bloodify.iss` is an [Inno Setup 6](https://jrsoftware.org/isinfo.php) script. It installs Bloodify for the current user, without administrator rights.

## Build

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File installer\build-installer.ps1
```

The result is `build\installer\Bloodify-<version>-setup.exe`. The script builds the app when it is missing. Add `-Rebuild` to build it again, or `-Iscc <path>` to choose the Inno Setup compiler.

## What it does

- Shows the folder and what it will do, and waits for **Install**. Silent installs, such as updates, skip that page.
- Installs in `%LOCALAPPDATA%\Programs\Bloodify` and adds Start menu entries. The updater expects that folder, so change `installed_exe_path()` in `apps/desktop/updates/apply.blood` if you move it.
- Closes Bloodify first if it is open, which stops the music.
- Never touches `%LOCALAPPDATA%\Bloodify`, so settings and sign-in survive a reinstall.
- Opens the app at the end, except in a silent install.

## Uninstall

Uninstalling removes the app, its startup entry, the Soloist program, the caches and the log. It asks before deleting the settings, the Spotify sign-in and the player setup (the Soloist key and its approval), and keeps them by default. A silent uninstall keeps them too, unless you pass `/REMOVEDATA=1`:

```powershell
& "$env:LOCALAPPDATA\Programs\Bloodify\unins000.exe" /VERYSILENT /REMOVEDATA=1
```

## Sign it

Signing is optional. Set one of these before building:

| Variable | Value |
|---|---|
| `BLOODIFY_SIGN_CERT_PFX` and `BLOODIFY_SIGN_CERT_PASSWORD` | A PFX file and its password. The script finds `signtool.exe` |
| `BLOODIFY_SIGNTOOL_CMD` | A full Inno Setup sign command, with `$f` for the file, `$q` for a quote and `$$` for a `$` |

`BLOODIFY_SIGN_TIMESTAMP_URL` changes the timestamp server, and `BLOODIFY_SIGN_APP=0` signs only the installer. Never commit a certificate or its password.

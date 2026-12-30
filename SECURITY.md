# Security policy

## Supported versions

Security fixes go into the latest 1.0.x release. Older versions are not supported once a newer one is published.

## Reporting a vulnerability

Report vulnerabilities privately through GitHub Security Advisories on this repository. Open the repository's **Security** tab and choose **Report a vulnerability**. Do not open a public issue for a vulnerability.

There is no bug bounty. Reports are read and handled when possible.

Include:

- The affected version from Settings and the Windows version.
- What an attacker can do and what they need to start, such as a local user, a malicious release asset, a crafted API response or a modified Soloist build.
- Steps to reproduce, with a minimal example or proof of concept.
- Any relevant log lines with tokens, keys, account names and email addresses removed.

Testing against real accounts is out of scope for a report. Use your own Spotify account and your own PC if you need a live reproduction. Do not access other people's accounts or data, and do not run disruptive tests against Spotify's services. We cannot sign in with your account to reproduce a report, so include enough detail for us to reproduce it with our own.

## Scope

In scope: the Bloodify desktop app, the packages in this repository (`music`, `design`, `spotify`, `soloist`, `storage`, `windows_host`), the installer in `installer/` and the updater in `apps/desktop/updates/`.

Out of scope: vulnerabilities in Spotify's services, Spotify's Soloist builds, Windows, the Blood compiler and its bundled packages, and issues that need a modified local machine with no security effect. Report those to their owners.

## How secrets and updates are handled

- **Spotify tokens** are stored only through Windows Credential Manager under the target `Bloodify.SpotifyTokens` and are never written to logs, errors, files or command lines. Spotify access tokens last one hour and refresh tokens last 180 days. A rotated refresh token replaces the saved one. `invalid_grant` deletes the saved tokens and asks the user to sign in again.
- **The client ID** is a public identifier. It lives in `settings.json`, is checked for 32 hexadecimal characters, and is never treated as a secret.
- **The Soloist API key** is passed to `soloist.exe setup-api-key -D <data dir>` on standard input only. Bloodify does not keep the key. The key never appears in process arguments, errors, markers or logs. Soloist stores it in its own data directory, and Soloist's files live under `%LOCALAPPDATA%\Bloodify\soloist`.
- **Windows for live security.** Live code does not use Blood's TLS or cryptography. HTTPS, SHA-256, random bytes and ECDSA P-256 verification come from Windows through `packages/windows_host` using WinHTTP, CNG and Credential Manager. The SHA-256 and signature code in `packages/music` serves tests and demo mode only and always rejects signatures.
- **Untrusted input.** API responses, the Soloist download zip, Soloist WebSocket messages and the sign-in callback are treated as untrusted. Downloads and messages have size limits. The Soloist zip download accepts only the allowlisted HTTPS host, disables redirects and must contain a valid Authenticode signature from Spotify AB. The archive extractor rejects paths outside the archive and only extracts the named executable.
- **Local Soloist socket.** Soloist's WebSocket has no authentication and binds only to `127.0.0.1` on a random port. That is a Soloist design limit. Local processes could connect to it while Soloist runs.
- **Signed app updates.** The updater accepts only a published, non-prerelease GitHub Release from this repository whose `update.json` verifies with the ECDSA P-256 public key compiled into the app. The private signing key is kept outside the repository. The installer URL must be an HTTPS download from this repository's release assets, and the installer must match the manifest's size and SHA-256. The staged installer is rechecked before use, the new build must write a health marker with the new version, and a failed start rolls back to the previous version. Drafts and prereleases are ignored.
- **Logs.** The diagnostic log is capped at 256 KiB. Messages are redacted before writing, including URLs, email addresses, tokens, keys and values after sensitive words. Bloodify does not log tokens, keys, emails, account names, searches or listening history. It logs failures with their reason, sign-in and player setup steps, and the kind of page shown.
- **Uninstall.** Removing the app deletes the saved Spotify sign-in only when the user chooses to remove settings or passes `/REMOVEDATA=1` in a silent uninstall. Only the Bloodify app data folder and the `Bloodify.SpotifyTokens` credential are touched.

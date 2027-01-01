# Security

## Report a problem

Report it privately: open the repository's **Security** tab and choose **Report a vulnerability**. Don't open a public issue.

Include:

- The Bloodify version, from Settings, and your Windows version.
- What an attacker can do and what they need first.
- The steps to reproduce it.
- The log lines that matter, without tokens, keys or account details.

Use only your own Spotify account and PC, and don't run tests that disturb Spotify's services. There is no bug bounty.

Only the latest version gets fixes. Problems in Spotify, Soloist, Windows or Blood should be reported to their makers.

## How Bloodify protects your data

- **Spotify sign-in.** Kept only in Windows Credential Manager, as `Bloodify.SpotifyTokens`. It never appears in files, logs or command lines.
- **Soloist key.** Passed to Soloist through standard input. Bloodify doesn't keep it. Soloist saves it in its own folder.
- **Soloist download.** Comes only from Spotify's HTTPS address and must carry Spotify's signature.
- **Updates.** Come only from this repository's releases. The app checks a signature against the key built into it and the installer's SHA-256, and goes back to the previous version if the new one doesn't start.
- **Encryption.** HTTPS, hashes and signatures use Windows, not Blood's own code.
- **What arrives from outside.** Spotify's answers, downloads and Soloist's messages have size limits and are checked before use.
- **Log.** At most 256 KiB, only on your PC. It has failures, setup steps and the kind of page shown, never songs, searches, accounts, tokens or keys.
- **Uninstall.** Asks before deleting your settings, your sign-in and the Soloist folder with its key.

Soloist's local connection has no password. It listens only on your PC, on a random port, but another program on the same PC could connect to it while it runs.

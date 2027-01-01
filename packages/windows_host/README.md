# windows_host

The live system services: `Http`, `Secrets`, `Hashing`, `Processes`, `Archives`, `Desktop` and `Wake`. It is the only package with C code, in `c/`. The app must depend on it with `allow_ffi: true` and provide `windows_host.NativeSys`.

| Layer | Uses | Also needs |
|---|---|---|
| `Http.WinHttp` | WinHTTP | `std.sys.Threads` |
| `Secrets.CredMan` | Credential Manager | |
| `Hashing.Cng` | Windows CNG: SHA-256, random bytes and P-256 signatures | |
| `Processes.Win32` | `CreateProcessW` | `std.sys.Threads` |
| `Archives.Zip` | Blood's `zip` package | `std.sys.Fs` |
| `Desktop.Windows` | Tray, taskbar, media controls, clipboard, startup and signatures | |
| `Wake.Windows` | A message to the app's window | |

## Http

- 8 requests at a time and up to 16 accepted. The threads are started as they are needed, because each one costs a megabyte. Responses stop at 16 MiB and set `truncated`.
- Redirects never go from HTTPS to HTTP. To another site they lose the credentials, and are refused if they still carry a body.
- A `GET` that fails on a reused connection is sent once more.
- Errors never include an address or a header.

## Processes

- Programs run with a hidden console, inside a Windows job. Without one, a program that starts another would make Windows show a console for it. If Bloodify closes or crashes, Windows closes them too.
- `stop` asks first and ends the process after 1.5 seconds. `kill` ends it at once.
- Output waits when nobody reads it, so it can't fill the memory.

## Archives

Reads one named file from a zip of at most 64 MiB. Names that point outside the archive, and entries that are not plain files, are refused.

## Desktop

- `open_url` opens only `https` addresses.
- `verify_authenticode` checks a file's signature without running it.
- Tray clicks go to the channel given to `show_tray`. If it is full or closed they wait in `poll_events`, with the media keys and second launches.
- Media keys use Windows' media controls, or global hotkeys where those are not available.
- A second launch tells the first one to show its window.
- `announce_player` announces Soloist on the network, only on PCs with more than eight addresses.

## Tests

They cover hashing, credentials, zip files, processes and HTTP against a local server. The tray, taskbar, media keys, clipboard and startup entry need a real desktop and are tried by hand.

Some C code comes from Switchblade. See [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

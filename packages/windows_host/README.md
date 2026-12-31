# windows_host

Live Windows layers for the six system services and `Wake` in `packages/music/services.blood`:
`Http`, `Secrets`, `Hashing`, `Processes`, `Archives` and `Desktop`. It is the only package
with C sources; all Win32 and WinRT calls are in `c/`.

## Wiring

Each layer declares the services it needs. The application root provides the layers together
with `windows_host.NativeSys` and the host services below, and needs the matching capabilities.
Its dependency on `windows_host` must set `allow_ffi: true`; without that edge the compiler
does not reach this package's `ffi` declaration.

| Layer | Service | Needs besides `NativeSys` | Root capabilities |
|---|---|---|---|
| `Hashing.Cng` | `music.Hashing` | none | none |
| `Secrets.CredMan` | `music.Secrets` | none | none |
| `Archives.Zip` | `music.Archives` | `std.sys.Fs` | `.Fs` |
| `Http.WinHttp` | `music.Http` | `std.sys.Threads` | `.Scheduler` |
| `Processes.Win32` | `music.Processes` | `std.sys.Threads` | `.Scheduler` |
| `Desktop.Windows` | `music.Desktop` | none | none |
| `Wake.Windows` | `music.Wake` | none | none |

Example root (the desktop app connects these in its own shell work):

```blood
provide {
    windows_host.NativeSys,
    std.sys.SystemFs,
    std.sys.Threads.Live,
    windows_host.Http.WinHttp,
    windows_host.Secrets.CredMan,
    windows_host.Hashing.Cng,
    windows_host.Processes.Win32,
    windows_host.Archives.Zip,
    windows_host.Desktop.Windows,
    windows_host.Wake.Windows,
} {
    // app
}
```

The package declares `caps: [.Fs, .Scheduler]`, matching the needs its layers declare: `.Fs` for
archive reads and `.Scheduler` for the HTTP and process worker pools. `allow_ffi` comes from the
root's dependency edge. Tests add `test_caps: [.Env, .Net]` because they also use the environment
and loopback HTTP.

## How it is built and owned

- **Http.** `Http.send` validates the request, reserves one of 16 C slots and queues a job on a
  channel with a fixed pool of eight Blood worker threads. All requests share one WinHTTP session with
  HTTP/2, so a host that answered before needs no new TCP and TLS handshake. A GET that fails on a kept
  connection is sent once more. A worker runs WinHTTP synchronously;
  a small watchdog thread closes the active request handle at the total deadline. `Http.cancel`
  closes the active WinHTTP handle from any thread and marks the slot cancelled. An answer is
  sent on the caller's sink unless the request was cancelled; the worker never blocks the
  caller. Bounded limits: 16 in flight, 32 queued, 8192-byte URL, 64 request headers, 64 KiB
  request header blob, 8 MiB request body, 16 MiB response cap (longer bodies truncate and set
  `truncated`), 300 s timeout cap, five redirects. Redirects keep the same method only for
  307/308, drop the body for 301/302/303, drop `Authorization`, `Proxy-Authorization` and
  `Cookie` across origins, fail closed on HTTPS to HTTP, and refuse a cross-origin hop that
  still carries a body or a method other than GET or HEAD. `HttpRequest.allow_redirects` false
  returns a 3xx response unchanged; the Soloist download uses that to stay on its allowlisted
  host. WinHTTP uses the system proxy and normal TLS verification; automatic logon, cookies and
  automatic redirects are off. Errors carry no URL or header values.
- **Secrets.** Generic credentials in Credential Manager (`CredWriteW`, `CredReadW`,
  `CredDeleteW`), UTF-8 blob stored as the credential blob and UTF-8 target as `TargetName`.
  Targets are 1..512 UTF-8 bytes, secrets at most 2560 bytes. A missing read is `Ok(None)`, a
  missing delete succeeds, and other failures become `Problem.Unexpected` with the Win32 error
  code only.
- **Hashing.** SHA-256 with `BCryptHash` (SHA-256 provider), random bytes with
  `BCryptGenRandom(BCRYPT_USE_SYSTEM_PREFERRED_RNG)` and ECDSA P-256 SHA-256 verification with
  `BCryptVerifySignature` over a 65-byte uncompressed SEC1 public key and a 64-byte raw `r || s`
  signature. `random_bytes` is capped at 1 MiB per call. Wrong key or signature lengths answer
  `.Ok(false)`, and provider failures answer `.Err` with the helper result code only.
- **Processes.** `Processes.start` validates the spec, allocates one of 16 native process
  records and queues a job on a four-worker Blood pool. A worker calls `CreateProcessW` with
  `CREATE_NO_WINDOW`, or `DETACHED_PROCESS` without pipes, in a kill-on-close job object, using an explicit inherited-handle list and
  standard Windows argv quoting. Stdout and stderr are read in 8 KiB chunks, stdin is queued
  (1 MiB bound) and written by a per-process writer thread, and events (`Started`, `Stdout`,
  `Stderr`, `Exited`, `Failed`) are delivered in order on the caller's sink from a bounded
  queue (128 events / 512 KiB; backpressure slows pipe reads rather than growing memory).
  `stop` closes stdin, attempts `CTRL_BREAK_EVENT`, then terminates the job after 1.5 s; `kill`
  terminates the job immediately; closing the job handle on app exit kills the child tree.
  Releasing a process record waits up to 2 s for its stdin writer thread to leave before
  closing the stdin write handle and the other pipes, so a writer cannot race a closed handle.
- **Archives.** Reads the zip as a regular file of at most 64 MiB and uses the first-party
  pure-Blood `zip` package for central-directory checks, CRC-32, size limits and ZIP64. Only
  the named entry is decoded, capped at `max_bytes` (and at most 64 MiB). Entry names outside
  the archive (absolute paths, drive colons, backslashes, `.`/`..` segments, NUL) are refused;
  the selected entry must be a regular file (Unix symlink/device modes and DOS directory flags
  are refused).
- **Desktop.** `open_url` accepts `https://` only and calls `ShellExecuteW`. `open_spotify` opens the
  fixed `spotify:` link and answers `NotFound` when no app registered it. `announce_player` finds the
  port a process serves to the network and registers `_spotify-connect._tcp` with Windows DNS-SD
  under the computer's name, only on PCs with more than eight IPv4 addresses. `system_prefers_dark`
  reads `AppsUseLightTheme`. `verify_authenticode` uses `WinVerifyTrust` with no UI and full
  chain revocation (`Valid`, `Unsigned`, `Invalid`; a missing file is `NotFound`) and never
  executes the file. `set_clipboard` writes `CF_UNICODETEXT`; `set_start_with_windows` writes or
  deletes the current user's `Run` value using `music.product.NAME` and the quoted executable
  path. Single instance uses a `Local\` named mutex and an auto-reset named event: a second
  launch signals the event and returns `Ok(false)`, and the first instance reports
  `DesktopEvent.SecondInstance` from `poll_events`.
- **Tray and events.** `show_tray` parses the menu blob, stores the tooltip/menu (up to 24
  items, with check marks, separators and one level of submenus), starts one hidden message-window thread and shows `Shell_NotifyIconW` with the
  program's own icon, or `IDI_APPLICATION` when it has none. Left click on the icon selects the first menu item; right
  click shows the popup menu and a middle click is `play_pause`; all produce `TrayCommand { id }`. Events go into a bounded
  256-entry queue drained by `poll_events(max)`. Tray commands are offered first to the sink
  passed to `show_tray` while it is open; if that sink is closed or full they stay in
  `poll_events`. Media keys and `SecondInstance` always come from `poll_events`.
- **Taskbar.** `show_taskbar` puts previous, play/pause, next and like under the window's preview and the
  song in its tooltip, `set_taskbar_tasks` fills the right-click menu of the icon, and `send_command`
  hands a playback command to the running copy of the app. Clicks and commands arrive as `TrayCommand`.
- **Monitors and window geometry.** `monitor_work_areas` returns up to 16 physical monitor
  frames and work areas with each monitor's DPI scale and primary flag;
  `window_rect(handle)` returns a native window's outer rectangle in physical pixels. The
  desktop shell uses both to validate and clamp restored placement and to save the current
  position.
- **Media controls.** `update_media` uses `ISystemMediaTransportControlsInterop::GetForWindow`
  on the hidden host window (Windows 10), sets title, artist, album, play/pause status and
  previous/next flags, and encodes RGBA8 artwork as a PNG (scaled to at most 256 px) in an
  in-memory `RandomAccessStreamReference`. An empty title clears the controls. SMTC
  `ButtonPressed` maps Play/Pause, Stop, Next and Previous to `DesktopEvent`; when SMTC is not
  available the hidden window registers global media hotkeys instead.
- **Threads at exit.** Each layer that starts threads keeps their handles and joins them on
  teardown. HTTP teardown closes the job queue, cancels every active request, joins the
  workers and drops any queued sinks. Process teardown refuses new starts, terminates every
  job, closes the queue and joins the workers. Desktop's hidden window thread lives for the
  process lifetime.

## Limits and known behaviour

- A closed receiving channel for `Http` is discovered when the result is ready: the send is
  dropped and the slot released. There is no public way to observe sink closure earlier, so
  use `Http.cancel(id)` for immediate cancellation.
- The caller's `Channel` closes after its last `Sink` is released. When reusing one channel
  for several requests, keep an extra `Sink` open (or create one channel per request).
- Tray commands reach the sink passed to `show_tray` only while the caller pumps
  `poll_events`; the desktop shell should drain `poll_events` in each pump.
- `show_tray` returns once the menu is accepted and the refresh is queued; `Shell_NotifyIconW`
  failure in a session without a taskbar is not reported as an error.
- `set_start_with_windows` stores only the quoted executable path; no extra arguments.

## Tests

`windows_host_tests.blood` contains nine offline tests: SHA-256 vectors, random bytes and P-256 signature verification,
Credential Manager round trip on a throwaway target, archive extraction and refusals from a
zip built in a temporary directory, process stdout/exit/stdin/failure and stop/kill, loopback
HTTP responses/headers/truncation/validation, timeout and cancellation, redirects and redirect
loops, and desktop scheme/signature/media-input validation. Tray icon, SMTC, media keys,
clipboard, startup entry and single-instance behaviour need a real desktop session and are
not tested automatically. Neither are the taskbar buttons and tasks.

Package third-party notices are in `THIRD-PARTY-NOTICES.md`; repository-wide notices are in the root `THIRD-PARTY-NOTICES.md`.

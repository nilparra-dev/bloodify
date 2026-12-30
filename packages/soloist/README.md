# soloist

`soloist` is Bloodify's live `music.Player` implementation. It downloads and updates Spotify's headless Soloist player on the user's PC, saves the API key, starts and watches the process, and talks to its local WebSocket API to publish `Playback`, `Queue` and `PlayerSetup` snapshots.

## Providing the layer

`packages/soloist/package.blood` declares `caps: [.Clock, .Env, .Fs, .Net, .Scheduler]`. The live layer reaches the filesystem, sockets, clock and environment directly, and `.Scheduler` covers the worker thread. The program root that wires it must hold those capabilities and provide the host services:

```blood
provide {
    soloist.Player.Live,
    // The live music system layers over windows_host: Http, Processes, Archives, Desktop, Hashing.
    std.sys.Host,
} {
    // The app root caps: .Clock, .Env, .Fs, .Net, .Process, .Scheduler, .Stdio
}
```

The worker reaches `Fs`, `Net` and `Clock` directly because those standard services are `shareable` and stateless. It cannot call the `music` system services from its thread: `music.Http`, `music.Processes`, `music.Archives`, `music.Desktop` and `music.Hashing` are not `shareable`, so Blood rejects a `Thread.spawn` entry that uses them. Those calls go through a one-slot host-call inbox that `poll` (or `shutdown`) services on the caller's thread. The practical consequences are listed under Limits.

## Files

| File | Holds |
|---|---|
| `ws.blood` | RFC 6455 handshake request, SHA-1 accept key, Upgrade response check, masked client frames and an incremental decoder with fragmentation, ping/pong/close and a 1 MiB message limit |
| `protocol.blood` | Soloist JSON to `music.Playback`, `music.Queue` and `music.Track` folding, plus the outgoing command JSON builders |
| `rules.blood` | Pure rules: allowed download URL, `--version` build-date parsing, 90-day expiry and 14-day update window, exit classification, crash backoff, API key validation, setup state after an auth report |
| `layer.blood` | `soloist.Player.Live`: shared layer state, the host-call inbox, the job queue and all `music.Player` operations |
| `worker.blood` | The worker thread: setup checks, install, key setup, process start, port wait, connect, handshake, online loop, supervision |
| `soloist_tests.blood` | Handshake and frame codec, event fold, and expiry/backoff/URL/key rules |

## Threading

- Service calls run on the caller's thread. They answer `setup`, `playback` and `queue` from the cached snapshot and return a `RequestId`; every other call posts a job to a bounded `Channel` (256) and returns at once. A full channel answers the request with an `Unexpected` problem.
- One OS thread, spawned with `std.sys.Thread.spawn`, owns the Soloist process lifetime, the WebSocket socket, the decoder, timers and pending commands. Its entry captures nothing: it receives the job channel, the shared state handle, the host-call inbox and the resolved paths as one moved argument.
- Shared state sits behind `Shared<Mutex<...>>`. The event queue holds at most 256 events and drops the oldest, like `music.memory`. `poll(max)` services one pending host call and then drains at most `max` events.
- Every request is answered by exactly one owner-tagged `PlayerEvent.Command`. Cancelled requests are tracked by id and their answers are dropped both from the queue and when the worker finishes. Snapshots and `Failed` carry no owner and are never removed by cancellation.
- `shutdown()` sets the stop flag, stops the Soloist process if its id is known, clears a pending host call, posts `Shutdown` and joins the thread. The worker checks the flag every 4 to 20 ms, including while waiting for a host reply, so the join finishes quickly. The Windows job object remains the backstop if the process exits without calling `shutdown()`.
- `setup(owner)` stays unanswered while an automatic start is in progress or a crash restart is waiting, so the shell's in-flight request keeps its pump timer running and `poll` keeps servicing host calls. It answers once Soloist is `Ready` or `NeedsPairing`, or once a failure reaches a resting setup state.

## Setup and files

Everything lives under `%LOCALAPPDATA%\Bloodify` (`music.product.DATA_DIR_NAME`):

| Path | Use |
|---|---|
| `soloist.exe` | Installed Soloist (`SOLOIST_EXECUTABLE`) |
| `soloist.exe.new`, `soloist.exe.old` | Staging and swap backups, removed after a successful swap or failure |
| `soloist.zip` | Staging download, removed after extraction |
| `soloist.key.saved` | Marker written after `setup-api-key` exits 0. Soloist itself keeps the key in its own data directory |
| `soloist\` | Soloist data directory (`SOLOIST_DATA_DIR`), passed to `-D`; holds `ws.port` and `ws.addr` |
| `soloist-cache\` | Soloist cache directory (`SOLOIST_CACHE_DIR`), passed to `-C` |

- A missing `LOCALAPPDATA` leaves the root empty and every operation fails with a `Failed` setup state naming `LOCALAPPDATA`.
- Install accepts only `music.product.SOLOIST_DOWNLOAD_URL`, checked against the exact HTTPS host prefix in `rules.allowed_download_url`. The zip is written to staging, `soloist.exe` is extracted with `Archives.extract`, written to `soloist.exe.new`, and checked with `Desktop.verify_authenticode`. Only `.Valid` is accepted while `product.SOLOIST_REQUIRES_SIGNATURE` is true. The old executable is moved aside only then, and the swap is rolled back if the rename fails.
- `Http` returns the whole body, so `Downloading { received_bytes: 0, total_bytes: 0 }` is indeterminate; progress is reported when it enters and leaves that state.
- `submit_key` trims the key and accepts only 1 to 4096 printable ASCII characters without spaces. The key goes to `soloist.exe setup-api-key -D <data dir>` on standard input and stdin is closed. It never appears in arguments, errors, markers or logs. A failed save answers `SubmitKey` with an `Unexpected` problem and leaves `Failed`.
- Start deletes stale `ws.port` and `ws.addr`, runs `-n Bloodify -D <data dir> -C <cache dir> -z 512 --ws 127.0.0.1:0`, and waits up to 15 s for `ws.port`, watching the process in the meantime. It connects only to `127.0.0.1:<port>`.

## Protocol and state

- The handshake sends a 16-byte random key from `Hashing.random_bytes`, checks status 101, `Upgrade`, `Connection` and `Sec-WebSocket-Accept`. Client frames are masked; frame masks come from the handshake nonce so no host call is needed per command.
- Every query (`get_auth_state`, `get_state`, `get_queue`), command and event in the Soloist API is mapped. `set_repeat` sends the two commands Soloist requires (track then context, or track off) and answers when both are acknowledged. `command_result` matches pending commands by command name, FIFO; `error` answers the oldest pending command, or emits `Failed` when none waits. Pending commands time out after 5 s.
- `Playback` is folded from `playback_state`, `track_changed`, `playback_changed`, `volume_changed`, `context_changed`, `options_changed`, `position_sync` and `device_changed`. `synced_at_ms` is the worker's monotonic clock at receipt; `Playback.position_at` extrapolates. Unknown events, unknown fields and missing fields are ignored; invalid JSON changes nothing. `buffering` maps to `Idle`.
- Soloist announces a queue change with 10 songs in each direction, in the same `queue_changed` event that answers `get_queue`. The worker answers an announcement with a `get_queue` without a limit and publishes only the full reply.
- Track entities map to `music.Track`: name, creators joined as `artist_names`, artist URIs, parent album name and URI, cover images (`small` 64, `default` 300, `large` 640, `xlarge` 1280), duration, `explicit` from content ratings. Non-track entities are skipped. `queue_changed` keeps at most 10 previous and 80 upcoming tracks, skips non-track items, and carries the current item and context from the last playback snapshot.
- `audio_quality` in `playback_state` maps to `music.AudioQuality`: `tier` is `low`, `normal`, `high`, `very_high`, `lossless` or `unknown`, and `source_bit_depth` is a whole number from 1 to 32 or 0 when missing or null. Missing fields leave the previous quality alone. Soloist reports the delivered quality but has no local command to change it: the user picks Lossless or Very high for the device in the Spotify app.
- Available actions come from `available_actions` (`play`, `pause`, `seek`/`seek_forward`/`seek_backward`, `skip_next`, `skip_prev`, `add_to_queue`, `shuffle`, `set_repeat`). `set_volume` is enabled and `activate`/`deactivate` follow `is_active` only while `auth_state.logged_in` is true; signed out, every action is disabled.
- `auth_state` decides `Ready` (signed in) or `NeedsPairing { device_name }` (signed out). An `auth_state` answers a waiting `start` request in both cases.

## Expiry, updates and supervision

- `start` first runs `soloist.exe -V` and parses the build date from `(YYYYMMDD)`, or from the Unix build timestamp when the date is absent. From day 76 (14 days before the 90-day limit) a build is `PrepareUpdate`; from day 90 it is `Expired`.
- In the prepare window, once an online session is not `Playing`, the worker stops Soloist, installs the new build (same verify and swap path), and starts it again. One attempt is made per build date per run. An expired build, or exit code 10 at any point, publishes `BuildExpired`; `retry` or `install` downloads a fresh build.
- Unexpected exits and lost connections emit `Failed { Offline }` and restart with delays 1, 2, 4, 8, 16 and 30 seconds. A seventh consecutive failure gives up with `Failed` and waits for `start`, `retry` or `install`. A session online for 30 s resets the crash count.

## Limits

- **Host calls need `poll`.** Because the `music` system services are not `shareable`, a worker step that needs `Http`, `Processes`, `Archives`, `Desktop` or `Hashing` waits until the app calls `poll`. The shell pumps while any request is in flight, so install, key setup, start and restart progress while their request is pending. After a cancellation removes the last in-flight request, the abort's `HttpCancel` and the setup snapshot it restores wait for the next `poll` call. In live mode the shell keeps polling at 50 ms while the visible window has a player setup in `Starting`, `NeedsPairing`, `Downloading` or `Ready`, and at 250 ms while hidden to the tray, so background changes and crash restarts advance without a pending request. Other resting states wait for the next request or pump.
- `Poll` may block for the duration of one `Archives.extract` or `Desktop.verify_authenticode` call during install.
- A stale `soloist.key.saved` marker after the Soloist data directory is deleted leads to a start failure (`Failed`, exit code 1); submitting the key again replaces it.
- `shutdown()` stops Soloist when the process id is already recorded. A stop issued in the few milliseconds between process start and that record relies on the Windows job object.
- The Soloist protocol shape follows the public WebSocket reference; fragmented and coalesced frames, ping/pong and close are covered by tests, but split-packet and reconnect timing against the real executable are not.

## Tests

`blood test` runs five tests with no network, no real process and no clock or sleeps:

- Websocket accept key and SHA-1 vector, Upgrade validation, masked client frames, split and coalesced frames, fragmentation with interleaved ping, close and decoder limits.
- Event folding: auth, playback snapshot with audio quality, position extrapolation on pause, position sync, volume, options, device, queue cap and non-track skipping, unknown and malformed input, command builders.
- Rules: build date parsing, expiry boundaries, exit classification, restart delays and give-up, URL allowlist, key validation, setup after auth.

# storage

Live implementations of `music.Settings`, `music.LibraryCache` and `music.ArtworkStore`, plus
account cleanup and a size-limited diagnostic log. All files live under the app data folder,
`%LOCALAPPDATA%\Bloodify` on Windows (`std.sys.state_dir()` joined with
`music.product.DATA_DIR_NAME`).

## Layers

`storage.Live` groups the three parameterless live layers:

```blood
provide { storage.Live, std.sys.Threads.Live, <Http, Env, Fs, Clock layers> } { ... }
```

- `storage.Settings.Live` (`music.Settings`)
- `storage.LibraryCache.Live` (`music.LibraryCache`)
- `storage.ArtworkStore.Live` (`music.ArtworkStore`)
- `storage.ArtworkStore.WithLimits(limits)` exposes `ArtworkLimits` so tests and diagnostics can
  use smaller cache limits. The live layer uses `ArtworkLimits.defaults()`.

The package declares `caps: [.Fs, .Clock, .Env, .Scheduler]`: files, timers, the app data folder
and one worker thread per service. `apps/desktop/package.blood` grants the same set on its
dependency edge and holds them in its own `caps`.

The package depends only on `music` and the pure-Blood `image` package (0.1.0, pinned in
`package.lock`). There is no `ffi`. `image` decodes JPEG/PNG/GIF/WebP/BMP/QOI/PPM/TGA/TIFF to
straight RGBA8 and resizes with Lanczos3 in pure Blood.

## Files and formats

| File | Format and rules |
|---|---|
| `settings.json` | JSON object. Missing fields take `Preferences.defaults()` values; numeric fields decode wide and pass through `Preferences.sanitized`; the client ID is cleared if longer than 128 bytes or not printable ASCII. A missing file gives defaults. A damaged or oversized file (over 64 KiB) is renamed to `settings.json.bad` (one bounded backup) and replaced with a defaults file. |
| `library.cache` | Versioned JSON snapshot, `CACHE_VERSION` (`2`) and `saved_at_ms` stamped by the layer. Stores playlists, saved albums, followed artists, the lists played last, the last song, Home's recent plays, top tracks and top artists, and when each section was fetched; `CachedLibrary` has no liked songs. Maximum 8 MiB. A snapshot older than `LIBRARY_CACHE_MAX_AGE_MS` (24 h) reads back with only the played lists, the last song and the remembered releases. A damaged or unknown-version file is discarded and reads as `.None` |
| `artwork\*.art` | One decoded RGBA8 bitmap per URL and requested size, written with the key, width, height, pixels and an FNV-1a checksum. `LoadDisk` validates the magic, version, key, lengths and checksum; a corrupt file is removed and the request transparently re-downloads it. |
| `rate-gate` | Wall-clock milliseconds until a long Spotify rate limit or quota wait ends, at most 64 bytes. Missing or damaged content reads as `0`. It survives sign-out because the Personal app quota belongs to the client ID. |
| `bloodify.log` | Diagnostic log, at most `LOG_LIMIT_BYTES` (256 KiB). |
| Soloist folders, credentials | Not touched by storage. Credentials belong to `Secrets`; Soloist data belongs to `packages/soloist`. |

Every write that replaces a file goes through `std.sys.Fs.write_atomic`: a sibling temporary file
is written first and renamed over the target, so a crash cannot leave a half-written file.

## Artwork rules

- Only `https` URLs with a host and at most 1024 bytes are accepted; anything else fails with
  `Problem.NotFound` without touching the network. Failed downloads map `Offline` from `Http` to
  `Offline`, HTTP 404/410 and unsupported/damaged images to `NotFound`, and other statuses,
  truncated responses and unexpected failures to `Unexpected`.
- `want_px` is clamped to `1..=1024`. A source that is not square is cut to its middle square, because
  covers are drawn in square boxes, and then scaled to `want_px` (up or down); the result is capped
  at 1024 x 1024 pixels (4 MiB). Files written before the cut have version 1 and are downloaded again. Requests larger than that or images the decoder rejects answer `NotFound`.
- After `set_display_scale`, rows and cards are decoded with `music.artwork_pixels`, never above
  the size asked for.
- Pages ask for `music.ARTWORK_ROW_PX` (192), `music.ARTWORK_CARD_PX` (512) or
  `music.ARTWORK_LARGE_PX` (1024), and `music.Artwork.image_for` moves large requests to the larger
  copy in a Spotify CDN address (for example the original upload behind a 640 pixel album cover).
  When a download or decode fails with a missing or unusable image, the store retries the next
  smaller copy from `music.artwork_fallback_url` (master to 640 to 300 to 64) before answering the
  failure; the answer and cache key keep the requested URL.
- Downloads are bounded to `ARTWORK_MAX_DOWNLOAD_BYTES` (8 MiB) and decode uses
  `ARTWORK_MAX_SOURCE_PIXELS` (16 million pixels).
- The cache key is `want_px` + URL, so a bitmap is kept at the size being shown. Concurrent
  `get` calls for the same key share one job, one download and one decode; every waiter gets its
  own `Ready` event. One job accepts at most 32 waiters (`ARTWORK_MAX_WAITERS`) and the store
  holds at most 256 jobs, queued events and pending `cache_info`/`clear_cache` operations
  (`ARTWORK_QUEUE_LIMIT`); requests past those bounds are answered at once with
  `Problem.Unexpected` (`too many requests share this artwork` or `the artwork store is busy`).
- A cached `.art` file whose recorded width or height passes 4096 pixels is treated as corrupt.
- The memory cache is LRU with a byte limit `ARTWORK_MEMORY_LIMIT_BYTES` (8 MiB, overridable in
  `ArtworkLimits`). The disk cache is LRU by file modification time, with its limit read from
  `Preferences.cache_limit_mb` in `settings.json` (falling back to `music.ARTWORK_DISK_LIMIT_BYTES`,
  512 MiB, when the file is missing or damaged), or fixed by `ArtworkLimits.disk_bytes`. On every
  hit or write the file's modification time is stamped from the clock so LRU order is
  deterministic under a test clock.
- `cache_info` scans the artwork folder and answers `bytes_on_disk`, `entries` and `limit_bytes`.
  `clear_cache` clears the memory cache, deletes every `.art` file, increments the cache epoch so
  older in-flight downloads do not write disk afterwards, and answers `Cleared`.
- `cancel(owner)` removes that owner's queued answers, removes it from waiter lists and pending
  `cache_info` / `clear_cache` requests, marks jobs whose last waiter left as cancelled, and calls
  `music.Http.cancel` for their downloads. The worker checks the cancelled marker before network
  work, decode and disk writes.

## Account cleanup

`storage.clear_account()` is the synchronous on-disk sign-out cleanup. It removes:

- `%LOCALAPPDATA%\Bloodify\library.cache`
- `%LOCALAPPDATA%\Bloodify\artwork` and everything in it (cached `.art` files and stale temporary
  files)

It leaves `settings.json`, `settings.json.bad`, `rate-gate`, `bloodify.log`, Soloist's folders and
Windows Credential Manager entries alone. The desktop calls it after `Account.sign_out` answers
`SignedOut` (or before switching accounts). Because the live `ArtworkStore` also holds decoded
artwork in memory, the same sign-out path also sends `ArtworkStore.clear_cache` and
`LibraryCache.clear` so the in-memory copies are dropped and the worker deletes cached files
through the service.

## Diagnostic log

`Logger.at(path, limit)` writes to any path; `Logger.app()` uses
`%LOCALAPPDATA%\Bloodify\bloodify.log` with `LOG_LIMIT_BYTES` (256 KiB). `Logger.write(level,
message)` appends one line (`2026-12-30 16:45:02.317 WARN <message>`, in local time) atomically and
`Logger.write_all(entries)` several in one write. `last_line` reads the newest one. Writing drops the oldest whole
lines when the file would pass the limit, and caps a single line so the file never exceeds the
limit. Filesystem errors are ignored; logging never fails its caller.

`redact(message)` scrubs every message before writing: it keeps printable ASCII, bounds the
message to 400 bytes, replaces email addresses, URLs, tokens containing sensitive words
(`token`, `secret`, `password`, `authorization`, `bearer`, `api_key`, `client_id`, `refresh`,
`access_key`, `key`) and 24+ byte credential-shaped runs with `<redacted>`, and redacts the word
after a sensitive word. Redaction keeps going through a sensitive scheme word, so
`Authorization: Bearer x` hides both the scheme and the value. Storage logs only short storage
event messages; it never logs tokens, keys, emails, client secrets or listening history.

## Threading model

Each live layer owns one dedicated OS thread started with `std.sys.Thread.spawn`:

- Service ops (`load`, `save`, `store`, `clear`, `get`, `cache_info`, `clear_cache`, `cancel`,
  `poll`) run on the caller (interface) thread and never block on disk, network or image work.
  They allocate a `RequestId` at once, append it to the service's active set, push a job into a
  bounded `Channel` (256 slots), and return. If the job channel is full or closed the request is
  answered immediately with an `Unexpected` failure event.
- The worker owns all filesystem work, image decode/resize, cache eviction and checksum work.
  Waiting on a download uses a bounded `Channel<HttpEvent>` created by the caller and passed in
  the job; the worker polls `recv_timeout` in 100 ms slices so cancellation and layer shutdown do
  not wait out an HTTP timeout. `music.Http` is not a `shareable service`, so `Http.send` is
  called once on the caller side (it is non-blocking by contract) and the worker waits on the
  event channel.
- Worker results go to a bounded queue (256) behind a `Shared<Mutex<...>>` shared with the
  caller. Settings and library cache share their active-request list with the worker so
  cancelled jobs are skipped and late results are dropped before becoming events. Artwork keeps
  waiter lists on the caller side, so deduplicated jobs expand into one `Ready` per waiter.
- `poll(max)` only drains at most `max` events from the bounded queue on the caller. All event
  queues drop the oldest event past the 256 bound, like the in-memory layers.
- When a layer is dropped, `defer` closes the job channel and joins the worker. The artwork
  layer also marks every in-flight job cancelled and calls `music.Http.cancel` for its downloads
  so shutdown cannot be held up by a slow response.

Tests drive the real layers with `std.sys.Env.Test`, `std.sys.Clock.Test`,
`std.test.TempDir` and a fake `music.Http` layer; they poll with a fixed iteration bound and use
no network, real clock or sleep.

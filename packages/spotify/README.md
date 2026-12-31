# spotify

Live `music.Account` and `music.Catalog` over the Spotify Web API. It handles PKCE sign-in, token refresh, every Web API call the app makes, paging, duplicate joins and cancellation.

## Providing the layers

`spotify.Live` is a layer group containing `Core.Live`, `Account.Live` and `Catalog.Live`. The two public layers forward to one core instance, so Account and Catalog share tokens, refresh coordination, duplicate joins and cancellation.

It needs the live layers for:

- `music.Http`, `music.Secrets`, `music.Hashing` and `music.Desktop`
- `std.sys.Net`, `std.sys.Clock` and `std.sys.Threads`

In the desktop program, provide `spotify.Live` together with the live `windows_host` layers and the standard Net, Clock and Threads providers. Tests use the in-memory Music services plus the small fake `Http` layer in `spotify_tests.blood`.

The package declares `caps: [.Net, .Clock, .Scheduler]`: `.Net` and `.Clock` cover the HTTP calls, timers and loopback listener, and `.Scheduler` covers the worker thread. `apps/desktop/package.blood` grants the same set on its dependency edge and holds them in its own `caps`.

## Threading model

Service calls run on the UI thread inside `on`. Every call returns a `RequestId` at once and only takes a short state lock and, where needed, pushes a job into the bounded job queue (256). It never waits for the network.

The layer starts one worker and three readers (`READERS`) with `std.sys.Thread.spawn`. The worker owns the job channel and runs one job at a time, in order. A read goes to the readers instead when `can_read_aside` allows it: the tokens are loaded and valid, and no change or account job is waiting that the read should see. A change or account job first waits for the reads submitted before it, so nothing answers later with older data. Playback jobs change nothing a read answers and wait for nobody.

Only one thread refreshes the tokens (`CoreState.refreshing`), because Spotify can replace the refresh token and a second exchange with the old one would end the session. A thread that waited finds the new access token and uses it.

The worker also polls an active sign-in callback listener on a 25 ms timeout slice. When the layer is dropped, `stop_runtime` sets the shutdown flag, closes both job queues, joins the threads, drains pending host operations and releases the shared state. The worker closes the callback socket on every exit path.

Bounded queues sit between the threads and `poll`:

- The job queue and the read queue (256 each) carry submitted work.
- The host queue (128) carries calls the worker cannot make itself.

Each service has its own bounded result queue (256, matching `music.memory.MEMORY_QUEUE_LIMIT`). `poll(max)` drains at most `max` answers for its service and also runs queued host calls.

### Why host calls run in `poll`

`music.Http`, `music.Secrets`, `music.Hashing` and `music.Desktop` are plain services, not `shareable` services. `Thread.spawn` refuses to let a worker call a non-shareable service, and a shareable wrapper cannot forward to one. So the worker does everything it can with shareable services (`std.sys.Net` and `std.sys.Clock`): waiting on HTTP event channels, parsing, state changes, timers, the loopback listener and JSON work.

Calls that must touch `music.Http`, `music.Secrets`, `music.Hashing` or `music.Desktop` go through the host queue:

- `Http.send` starts background work in WinHTTP and returns at once. The worker then blocks on that request's channel; only starting the call needs the host pump.
- `Secrets.read`, `Secrets.save`, `Secrets.delete` and `Desktop.open_url` are short synchronous calls. They run in `poll` when the UI pumps.
- `Account.sign_in` computes the random verifier, state and SHA-256 challenge before queueing the job, because those hashing calls are also non-shareable.

This means the background pump must keep running while a request is outstanding and after `Session.SigningIn { url }` is delivered until sign-in finishes with `Active` or a `Problem`, because the code exchange needs a host call to `Http.send`. The shell's adaptive pump covers both cases: it ticks at 16 ms while requests are tracked, at 50 ms while the visible window is signing in, and whenever a worker calls `music.Wake.notify()`. Marking `Http`, `Secrets`, `Hashing` and `Desktop` as `shareable` in `music` would remove this constraint and let the worker call them directly.

## Sign-in

- PKCE S256. Verifier and state come from `music.Hashing.random_bytes` (64 and 32 bytes, base64url without padding); the challenge is base64url(SHA-256(verifier)).
- The authorize URL uses `music.product.SPOTIFY_AUTHORIZE_URL`, the trimmed client ID, `code_challenge_method=S256`, state, and the scopes in `OAUTH_SCOPES`. It asks for every Web API scope that gives a Personal app something: playlists, library, follows, recently played, top items, playback state and control, playback position and playlist covers. `user-read-email` and `user-read-private` are left out because Spotify never returns that data to Personal apps. The scopes are saved with the tokens, and a record with other scopes answers `Session.Expired`.
- The loopback listener binds `127.0.0.1`, first on port 8989 and otherwise on an ephemeral port. The redirect URI uses the chosen port and `music.product.OAUTH_REDIRECT_PATH`; `localhost` is never used.
- The callback checks the path and state, answers with a small HTML page on success or failure, and closes the listener on success, cancel, sign-out and after five minutes.
- The token exchange is form-encoded at `music.product.SPOTIFY_TOKEN_URL` with no client secret. Tokens are saved only through `music.Secrets` under `music.product.SPOTIFY_CREDENTIAL_TARGET`. The stored JSON also keeps the account id, display name and wall-clock expiry so a restart can restore the `Active` session. Tokens never appear in logs, errors, detail strings or files.
- Session transitions are `SigningIn { url }`, then `Active { account_id, display_name }` or a `Problem`; `invalid_grant` on refresh clears stored tokens and emits an ownerless `Session.Expired`.

## Tokens and errors

- Access tokens refresh 60 seconds before expiry. A `401` refreshes once and retries once.
- A rotated refresh token from a token response replaces the stored one. Network errors, `429` and `5xx` keep the tokens. `invalid_grant` deletes them and reports `Problem.SessionExpired`.
- A failed refresh fails every other queued catalog request with the same problem rather than retrying once per request.
- `403` maps to `Problem.NotAllowed`, `404` to `NotFound`, `429` with `"reason": "QUOTA_EXCEEDED"` to `QuotaExhausted { retry_after_ms }`, any other `429` to `RateLimited { retry_after_ms }`, and transport, TLS and timeout failures to `Offline`. Other statuses become `Unexpected` with the status only.
- `Retry-After` accepts delay-seconds and an IMF-fixdate HTTP-date. A `429` closes a wall-clock gate until the wait expires and remembers whether a quota caused it. Jobs submitted while the gate is closed answer at once with the remaining wait as `QuotaExhausted` or `RateLimited` and send no request; `Catalog.restore_gate` restores a saved deadline after a restart.
- Successful read answers stay in memory for five minutes, up to 64 entries keyed by `catalog_key`. A repeated read answers from there and counts as a cache hit; library edits, sign-out and a new sign-in clear the cache. `Catalog.stats()` reports HTTP requests started and cache hits for this run. Devices and write jobs are never cached.
- `library_contains` keeps up to `PRESENCE_CACHE_MAX` (4096) per-URI answers in memory for the run. A batch asks Spotify only for URIs it has not checked yet, fills the rest from that cache and updates it when a track is saved, an album is saved or an artist is followed. The cache clears on sign-out and a new sign-in.

## Web API coverage

| Area | Requests |
|---|---|
| Playlists | `GET /me/playlists`, `POST /me/playlists`, `GET /playlists/{id}`, `PUT /playlists/{id}` |
| Playlist items | `GET`, `POST`, `PUT`, `DELETE /playlists/{id}/items` |
| Library | `GET /me/tracks`, `GET /me/albums`, `GET /me/following`, `PUT /me/library`, `DELETE /me/library`, `GET /me/library/contains` |
| Albums | `GET /albums/{id}`, `GET /albums/{id}/tracks` |
| Artists | `GET /artists/{id}`, `GET /artists/{id}/albums` |
| Playback | `GET /me/player/devices`, `PUT /me/player/play`, `PUT /me/player` |
| Search and profile | `GET /search`, `GET /me`, `GET /me/player/recently-played`, `GET /me/top/tracks`, `GET /me/top/artists` |

Spotify can answer a song as its music video, with a still of the video in place of the cover. Pages of songs replace those with the album and cover of the release, found with one search per song (at most eight per page). A search takes 160 to 440 ms and the page waits for it, so the shell keeps `Catalog.known_releases` in the library cache and hands it back with `remember_releases` at the next start. Signing out forgets it. When nothing matches, the still stays.

Each page size is clamped to the endpoint cap (playlists 50, library lists 50, playlist items 100, album tracks 50, artist albums 10, search 10 per kind, recently played 50, following 50). Search uses its own next cursor per kind. Cursor-based following and recently played pages walk from the previous cursor when the caller skips ahead. Library checks batch at most 40 URIs per request, reuse checked URIs within a run (see above), and return one result per input URI in order; playlist URIs always answer `false`.

Parsers treat responses as untrusted: missing and null fields fall back to defaults, unknown album types become `Album`, episodes and invalid items are skipped, local tracks stay visible with a synthetic track URI and `playable = false`, restrictions or `is_playable = false` mark tracks unplayable, and malformed JSON becomes `Unexpected` without echoing the body.

## Tests

`spotify_tests.blood` has native tests, among them one where several reads meet an expired token together: PKCE helpers and the authorize URL, token response parsing and rotation shape, defensive catalog parsing including local tracks and page caps, HTTP and transport problem mapping including both `Retry-After` forms and `QUOTA_EXCEEDED`, duplicate joins and cancellation with queued-answer dropping and the gate, and live-layer tests over a scripted fake `Http` layer covering session restore/sign-out, duplicate page joining, proactive refresh, `403` mapping, `401` refresh-and-retry with a rotated refresh token, a quota gate that fails later reads without another request, a repeated read served from the in-memory cache and library checks that reuse known URIs and follow saves. They use `std.sys.Clock.Fixed`, the in-memory Music layers and no network or sleeps.

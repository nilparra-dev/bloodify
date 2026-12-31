# spotify

The live `Account` and `Catalog` services, over the Spotify Web API: sign-in, library, search, devices and starting a list. Provide `spotify.Live` to use both. They share one core, with the same tokens and queue.

## Threads

Calls return at once and queue a job. One worker runs the jobs in order, and three readers run reads at the same time when no earlier change could affect them.

The worker can't call `Http`, `Secrets`, `Hashing` or `Desktop`, because Blood only lets the interface thread use them. It queues those calls and `poll` runs them, so `poll` must keep running while a request or a sign-in is open.

Only one thread refreshes the tokens. Spotify can replace the refresh token, and a second refresh with the old one would end the session.

## Sign-in

- OAuth with PKCE, with no client secret. The browser returns to `127.0.0.1:8989`, or to another free port when that one is taken. The listener closes after five minutes.
- Tokens are saved only in Windows Credential Manager, together with the permissions they were given. If `OAUTH_SCOPES` changes, the saved sign-in counts as expired.
- Tokens refresh a minute before they expire. A `401` refreshes and tries again once.
- `invalid_grant` deletes the tokens and asks for a new sign-in. Network errors, `429` and `5xx` keep them.

## Failures

| Spotify answers | Problem |
|---|---|
| `401` after a refresh | `SessionExpired` |
| `403` | `NotAllowed`: the account was not added to the developer app |
| `404` | `NotFound` |
| `429` with `QUOTA_EXCEEDED` | `QuotaExhausted` |
| Any other `429` | `RateLimited` |
| No connection or a timeout | `Offline` |

After a `429`, every request answers at once with the time left and nothing is sent until the wait ends.

## Limits

- Pages are cut to Spotify's maximum: 50 for most lists, 100 for playlist songs, 10 for search and artist albums.
- Reads are kept for five minutes, up to 64 answers. Hearts are kept until the app closes, up to 4,096.
- Songs that arrive as a music video get their real cover from a search, at most eight per page. Each takes 160 to 440 ms and the page waits for it, so the results are saved in the library cache.
- Responses are not trusted. Missing fields get a default, unknown items are skipped and broken JSON fails without being logged.
- Personal developer apps get no follower counts, top tracks of an artist, related artists or recommendations. The artist page finds songs with a search.

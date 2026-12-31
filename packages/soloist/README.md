# soloist

The live `Player` service. It installs [Soloist](https://developer.spotify.com/documentation/soloist), Spotify's player without a window, keeps it running and talks to it over a local WebSocket. Provide `soloist.Player.Live` to use it.

| File | Holds |
|---|---|
| `layer.blood` | The service and the queues between threads |
| `worker.blood` | The worker thread: install, start, connect and restart |
| `protocol.blood` | Soloist's messages to our types, and our commands to its JSON |
| `ws.blood` | The WebSocket protocol |
| `rules.blood` | Decisions without I/O: expiry, restarts, allowed address and key format |

## Threads

One worker owns the process, the socket and the timers. Calls queue a job for it and return at once. It can't call `Http`, `Processes`, `Archives`, `Desktop` or `Hashing` itself, so `poll` runs those for it on the interface thread. Install and start move forward only while the app polls.

Every request gets exactly one `Command` answer. `setup` waits to answer until Soloist is ready, needs approval or has failed.

## Install and start

- Soloist is downloaded only from `product.SOLOIST_DOWNLOAD_URL`, without redirects. It must carry Spotify's signature before it replaces the old copy, which comes back if the swap fails.
- The API key goes to `soloist.exe setup-api-key` through standard input, never as an argument, because other programs can read those. Bloodify doesn't keep it.
- Soloist listens only on `127.0.0.1`, on a random port that it writes in `ws.port`.
- After a crash or a lost connection it restarts after 1, 2, 4, 8, 16 and 30 seconds, then gives up until someone tries again. Thirty seconds online resets the count.
- Versions expire after 90 days. From day 76 the worker installs a new one when nothing is playing, once per version and run. Exit code 10 also means expired.

## What to know about Soloist

- It announces a queue change with only 10 songs, in the same event that answers `get_queue`. The worker asks for the full queue each time and publishes only that.
- Repeat takes two commands. The request is answered when both are.
- It reports the stream quality but can't change it.
- It refuses every command until someone approves it from a Spotify app.
- It announces at most eight network addresses, so phones miss a PC with more. `Desktop.announce_player` announces it under the PC's name until it is approved.
- The download has no known size, so its progress can't be shown.

## Files

In `%LOCALAPPDATA%\Bloodify`: `soloist.exe`, its data in `soloist\`, its cache in `soloist-cache\`, and `soloist.key.saved`, which only marks that a key was accepted. `soloist.zip`, `soloist.exe.new` and `soloist.exe.old` exist only during an install.

# storage

The live `Settings`, `LibraryCache` and `ArtworkStore` services, the saved request limit and the log. Provide `storage.Live` to use the three services. Each has its own thread, so calls never wait for the disk.

## Files

In `%LOCALAPPDATA%\Bloodify`:

| File | Holds |
|---|---|
| `settings.json` | Preferences. Missing fields get their default. A damaged file is kept as `settings.json.bad` and replaced |
| `library.cache` | Playlists, albums, artists, Home's sections, the last song and the last lists played. After 24 hours, only the last song, those lists and the covers found for music videos are used. At most 8 MiB |
| `artwork\*.art` | One decoded cover per address and size, with a checksum. A damaged one is downloaded again |
| `rate-gate` | When Spotify's request limit ends. It survives signing out, because the limit belongs to the developer app |
| `bloodify.log` | The log, at most 256 KiB. The oldest lines go first |

Files are written beside the old one and then renamed, so a crash can't leave half a file. Raise `CACHE_VERSION` when the format of `library.cache` changes.

`storage.clear_account()` deletes the library and the covers when the user signs out. It leaves the settings, the log and Soloist alone.

## Covers

- Only `https` addresses are accepted. Downloads stop at 8 MiB.
- Requests for the same cover and size share one download. At most 32 can wait for it, and the store holds 256 jobs. Past that they fail at once.
- Covers that are not square are cut to the middle.
- Memory holds 2 MiB and the disk 512 MB by default. The least used go first.
- If a large copy is missing or damaged, the store tries the next smaller one.

## Log

`redact` cleans each line before it is written. It hides addresses, emails, anything that looks like a key, and the words after ones such as `token` or `Authorization`. Writing never fails its caller.

# Using Bloodify

## Set it up

The guide opens the first time and saves your progress. It takes about five minutes.

1. **Connect your account.** Create an app in the [Spotify developer dashboard](https://developer.spotify.com/dashboard) and add this redirect address exactly: `http://127.0.0.1:8989/callback`. Paste its client ID in Bloodify and sign in. If someone added you to their app, use the client ID they gave you.
2. **Turn on playback.** Bloodify downloads Soloist, Spotify's player without a window. Create a key on the [Soloist page](https://developer.spotify.com/dashboard/soloist) and paste it. Soloist keeps the key. Bloodify does not.
3. **Approve the player.** In the Spotify app, open the devices menu and choose **Bloodify**. You can do it on this PC or on a phone on the same network, and only once. In the same menu, set the device to **Lossless** or **Very high**.

If a phone does not list Bloodify:

- **iPhone:** turn on Spotify in **Settings > Privacy & Security > Local Network**, then close Spotify and open it again.
- Use the same Wi-Fi as the PC, not a guest network or a VPN.
- In Windows, set the Wi-Fi as a **private** network, and allow Soloist if Windows asks.

A Spotify developer app works for its owner and up to five people added by hand.

If something fails later, Bloodify takes you back to the step that needs attention. You can also open **Set Up Playback** in the sidebar.

## Play music

- Double-click a song, or select it and press `Enter`, to play it and the ones after it.
- Right-click a song to queue it, save it, add it to a playlist or copy its link.
- Click a column title to sort a list. Click again to reverse it, and once more to go back.
- **Find in this list** filters by title, artist or album. Sorting and filtering cover the first 2,000 songs.
- You can rename your own playlists, and add, remove and reorder their songs. Removing has an Undo.
- Click the small cover in the player bar for a larger one, or drag it up for the now playing screen.
- The devices button moves the music to another of your Spotify devices.

Bloodify opens where you left it, with the same song, second and volume.

## Shortcuts

| Keys | Action |
|---|---|
| `Ctrl+K` | Search your library and Spotify, or run a command |
| `Space` | Play or pause |
| `Ctrl+Left`, `Ctrl+Right` | Previous and next song |
| `Ctrl+Up`, `Ctrl+Down` | Volume |
| `Ctrl+Enter` | Queue the selected result in the command palette |
| `Esc` | Close a menu, a dialog or the now playing screen |

Media keys work too, and the taskbar preview has playback buttons.

## Tray

Closing the window keeps the music playing from the icon beside the clock. Turn this off with **Close to tray** in Settings. The icon's menu has the playback controls and a sleep timer.

## Language

Bloodify is in English and Spanish. It follows the language of Windows, and you can choose another in **Settings > Appearance**. The notes of each version are only in English.

## Updates

An installed copy looks for a new version once a day and downloads it. It checks the signature before accepting it and installs it the next time you open the app. After an update, a banner takes you to what changed.

To update sooner, open Settings and choose **Check for updates**, then **Restart and update** when it is ready. Pause the music first, because the app closes for a moment.

If the new version does not start, the previous one comes back.

## Known limits

- Spotify shares up to 80 songs of the queue and does not let other apps reorder or remove them.
- Playing from Liked Songs queues up to 100 songs at a time.
- Spotify can send less quality than you chose. Settings and the now playing screen show what arrives.

## Where your data is

| What | Where |
|---|---|
| Settings, covers, log and Soloist | `%LOCALAPPDATA%\Bloodify` |
| Spotify sign-in | Windows Credential Manager, as `Bloodify.SpotifyTokens` |

Signing out deletes the saved library, covers and sign-in. The uninstaller removes the app, Soloist and the caches, and asks before deleting your settings, sign-in and player setup. If you keep them, a new install does not ask for them again.

If something goes wrong, `%LOCALAPPDATA%\Bloodify\bloodify.log` says why.

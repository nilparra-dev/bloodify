# Logo and app icon

The logo is a flat "B" set in Anton, in bone (`#f6e9da`) on black, with blood poured over its top edge and running down. It stays away from Spotify's green, circle and waves, and from the Blood language's drop and wordmark. Bloodify is not an official product of either.

| File | Use |
|---|---|
| `logo/master.png` | The rendered logo at 2048 px; everything else comes from it |
| `logo/logo.png` | 512 px, shown on the welcome screen and in Settings, and installed with the app |
| `app.ico` | Windows icon from 16 to 256 px; copied to `apps/desktop/app.ico` for the executable and used by the installer |
| `app-icon.png` | 256 px PNG of the icon |
| `logo/name-dark.png`, `logo/name-light.png` | The name with the logo as its B, at the top of the README in each theme of GitHub |
| `screenshot.png` | Home with the library of `--demo`, for the README |
| `make-icon.py` | Makes `logo.png`, `app.ico` and `app-icon.png` from the master |
| `logo/make-name.py` | Makes the two from the master; it says how to run it |
| `logo/make-model.py`, `logo/make-render.py` | Model the blood and render the master with FrameForge |

From 32 px up the icon is the logo itself. At 16, 20 and 24 px the blood turns to a blur, so `make-icon.py` holds a flat drawing for each of those sizes. After changing the master or a drawing, run from the repository root:

```powershell
python assets\make-icon.py
```

Entries up to 128 px are stored as uncompressed 32-bit DIBs with an AND mask, and the 256 px entry is PNG-compressed, which is the standard layout Windows expects in an `.ico` file.

Anton is under the SIL Open Font License. Only its outline is used in the pictures, so the font file is not in the repository; `make-model.py` says where to get it.

# Fonts

`fonts/` holds the bundled fonts and their licences. The Inter files are made by `make-fonts.py` from Inter's variable font; the script says where to get it and how to run it. Never replace them with Inter's ready-made static files, whose hinting distorts small text on Windows.

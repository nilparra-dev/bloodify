# App icon

The Bloodify mark is a near-white geometric "B" (`#fafafa`) on a Blood red (`#dc1f3a`) rounded tile. It stays away from Spotify's green, circle and waves. The tile and the 30-unit stroke are sized so the letter still reads at 16 px and in the taskbar.

| File | Use |
|---|---|
| `app.ico` | Source Windows icon with 16, 24, 32, 48, 64, 128 and 256 px entries; copied to `apps/desktop/app.ico` for the executable and used by the installer |
| `app-icon.png` | 256 px PNG for docs and the website |
| `make-icon.ps1` | Draws both files with `System.Drawing` on Windows PowerShell 5.1 |

Change the mark in `make-icon.ps1`, then regenerate both files from the repository root:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File assets\make-icon.ps1
```

Entries up to 128 px are stored as uncompressed 32-bit DIBs with an AND mask, and the 256 px entry is PNG-compressed, which is the standard layout Windows expects in an `.ico` file.

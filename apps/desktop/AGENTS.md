# Desktop app

Rules for the interface. The general ones are in the [root AGENTS.md](../../AGENTS.md).

## Features

Each feature folder has `State`, `Msg`, `draw` and `on`. The shell already calls them, so most changes stay inside the folder.

- Start requests in `on`, never in `draw`. Return how many you started with `Outcome.requested(n)`.
- Ignore routes, answers and images that are not yours. Every page receives all of them.
- Use one state enum per page (`Loading`, `Ready`, `Empty`, `Failed`), not several booleans.
- A feature reaches another only through `desktop.Msg`.
- Every sentence lives in `text.blood`, in English and Spanish. Pass it `pal.lang` when drawing and `ctx.lang` in `on`. Text kept in the shell between pages is written again in `App.sync_language`. Colours, sizes and durations live in `design.tokens`.
- Say how an action went with `design.toast`, which floats. A line added above the content moves every row, and the control that lands under a held pointer looks pressed.
- A list that can grow uses `v.list` with a `ui.VList`. `collection` is the example.
- A page that opens a menu or dialog sends `Player.Msg.ModalChanged`, so the player's shortcuts stay quiet.
- A feature that keeps a `ui.ImageId` lists it in `images_in_use`. The window reuses released ids, and a missing one shows the wrong cover.
- The shell owns volume, shuffle, repeat and window placement. A new setting that the shell changes goes in `adopt_preferences`.

## Drawing

- Check pages at 880 and at 1920 points wide.
- Draw edges `pal.hair` wide, which is one physical pixel at any scale.
- `ui` blends transparency in linear light, so white at 8% looks stronger than in a design tool. Use `veil`, or `Color.over_srgb` for opaque colours.
- Text sits at the top of tall boxes. Controls with a label use `design.label_pad`.
- Show focus only when moving with Tab: pass `focus_for: pal.focus_target(id)` and never set `pressed_border`. Text fields leave `focus_for` out.
- Don't fade in a panel that takes focus. `ui` refuses focus to invisible nodes, so fade the backdrop and let the panel rise.
- Page headers are the first row of their list. Count collection rows with `shown_rows`, not `list.shown()`.
- Keep endless animations small. The window is drawn with the processor, and what changes on every frame costs by its area.
- Use only the Bloodify name and logo, never Spotify's.

## Clicks

- A play button over a card is a sibling on top of it, not a child. `design.cover_card` does this.
- A control with `on_drag` gets no click. `player.drag_msg` turns a press that stays put into one.
- `v.is_hovered` is true only for the exact control under the pointer.
- An overlay covers only the box it is drawn in, so the devices menu is drawn from the shell's root.
- Anything that shows a pause symbol sends `Player.Msg.PlayOrPause` or `ToggleList`, so a click does what the symbol says. `Screen.now` says what is playing.
- To play a song inside a list send `Player.Msg.PlayFrom`. Soloist's own `play` stops after that song.

## Window

- Resize it with `windows_host.place_window`. `ui.Window.set_logical_size` leaves the interface drawn at the old size.
- Native calls need `windows_host.app_window()`, not `Runner.window_handle`.
- The whole title bar drags the window except `shell.HISTORY_BUTTONS`. Move that rectangle with the buttons.
- `windows_host.prewarm()` and `use_plain_text()` run before the window opens. They save start time and memory.
- A new taskbar button or tray item needs an arm in `tray_action`. One that another launch can send also goes in `k_commands` in `wh_taskbar.c`.

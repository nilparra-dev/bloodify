# design

Tokens, bundled fonts, icons and components for the Bloodify interface. It draws on `ui` directly and takes a `design.Palette`, so every screen follows the dark, light and Follow Windows themes without literal colours, sizes or font names.

- `tokens.blood`: palettes, type scale, weights, font registration, spacing, radii, layout sizes, control sizes and the focus ring.
- `icons.blood`: outline icons drawn with `ui.canvas` at 16 and 20 px.
- `components.blood`: buttons, text field, switch, segmented control, menu, dialog, tooltip, toast, scroll area, divider, empty state, error state and skeleton.
- `music.blood`: artwork, song row, collection header, sidebar item, seek bar, volume slider and playing indicator.
- `design_tests.blood`: headless tests for token contrast, icons, keyboard activation and inert disabled controls, search field keys, song row names and roles, and the seek bar contract.

```blood
let pal = design.resolve(prefs.theme, windows_is_dark)
```

`design.dark()`, `design.light()` and `design.resolve(mode, windows_is_dark)` keep working as before. `design.is_dark(mode, windows_is_dark)` picks the window chrome.

## Tokens

`Palette` holds `backdrop`, `panel`, `card`, `raised`, `selected`, `groove`, `plate`, `track`, `raised_strong`, `text`, `text_muted`, `text_faint`, `border`, `border_strong`, `hover`, `pressed`, `button_edge`, `accent`, `accent_text` and `scrim`, the control shadow strength, and the flags `pointer_down` and `keyboard`. `on_accent()` is the white ink for anything on `accent` (4.9:1). `accent_text` is the red for small text on `panel` and `raised`. Never put `accent_text` on `raised_strong`: it falls below 4.5:1 in the dark palette. `text_faint` is only for placeholders and disabled text; light `text_faint` is `#6e6e6e` (5.1:1 on white, 4.9:1 on the `#fafafa` backdrop). Rows that stay clickable and selectable, such as unplayable collection and library rows, use `text_muted` instead.

Type uses Inter at sizes `TYPE_XS` (12), `TYPE_CONTROL` (13), `TYPE_BODY` (14), `TYPE_TITLE` (16), `TYPE_HEADING` (20), `TYPE_DISPLAY` (28) and `TYPE_HERO` (40), with weights `WEIGHT_REGULAR` (440), `WEIGHT_MEDIUM` (530) and `WEIGHT_BOLD` (670). `font(size, weight)` and `font_aligned(size, weight, align)` pick Inter. `numbers_font(size)` is the only function that picks the numbers face behind the `font_numbers` token.

`TEXT_SCALE` (1.0 by default) multiplies type sizes in those three functions and the fixed heights that hold text (sidebar items, page headers, song rows, the player bar, buttons, fields, switches, segmented controls and menu rows). Raising the token scales type and row heights together so larger text is not clipped; `text_scaled(pt)` applies the same factor to another vertical size. Text boxes with `.Fill` width wrap long titles and labels where the layout allows it.

Spacing is a 4 px scale (`SPACE_1` to `SPACE_12`, `space(steps)`). Radii are `RADIUS_SM` 4, `RADIUS_MD` 6, `RADIUS_LG` 8 and `RADIUS_XL` 12. Layout tokens cover the sidebar, song rows, player bar, page insets and window bounds. Control and music tokens cover every height, padding, icon size, artwork size, shadow and keyboard step used by the components.

## Fonts

The package bundles five files in `assets/fonts`:

| File | Face slot | Token |
|---|---|---|
| `Inter-Regular.ttf` | `FACE_INTER_REGULAR` (16) | `font(size, WEIGHT_REGULAR)` |
| `Inter-Medium.ttf` | `FACE_INTER_MEDIUM` (17) | `font(size, WEIGHT_MEDIUM)` |
| `Inter-Bold.ttf` | `FACE_INTER_BOLD` (18) | `font(size, WEIGHT_BOLD)` |
| `Inter-Display.ttf` | `FACE_INTER_DISPLAY` (20) | `font(size, WEIGHT_BOLD)` from `TYPE_HEADING` up |
| `OpenMono-Regular.ttf` | `FACE_NUMBERS` (19) | `numbers_font(size)` |

The Inter files are cut from the variable font by `assets/make-fonts.py`, at the exact weights above and without hinting. Inter's ready-made static files carry hinting, which Blood's Windows text code always applies and which bends small letters at 125% and 150% scale.

Licences ship beside them: `assets/fonts/Inter-LICENSE.txt` (Inter 4.1, SIL OFL 1.1, https://github.com/rsms/inter) and `assets/fonts/OpenMono-OFL.txt` (OpenMono 1.002, SIL OFL 1.1, https://github.com/anomalyco/openmono). `font_numbers` in `tokens.blood` is the only token naming OpenMono.

The Windows host (`pkg/ui/win/text_win.c`) loads `.ttf` and `.otf` files through DirectWrite `IDWriteFontSetBuilder1::AddFontFile` when a face slot is registered with a file path. `ui.app.Runner.font(face, spec, weight)` registers a face on every window and remembers it for later windows. `design.install_fonts` wraps that for the four files:

```blood
// apps/desktop/shell/app.blood, inside launch() after Runner.open
let runner = ui.app.Runner.open<ui.app.Main, desktop.Msg>()
design.install_fonts(mut runner, base_dir)
```

`base_dir` is the folder that contains `assets\fonts`. It can be the current working directory when the app is started from the repository root or from its install folder, or the executable's folder. `design.font_path(base_dir, file)` builds the full path and `design.font_files()` lists the registrations. The app must register the fonts before its first frame, because `font()` and `numbers_font()` return the user face slots above. If the bundled files are missing, the same slots can be filled with Windows families through `design.install_system_fonts(mut runner)` (Segoe UI for Inter, Consolas for the numbers face). A failed registration leaves a slot empty and its text draws nothing, so ship `assets/fonts` with the executable.

`ui.app.Runner.set_fonts(runner, fonts)` takes a `ui.app.FontSet`. `install_fonts` uses `runner.font` directly.

## Icons

`design.icon` draws an outline icon with `ui.canvas` strokes and triangles on a 24-unit grid. The Windows host has no outline symbol face (`v.icon` only handles files, emoji and pass-through glyphs there), so the set is drawn as vectors and stays identical in both themes.

38 icons are available: `Play`, `Pause`, `Next`, `Previous`, `Shuffle`, `Repeat`, `RepeatOne`, `Volume`, `Muted`, `Queue`, `Heart`, `HeartFilled`, `Playlist`, `Album`, `Artist`, `Search`, `Settings`, `Home`, `Library`, `Plus`, `Close`, `Check`, `ChevronLeft`, `ChevronRight`, `ChevronDown`, `ChevronUp`, `More`, `Copy`, `Clock`, `Download`, `User`, `Warning`, `Music`, `Theme`, `Power`, `Tray`, `Key` and `Devices`.

```blood
// Decorative: skipped by screen readers
design.icon(mut v, "play", .Play, design.IconSpec { size: design.ICON_SM, color: pal.text })

// Named image for a standalone icon
design.icon(mut v, "liked", .HeartFilled, design.IconSpec {
    size: design.ICON_LG,
    color: pal.accent_text,
    label: "Liked",
})
```

`IconSpec` has `size` (defaults to `ICON_SM`, 16), `color` and `label`. `ICON_LG` is 20.

## Shared behaviour

Every control takes `mut v`, a `key` (stable across frames), a `pal: design.Palette` and messages owned by the caller. Enabled controls:

- draw hover with the palette's `hover` or a shifted fill, and press with a deeper shift. Buttons use `pressed`, or `RAISED_PRESSED` over a raised fill, and primary buttons darken in both states;
- draw the toolkit focus ring only while the person moves with Tab (`pal.focus_target(id)`), never after a click;
- sink while held and spring back (`press_amount`);
- activate on Enter or Space when focused, and on click or accessibility `Activate`;
- expose a role and name to screen readers (`Button`, `Switch`, `TextField`, `Dialog`, slider range and value).

Disabled variants keep their size and their real control node and name (`Button`, `Switch`), so screen readers still hear what the control is. Buttons draw flat with their colours mixed towards the panel, and the other controls draw at `DISABLED_OPACITY`. All of them carry the `ui.DISABLED` flag and are inert: clicks, keys and accessibility activation do nothing. Text that the user reads comes from `apps/desktop/text.blood`. The design package stores no sentences.

### button

```blood
design.button(mut v, "play", "Play", design.ButtonSpec { kind: .Primary, icon: .Some(.Play) }, pal, .Play)
design.button(mut v, "cancel", "Cancel", design.ButtonSpec { kind: .Ghost }, pal, .Dismiss)
design.button(mut v, "delete", "Delete playlist", design.ButtonSpec { kind: .Secondary, disabled: true }, pal, .Dismiss)
```

`ButtonSpec`: `kind` (`.Primary`, `.Secondary`, `.Ghost`, default `.Secondary`), `size` (`.Xs`, `.Sm`, `.Md`, `.Lg`, heights 24, 28, 32, 36 and side padding 9, 11, 13, 15), `icon` (`.None` or `.Some(Icon)`), `disabled` and `fill` (fills the parent width). Primary is the blood-red `accent` fill with `on_accent()` text. It runs from `SHEEN_ALPHA` white at the top to `SHADE_ALPHA` black at the bottom. Buttons side by side share one size, so keep the default `.Md` for buttons with text. Use one primary button per view. Delete actions use `.Secondary` or `.Ghost`, name what they remove and offer undo or a confirmation.

### icon_button

```blood
design.icon_button(mut v, "mute", "Mute", .Muted, design.IconButtonSpec { kind: .Ghost }, pal, .Toggle)
design.play_button(mut v, "play", "Play", design.PlaySpec { playing: s.playing }, pal, .Play)
```

`label` is the accessible name and the icon itself is decorative. `IconButtonSpec`: `kind`, `size`, `disabled`. Sides are 28, 32 and 36. The icon is 16 px except on `.Lg`, which uses 20.

### text_field

```blood
design.text_field(mut v, "client", "Client ID", s.client_id, pal, false, |move text| .Typed(text))
design.text_field(mut v, "readonly", "Account", s.account_name, pal, true, |move text| .Typed(text))
```

Single-line field bound to `value`. `label` is its accessible name. `send` receives each changed string. A focused field keeps Ctrl+Up and Ctrl+Down from reaching window shortcuts, so volume keys do not fire while the user is typing. The disabled form renders the value as static text marked disabled and binds no editor.

### switch

```blood
design.switch(mut v, "startup", "Start with Windows", design.SwitchSpec { checked: s.start_with_windows }, pal, .Toggle)
```

A 56 pt row with an optional icon and the label on the left and a 36 × 20 track on the right. `msg` is sent when the user toggles the switch and the caller flips its state. Exposes the `Switch` role and `CHECKED` flag. `SwitchSpec` has `checked`, `disabled`, `icon` and `pad_x`.

### segments

```blood
design.segments(mut v, "tabs", ["Songs", "Albums", "Artists"], s.tab, pal, |i| .Segment(i))
```

`labels` must be unique. `selected` is the chosen index. Every segment is as wide as the widest label needs. Each segment is a button with `SELECTABLE` and, for the chosen one, `SELECTED`.

### menu

```blood
design.menu(
    mut v,
    "song_menu",
    s.menu_open,
    [
        design.MenuItem { label: "Play", icon: .Some(.Play) },
        design.MenuItem { label: "Add to queue", shortcut: "Ctrl+Enter" },
        design.MenuItem { label: "Remove from playlist", disabled: true },
    ],
    .End,
    pal,
    |i| .Picked(i),
    .Dismiss,
)
```

`MenuItem`: `label`, `shortcut` (visible hint only), `icon`, `disabled`. `placement` is `.Start` or `.End` for the top corner. The menu is a modal overlay with a transparent backdrop that closes on click. Escape closes it. Rows are buttons: enabled ones are focusable and `on_pick` gets the row index, disabled ones keep their name, `Button` role and `DISABLED` flag and ignore activation. A row's focusable action is the `action` node under `<key>/layer/panel/item_<i>`. The caller owns the open flag, focuses a row when the menu opens and returns focus to the trigger on close. `on_close` is cloned, so `Msg` must be `std.Clone`.

### dialog

```blood
design.dialog(mut v, "remove_dialog", s.confirm_open, "Remove playlist?", pal, .Dismiss, |mut v| {
    let body_st = v.style(ui.Style { font: design.font(design.TYPE_BODY, design.WEIGHT_REGULAR), color: .Some(pal.text_muted) })
    v.text("body", "This removes Late night coding from your library.", body_st)
    v.row("actions", ui.Box { h: .Hug, gap: design.SPACE_2, justify: .End }, |mut v| {
        design.button(mut v, "cancel", "Cancel", design.ButtonSpec { kind: .Ghost }, pal, .Dismiss)
        design.button(mut v, "remove", "Remove playlist", design.ButtonSpec { kind: .Primary }, pal, .Remove)
    })
})
```

Modal dialog over `pal.scrim` with the `Dialog` role and the title as its accessible name and heading. Closes on backdrop click and Escape, blocks input behind it, and draws a 420 pt panel. The caller focuses the first field or button when it opens and returns focus to the trigger when it closes; in the desktop app a page dialog inside the content panel also tells the player bar it is open so window shortcuts stay quiet. `on_close` is cloned, so `Msg` must be `std.Clone`.

### tooltip

```blood
design.tooltip(mut v, "tip", "Adds to the queue", pal)
```

Non-interactive overlay chip in `raised_strong`. It is decorative: the control it explains keeps its own accessible name. Place it in a stack above the content.

### toast

```blood
design.toast(
    mut v,
    "toast",
    design.ToastSpec { message: "Removed from liked songs", action_label: "Undo", dismiss_label: "Dismiss" },
    pal,
    .Some(.Undo),
    .Some(.Dismiss),
)
```

Non-blocking overlay on `panel`. The message is a polite live region, the action uses `accent_text` (safe on `panel`), and the dismiss button is an icon button with `dismiss_label` as its name. `ToastSpec` holds the three strings. `on_action` and `on_dismiss` are optional. `Msg` must be `std.Clone`.

### scroll_area

```blood
design.scroll_area(mut v, "library_list", design.SPACE_1, |mut v| {
    for i in 0..s.playlists.len() {
        design.sidebar_item(mut v, "row_${i}", design.SidebarItemSpec { label: s.playlists[i], selected: i == s.selected }, pal, .Some(.Picked(i)))
    }
})
```

Vertically scrolling column filling its parent with `gap` between children. For long lists use `v.list` with `design.song_row_ix` instead, so only visible rows are drawn.

### divider

```blood
design.divider(mut v, "line", pal)
```

Hairline in `pal.border`, `pal.hair` tall (one physical pixel), full width, decorative.

### empty_state

```blood
design.empty_state(
    mut v,
    "playlists_empty",
    design.EmptyState { icon: .Some(.Music), title: "No playlists yet", body: "Playlists you create appear here.", action_label: "New playlist" },
    pal,
    .Some(.CreatePlaylist),
)
```

`EmptyState`: `icon` (optional), `title`, `body`, `action_label`. Centered with a scrolling-free fill; the title is a heading for screen readers. The action button is primary and only drawn when `on_action` is `.Some` and the label is non-empty.

### error_state

```blood
design.error_state(
    mut v,
    "library_failed",
    design.ErrorState { title: "Couldn't load your library", body: "Check your connection and try again.", retry_label: "Try again" },
    pal,
    .Some(.Retry),
)
```

Neutral warning icon and text, with an optional secondary retry button; the title is a heading for screen readers. Red is reserved for playing and the main action, so errors never use it.

### skeleton

```blood
design.skeleton(mut v, "cover", .Fixed { pt: 160.0 }, .Fixed { pt: 160.0 }, design.RADIUS_LG, pal)
design.skeleton_lines(mut v, "text_lines", 3, design.SKELETON_LINE_H, design.SPACE_2, pal)
```

Decorative placeholder blocks in `raised_strong`. Excluded from the accessibility tree. A page shows one skeleton shaped like its content.

### fit_text

```blood
let title = design.fit_text(mut v, long_name, design.font(design.TYPE_BODY, design.WEIGHT_MEDIUM), 220.0)
```

Cuts a long string on a character boundary to fit `max_w` points, adding an ellipsis. Strings of 28 bytes or fewer return unchanged without measuring.

For hot rows that already cache their text, `design.fit_bytes(mut v, text, font, max_w)` returns the byte length of the fitting prefix (`text.len()` when nothing is cut, `design.FIT_NONE` when nothing fits) and `design.fitted_text_box(mut v, key, text, font, max_w, w, style)` draws the borrowed prefix plus an ellipsis without building a fitted string, so a redraw allocates nothing for the text.

## Music components

### search_field

```blood
design.search_field(mut v, "filter", "Filter library", s.filter, "Clear", pal, |move text| .Filter(text))
design.search_line(mut v, "field", "Search", s.query, "Clear", pal, |move text| .Typed(text), .Up, .Down)
```

`search_field` is filled with `groove`, has a magnifier and gets an edge only while it is edited. Once it holds text, a button and Escape empty it. `search_line` is the same field without a box, for the top of a panel of results such as the command palette; Up and Down send its last two messages. In both, the field's own node is `key/input`, which is the id to focus.

### card, card_row, section_label

```blood
design.section_label(mut v, "heading", "Playback", design.CARD_PAD_X, pal)
design.card(mut v, "card", pal, |mut v| {
    design.card_row(mut v, "player", design.CardRowSpec { icon: .Some(.Music), title: "Soloist", detail: "Ready" }, pal, |mut v| {
        design.button(mut v, "setup", "Open Setup", design.ButtonSpec {}, pal, .OpenSetup)
    })
    design.divider(mut v, "line", pal)
    design.switch(mut v, "tray", "Close to tray", design.SwitchSpec { checked: s.tray, icon: .Some(.Tray), pad_x: design.CARD_PAD_X }, pal, .ToggleTray)
})
```

A group of related rows with a hairline edge. The last argument of `card_row` draws what sits at its right end.

### artwork

```blood
design.artwork(mut v, "cover", design.ArtworkSpec { size: design.ARTWORK_HEADER_SIZE, large: true, image: .None, label: "Album cover" }, pal)
```

Square artwork with 4 pt corners, or 8 pt when `large` is true. `round` makes it a circle, for people, and `shadow` lifts a cover that stands on its own. `glyph` darkens it and draws a symbol, as rows do under the pointer. The box around the image clips its corners.

`cover_button` is a cover that opens when clicked. `cover_card` is a cover over its name, with a round play button that comes in under the pointer. A missing image draws a neutral `raised` placeholder with a faint music icon. `label` names the image and an empty label makes it decorative.

### song_row and song_row_ix

```blood
// With artwork, playing
design.song_row(
    mut v,
    "current",
    design.SongRowSpec { title: "Blue Monday", artist: "New Order", duration: "7:29", playing: true, title_w: 240.0, artist_w: 240.0 },
    pal,
    .Some(.PlayTrack(12)),
)

// Inside v.list: one row per visible index
for i in at.first..at.end {
    design.song_row_ix(mut v, i, design.SongRowSpec { title: tracks[i].name, artist: tracks[i].artist_names, duration: tracks[i].duration_text(), index: i, show_index: true, show_artwork: false, title_w: title_w }, pal, .Some(.PlayTrack(i)))
}
```

`SongRowSpec`: `title`, `artist`, `label`, `duration` (all borrowed `view str` fields, so callers can pass cached text without cloning), `index` (zero-based, drawn as `index + 1` when `show_index`), `show_artwork` (48 pt row when true, 36 pt when false), `current` (the player's song), `playing` (it is not paused), `selected`, `disabled`, `artwork_image`, `title_w` and `artist_w` (zero means no cutting). `label` is a prepared accessible name; when empty the row names itself from "title, artist" or just the title. Every row, static or clickable, carries that name. A playing row shows `playing_indicator` in the index column and titles in `accent_text`. A disabled row uses `text_faint`, is marked `DISABLED` and ignores clicks. With `on_play` the row is a focusable button activated by click, Enter or Space; pass `on_play` as `.None` for a static row. Lists that cache titles and labels per item use `fitted_text_box` through this component.

### collection_header

```blood
design.collection_header(
    mut v,
    "header",
    design.CollectionHeaderSpec { title: "Late night coding", kind: "Playlist", meta: "Demo Listener, 120 songs", description: "A long playlist.", image: .None },
    "Open the cover",
    pal,
    .Some(.OpenCover),
)
```

Large 8 pt-radius artwork beside the kind label, 48 pt title (28 pt for long names) (a heading for screen readers), meta line and description. `CollectionHeaderSpec` takes borrowed `view str` fields (`title`, `kind`, `meta`, `description`), the title wraps in a filling text box instead of overflowing, and `artwork_size` defaults to `ARTWORK_HEADER_SIZE` (208). Pages pass `design.header_artwork(window_h)`, which is smaller in a low window.

### sidebar_item

```blood
design.sidebar_item(mut v, "home", design.SidebarItemSpec { label: "Home", icon: .Some(.Home), selected: true }, pal, .Some(.OpenHome))
design.sidebar_item(mut v, "library", design.SidebarItemSpec { label: "Your Library", icon: .Some(.Library) }, pal, .Some(.OpenLibrary))
```

32 pt high row with optional 16 px icon. Selected rows use `raised`. With `on_click` the row is a focusable button named by `label` and carries `SELECTED`. Disabled rows are muted and inert.

### seek_bar

```blood
design.seek_bar(mut v, "seek", "Seek", design.SeekSpec { position_ms: shown_ms, duration_ms: duration_ms, width: 360.0 }, pal, |ev| .Seek(ev))
```

`SeekSpec`: `position_ms`, `duration_ms`, `width` (default 240), `disabled`. While the pointer is down or dragging the bar emits `SeekEvent.Preview(ms)` so the feature can store the preview and draw the thumb at the pointer. Releasing emits exactly one `SeekEvent.Commit(ms)`. That is the only event that should become a player seek command. `SeekEvent.Cancel` clears a drag. Keyboard: Left/Right or Down/Up step 5 s, PageDown/PageUp step 30 s, Home and End jump to the ends, each sending one `Commit`. The accessible role is a slider with the position in seconds and the duration as range.

```blood
// on
design.SeekEvent.Preview(ms) => s.seek_preview = .Some(ms),
design.SeekEvent.Commit(ms) => {
    s.seek_preview = .None
    s.position_ms = ms
    player.seek(s.owner, ms)
},
design.SeekEvent.Cancel => s.seek_preview = .None,
```

Draw with `position_ms` set to the preview while `seek_preview` is set.

### volume_slider

```blood
design.volume_slider(mut v, "volume", "Volume", design.VolumeSpec { value: s.volume, width: 120.0 }, pal, |value| .Volume(value))
```

`VolumeSpec`: `value` in 0..1, `width` (default 120), `disabled`. Press and drag change the value continuously. Left/Down and Right/Up step 5%, PageDown/PageUp step 10%, Home and End jump to 0 and 1. `on_change` receives the new value in 0..1. Exposes a slider with value 0..100. Place a `Volume` or `Muted` icon button beside it.

### playing_indicator

```blood
design.playing_indicator(mut v, "bars", true, pal.accent_text, design.ICON_SM, "")
design.playing_indicator(mut v, "paused_bars", false, pal.text_muted, design.ICON_SM, "Paused")
```

Three rounded bars: taller and varied while playing, short and equal while paused. An empty `label` makes it decorative and a label exposes it as an image. The song row also pairs it with `accent_text` and a number-free layout, so colour is not the only signal.

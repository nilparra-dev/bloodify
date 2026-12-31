# design

Tokens, fonts, icons and components of the interface. Screens take their colours, sizes and controls from here, so both themes and every screen look the same. The text comes from `apps/desktop/text.blood`.

```blood
let pal = design.resolve(prefs.theme, windows_is_dark)
design.button(mut v, "play", "Play", design.ButtonSpec { kind: .Primary, icon: .Some(.Play) }, pal, .Play)
```

Each component takes the view, a key that stays the same between frames, its options and the palette, and sends the caller's message.

## Tokens

`tokens.blood` holds every colour, text size, space, radius and motion value.

- `accent` is the red for the main action and for what is playing. Use one primary button per view, and never red for an error.
- `accent_text` is the red for small text. Don't put it on `raised_strong`, where the contrast is too low in the dark theme.
- `text_faint` is only for placeholders and disabled text. Rows that can still be clicked use `text_muted`.
- `TEXT_SCALE` grows the text and the heights that hold it together. Use `text_scaled` for a new height that holds text.

## Fonts

Inter for text and OpenMono for times and numbers, both in `assets/fonts`. `install_fonts` registers them before the first frame. If the files are missing, `install_system_fonts` uses Segoe UI and Consolas. A slot without a font draws nothing.

`assets/make-fonts.py` cuts the Inter files without hinting, because Inter's own static files bend small letters at 125% and 150% scale.

## Components

| Component | Use |
|---|---|
| `button`, `icon_button`, `play_button` | Actions. Buttons side by side share one size |
| `text_field` | One line of text. Keeps the volume shortcut away while typing |
| `search_field`, `search_line` | Search box, and the same without a box for the top of a panel |
| `switch`, `segments` | On or off, and one choice of a few |
| `menu`, `dialog` | Modal panels. They close with `Esc` or a click outside |
| `tooltip`, `toast` | A hint, and a message with an optional Undo |
| `card`, `card_row`, `section_label`, `divider` | Groups of settings |
| `scroll_area` | A short column that scrolls. Long lists use `v.list` |
| `empty_state`, `error_state`, `skeleton` | A page with nothing, with a failure or still loading |
| `artwork`, `cover_button`, `cover_card` | Covers |
| `song_row`, `song_row_ix` | A song. The second is for `v.list` |
| `collection_header`, `sidebar_item` | Page headers and the sidebar |
| `seek_bar`, `volume_slider` | Sliders for the player |
| `playing_indicator` | The bars of the song that is playing |
| `icon` | An outline icon at 16 or 20 px. Give it a `label` only when it stands alone |

Things to know:

- The caller opens and closes menus and dialogs. Move the focus in when one opens and back to its button when it closes.
- `seek_bar` sends `Preview` while dragging and one `Commit` on release. Only `Commit` moves the song.
- A disabled control keeps its size and its name for screen readers, and ignores clicks and keys.
- Rows in a list take text that is already prepared. `fitted_text_box` cuts it without allocating memory on each frame.

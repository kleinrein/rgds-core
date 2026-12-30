# Interface rules

Rules for launcher screens (`src/launcher/`). Check layout ideas in the [preview](DEVELOPMENT.md#host-preview), then on the real panels.

[Look](#look) · [Controls and input](#controls-and-input) · [Motion](#motion) · [Drawing performance](#drawing-performance) · [RG DS Plus](#rg-ds-plus) · [Home tiles](#home-tiles) · [Settings](#settings) · [Home and library](#home-and-library) · [Control Center](#control-center) · [Toasts and feedback](#toasts-and-feedback)

## Look

[CORE Worlds](WORLDS.md) defines pack-specific layouts, controls and motion. The visual defaults below describe CORE Classic.

- The style follows the DSi menu. Light and dark palettes come from `themes/default/*.ini`; dark is charcoal and cyan.
- Draw buttons, toggles, segments, sliders and footers with `glossy_pill`, `raised_pill`, `sunken_track`, `footer_button` and `secondary_button`. A flat `round_rect` button is a bug.
- A button has a darker rim, one vertical shade and a bright top line; a press reverses the shade and sinks it 2 px. No gloss bands or bitmap UI.
- Corner radii are `App::card_radius` (14) for cards and tiles, `well_radius` (12) for icon wells, `control_radius` (10) for buttons and sheet rows. Outlines add their own width.
- The selected cartridge or shader tile uses `start_frame`: one accent body with the tile set into it and PLAY or OPEN below.
- Accent goes on edges and marks (note cards, selected sheet tiles), not on whole surfaces.
- The lower screen has a DS touch grid behind it, the upper one DSi graph paper.
- Text is Nunito 600 from baked atlases ([fonts](I18N.md#fonts)).

## Controls and input

- Every key tip uses `key_badge` (through `key_hints`). Face buttons are round; L, R, L2 and R2 are shoulder tabs.
- The horizontal rail (`draw_rail`, `RailGeometry`) is edge to edge: square arrow blocks, a recessed track and a white grabber. Track taps seek, arrows step and wrap.
- Vertical lists use `draw_scrollbar` with `ScrollRail`, and every one can be dragged. Grabbing a thumb keeps the contact offset.
- A rail grab is not a finger drag: check the rail before starting a `ScrollMotion`, and release every drag, including after a tap (`pointer_end` does).
- Held Up/Down or Left/Right repeats at 320, then 130, 75 and 45 ms (`HoldRepeat`). From 2.4 s the library stride doubles every 600 ms (`hold_stride`) and stops at the ends.
- A swipe never launches a game. Releases and Back are handled before held-key repeat.
- A tap on the title row or header opens the matching sheet; L2 jumps to a letter and R2 searches.
- Classic shows a small contact ring. Worlds use their own touch motifs (Display > Touch indicator). Buttons and scenery respond even when the indicator is hidden. Keep the centre clear, follow the finger during drags and respect the animation and indicator switches. A 600 ms hold shows progress, then "Release for options".

### Edge gestures

Off by default (Display > Touch gestures): up from the bottom edge for Home, in from either side edge for Back. An edge touch that does not travel is a tap. In PictoChat they work in the room picker and name screen, not inside a room.

## Motion

- Physics lives in `kinetics.hpp`, driven by `kinetics_update` (`touch_kinetics.hpp`); `tests/test_kinetics.py` pins the numbers.
- Any new motion must feed `animated` or `feedback_active` in `run_loop.hpp`, or the loop sleeps up to 250 ms between frames. Motion that starts inside a draw is caught by `motion_started`.
- An animation frame is due 16 ms after the previous one began (`frame_left`), not 16 ms after the present.
- Settled screens return to idle: no redraws for a stationary hold or a held toast.
- With animations off, transitions are skipped and feedback stays static.

| Motion | Behaviour |
| --- | --- |
| List flick | Coasts with friction, one haptic tick per row; rubber band past an end (72 px at most) |
| Hard flick (`hard_flick`, 2.2 px/ms) | Boosted coast; flicks add up; no ticks above 3 px/ms |
| Carousel | Settles on the nearest item; only a hard flick travels far (`flick_target`) |
| D-pad focus | Rows glide with a small overshoot |
| Items in a scrolling row | Add `list_shift()`, don't use `list_scroll` |
| Edge pull | The page follows the finger, then flies off or springs back (`PageDrag`) |
| Switches, segments | 160 ms slide |
| Sheets and pickers | One card rising from below and sliding back (280/240 ms) |

### View transitions

- In **Settings → Theme → Animations**, enable Interface animations and View transitions. Tap a style or select it with Left and Right. The style stays saved in `ui.ini` even when transitions are off.
- Theme follows the active [CORE World](WORLDS.md#theme-transitions) and uses Core Pulse for Classic. New profiles start with Theme and transitions enabled.
- Spring staggers controls by distance from the input. Push slides pages sideways with a shadow. Zoom changes depth while crossfading. Lift raises a page from below and drops it on Back. Wave reveals the new page along a curved edge and reverses on Back.
- Snappy, Normal and Relaxed adjust the duration of each style. At Normal speed, layered transitions take 380 ms. Theme, Lift and Wave accept touches on the visible portion of the destination.
- The upper screen only crossfades; moving or scaling it makes text shimmer. Never render it twice for a transition: the last frame is kept in `top_previous`.
- Give a transition its own clock (`ViewMotion::fade`); the upper panel draws first.
- No library crossfade while a sheet is open or leaving (`sheet_leaving`). Under a sheet, set `sheet_underlay` so drawing does not recurse.
- Back returns to the Home tile the library was entered from (`home_origin`).

### Launch and shutdown

- Launching fades the library under an eight-block loader (110 ms in, 80 ms out, no text). B and close stay responsive; repeated START is ignored.
- A ready engine interrupts the entrance and gets the display; there is no minimum hold on the device. Preview shows 650 ms.
- Power off and Restart fade both screens to the mark in a turning ring and ignore input (`begin_shutdown`); a failed request lifts the veil.

## Drawing performance

On the handheld every SDL fill or copy is a draw call, so count them.

- Batch rows with `SDL_RenderFillRects`; the software canvases hook it too (`platform/canvas_fill.hpp`).
- Cache complex tiles as textures (`zoom_sprite`: bounded LRU, at most 24 new a frame).
- Skip unchanged upper frames: `top_signature` on library pages (redrawn at least every 2 s), `quiet_settings_top` on quiet Settings pages.
- Don't switch render targets inside a panel's frame; draw canvases before the frame begins. Set the canvas's logical size again after a target round trip.
- A target switch outside a panel's own frame needs the renderer's context current first (`render_target.hpp`).
- Load and decode covers on the `Media` loader thread; the main thread only creates textures. A cover on its way shows a blank card, not "No cover yet".
- Measure with `RGDS_FRAME_LOG` ([measuring](DEVELOPMENT.md#screenshots-and-measuring)).

## RG DS Plus

The layout stays 640x480 and SDL scales it by 1.6 to 1024x768. Anything that would look stretched is drawn at panel pixels (`panel_scale.hpp`):

- Text from the 1.6x atlases; page canvases and library tiles at panel size.
- Rounded shapes and pixel glyphs on whole panel pixels; corners from a cached disc texture (`RoundCorners`), not rows.
- Small icons averaged down (`MediaCache::draw_reduced`); `@2x` status icons and logo (`App::sharp_asset`).
- Flat card fills (rim, body, top line) where gradients would band.

To find stretched art, compare a `RGDS_PREVIEW_SCALE=1.6` screenshot with a scaled-up 1x one: areas with detail that barely differ are suspects.

## Home tiles

Home is the player's own, in every theme. Hold a tile, press X on Home, or choose Theme > Home tiles to edit it (`home_editor.hpp`).

- The lower screen is a board of the tiles with a tray under it. Drag a tile to move it; the others make room. Drag it onto the tray, which is then a bin, or tap its minus to remove it.
- Drag something up from the tray to add it where it is dropped, or tap it to add it last. The tray has Recents, Games, Systems, Apps and Settings pages.
- The upper screen is the real Home of the theme that is up, drawn as the tiles move.
- The top bar has Undo, the standard tiles, the selected tile's name (tap to rename) and Done. No step asks for confirmation; each can be undone until Done.
- By buttons: A picks up and puts down, the D-pad moves, X removes, Y renames, L and R turn the tray's pages, B leaves.
- Settings moves but never leaves Home.
- There is one list per profile (`home_tile=` lines in `ui.ini`), shared by all themes. Without one, each theme shows its standard order. A tile whose game, system or app is missing keeps its place and comes back with it.
- There is no limit. The carousel, cover rows and LCD strips are one endless row; other layouts make pages of nine and turn past either side or with a swipe.
- Game options has Show on Home for a single game.

## Settings

### Principles

1. Group, don't flatten: captions split long lists into groups of two to four. Captions are not rows, so focus skips them (`App::list_group`).
2. Each root row summarises its current state (for example "Brightness 60%").
3. One page per setting. Home shortcuts jump into the tree; they don't copy it.
4. Toggles and choices first, actions after, destructive last.
5. Section ids, page numbers and row control ids are stored and used by tests: never change them. Reorder with `section_order`, `power_rows`, `library_row` and `appearance_row_id`.

### Tree

| Group | Root rows |
| --- | --- |
| (none) | Profiles |
| Look & sound | Theme, Display, Sound |
| Games | Library, Controls |
| Device | Connectivity, Power, System, Files, Updates |
| (none) | Power off (the one device action a Kid profile can use) |

| Page | Groups |
| --- | --- |
| Theme | How menus look and move: colour mode, accent, high contrast, typeface, icons, background, Home layout, Home tiles, animations |
| Display | Panel and touch: brightness, touch indicator, gestures |
| Library | Games; Per system (defaults, shader, artwork); Saves; RetroAchievements |
| Power | Battery; Sleep; Sleep now, Restart, Power off |
| System | Language & region; Device |

- Choices apply at once. Left/Right step through a segmented choice; A or a tap on the chosen one moves on and wraps.
- `Settings::back()` lands on the row you came from. Its row numbers are hard-coded in places, so check it when adding a row.
- Playtime is not a setting: Home's bottom bar opens it and Back returns Home.

## Home and library

- Home is a carousel or the DSi-style column (default): last played on top, category tiles, a bottom bar, clock and calendar above.
- Library pages show one line of tips on the upper screen: L and R in the corners, Y and X beside them, stats in a centred pill. L and R drop their words when a translation needs the room.
- A choice on the view sheet changes the page under it; the sheet's slide is the only transition.
- The shader picker is a carousel in groups; Left/Right browse, Up/Down, L/R or chips change group. Previews are 1:1 and per-game Default stays available.
- Starting the last played game keeps Home up, and returns there.

### Zoom

Pinching one finger on each screen toward the hinge zooms the library out, spreading zooms in. Level 1 is six covers a row, level 2 ten icons a row with letter tags.

- Tiles follow the fingers 1:1 and snap to a level on release (220 ms, haptic detent). Keys and taps act at once, even mid-settle.
- D-pad moves, L/R page, A plays, a tap picks and a second tap starts. B goes back and keeps the level (`ui.ini` `library_zoom`).
- State is in `library_zoom.hpp`, drawing in `library_zoom_screen.hpp`; `tests/test_library_zoom.py`. `RGDS_TOP_TOUCH_DEV` sets the upper touch panel (`none` disables).

## Control Center

A shade pulled from the top 14 px of the lower screen or from the upper status bar, or opened with Select. Menu, B, Select, an upper-screen tap or a push up close it. It is not in the in-game menu, beside ports or on a Little kid's screens; a Kid profile without wireless sees radio tiles locked.

- **Lower screen:** Wi-Fi, Bluetooth and Beam tiles; twelve symbols in two rows (`cc::grid`); brightness and volume; music.
- **Upper screen:** time, date, battery, then Wi-Fi, Bluetooth, Nearby, storage and the song. With the D-pad it names the focused control.
- Symbols, not words: a 450 ms press or X shows a control's choices, or a card saying what it is (`cc_details`).
- Settings, a new network's password and Music's Open leave the shade. Restart and Power off want a second press within 4 s.
- It opens when pulled past 30% or thrown down (`cc::Shade`). A press on the top edge still belongs to the page unless it moves down 10 px.
- Device actions queue in `cc.ops` and are sent one at a time.

Model: `control_center.hpp`; drawing and input: `control_center_screen.hpp`; tests: `control_center_test.cpp`, `test_control_center.py`.

### Keeping the pull smooth

While the shade moves, draw copies, not pages: the lower page once into `cc_page`, the shade into `cc_layer` (slid as strips), the upper screen reused from `top_previous`. Both canvases are drawn ahead while idle (`cc_rest_due`, `cc_prepare`) and redrawn when their signature changes.

## Toasts and feedback

Every notice, warning and error is a toast on the lower screen, not inline text.

- Use `notify(text)` for a page's own notice and `toast(text)` for anything else. Severity (info, success, warning, error) is inferred from the English words unless given.
- A card holds 2.8-6.5 s by length, errors and warnings longer. At most three stack; a repeat restarts the existing card; a tap dismisses.
- Worker errors and changes to `status`, the updater error and capture notices are picked up automatically.
- Model: `toast.hpp`; drawing: `toast_screen.hpp`; tests: `toast_test.cpp`, `test_toast.py`.

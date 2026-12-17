# Screenshots, Album and Photo mode

[Taking a picture](#taking-a-picture) · [Album](#album) · [Photo mode](#photo-mode) ·
[Getting pictures off](#getting-pictures-off-the-handheld) · [How it works](#how-it-works)

## Taking a picture

- **In a game:** press **Menu + R** (either order), or choose **Screenshot** in the Game menu.
- **In the launcher:** **Menu + R**, or Print Screen on a keyboard.

A held Menu waits up to 0.6 s for R; a quick tap of Menu works as usual. The screens flash, the handheld buzzes and a
shutter clicks (following effects volume and mute). The HUD, menus and toasts are never in the picture.

## Album

Open **Album** from Home. Pictures are grouped by game, newest first; the upper screen previews the selected one.

| Button | Does |
| --- | --- |
| **A** | Full size, each screen on its panel. L/R or D-pad for the next picture |
| **X** | Delete, after asking |
| **Y** | Photo mode, View, Use as the game's cover, Send in PictoChat, Send to phone, Delete, Screenshot (which screens to save) |

**Use as the game's cover** uses the upper screen. The first cover it replaces is kept as `box.before-screenshot.bmp`.
If a [custom PNG](SCREENSCRAPER.md#custom-covers) is in `Imgs`, rename or remove it to see the screenshot as the cover.

## Photo mode

Press A on a picture you are viewing, or **Y → Photo mode**. The lower screen is the desk; the upper one shows the
photo as it will be saved. Saving makes a new picture and keeps the original.

| Tool | Gives |
| --- | --- |
| Pen | 8 inks, rainbow and eraser in 3 sizes; **Clear** wipes strokes and stamps on that screen |
| Stamps | 12 pixel stamps in 3 sizes |
| Frames | Instant photo, Film strip, Postage stamp, Rounded card, Hearts, Stars, and console frames (not PSP) |
| Lenses | Normal, Sepia, Black & white, Pop, Mosaic, Mirror, Kaleidoscope, Fisheye, Old photo |
| Date | An orange film-camera date of the shot, in your date format |

A two-screen picture is edited one screen at a time (**Select**, or the Upper/Lower switch). Lenses and frames dress
both; the date goes on the lower one.

| Button | Does |
| --- | --- |
| L/R | Change tool |
| Left/Right on the strip | Choose ink, size, stamp, frame or lens |
| Up or A | Go onto the picture: D-pad moves, A puts the pen down/up or places a stamp, B returns |
| Y / X | Next ink, stamp, frame or lens / undo (8 steps) |
| Start | Save |
| B on the strip | Leave (asks if you made changes) |

Turning Animations off (Settings → Motion) also stops Photo mode's motion.

## Getting pictures off the handheld

- **File sharing:** the **Screenshots** share holds the playing profile's pictures, one folder per game. Changes made
  there appear in the Album next time.
- **Send to phone:** the upper screen shows a QR code, address and 4-digit code. On the same network, scan the code (or
  open the address and type the code), then view or save pictures, or **Download all** as a zip. It stops when you
  leave, or after 30 idle minutes.
- **Send in PictoChat:** the upper screen of the picture is shrunk to 128x96 in the chat's inks and waits on the pad
  until you join a room.

## How it works

`runtime/screenshots.py` (ported as `rgds-run screenshots`) owns the format; the launcher runs it for `save`, `index`,
`delete`, `view`, `cover` and `screens`.

```
<player root>/screenshots/
  settings.ini              screens=both|top|bottom
  album.tsv                 path, game key, title, system, YYYYMMDD; newest first
  <game key>/album.ini      title, system, rom
  <game key>/<YYYYMMDD-HHMMSS>[-n].png         both screens stacked, or one
  <game key>/<YYYYMMDD-HHMMSS>[-n].thumb.bmp   160 px wide
```

- The game key is `library.game_key(rom)`; launcher pictures use `launcher`.
- In a game, rgds-run writes a `shot-…` token to `emulator.control.capture` and the overlay saves each panel as it is
  presented (SDL renderer, DSCore direct canvas or GL swap). A panel not presented within 1 s is left out.
- The Game menu tile saves the frame captured when the menu opened. Launcher shots use `session/capture-request`.
- Photo mode is `src/launcher/photo_mode.hpp` and `photo_screen.hpp`.
- Send to phone is `runtime/album_share.py` with `runtime/album_files/album.html`; it is read-only and serves album PNGs
  only.
- A PictoChat picture is `Kind::Picture` (4): position, size, two pixels a byte, at most one per message (about 6 KiB
  of 8 KiB). Such a message is format version 2; the decoder rejects ink indices above 8 and a non-zero spare nibble.

Tests: `tests/test_screenshots.py`, `tests/test_photo_mode.py`, `tests/test_album_share.py`,
`tests/pictochat_core_test.cpp`.

Not yet verified on the handheld: Send to phone and Send in PictoChat. Engines that do not present through
`SDL_GL_SwapWindow` (Tanuki's Vulkan, PPSSPP's shared texture) may need their own read-back.

# Videos and books

Home's **Media** tile holds Music, Videos and Books: films play with the picture on one screen and a remote on the
other, and books read like a real book with the handheld held sideways.

[Adding files](#adding-files) · [Library](#library) · [Watching](#watching) · [Reading](#reading) ·
[Limits](#limits) · [How it works](#how-it-works)

## Adding files

Copy files over USB drive mode or file sharing (the **Videos** and **Books** shares). A folder is a shelf; a folder
holding only pictures is one book.

| Folder | Formats |
|---|---|
| `/data/videos` | MKV, MP4, M4V, WebM, AVI, MOV, TS, M2TS, MPG, WMV, FLV, OGV, 3GP, VOB |
| `/data/books` | PDF, EPUB, MOBI, FB2, XPS, CBZ, CBT, ZIP, TXT, SVG, folders of pictures |

For music, see [MUSIC.md](MUSIC.md).

## Library

The pills along the top pick **Music**, **Videos** or **Books**; the last one is remembered. The top screen shows the
selected film or book large.

| Control | Action |
|---|---|
| D-pad, A | Move, play or read |
| X | Play, play from the start, mark as finished |
| Start | Resume the newest one in progress |
| L / R, L2 / R2 | Previous or next section |

Each profile keeps its own places.

## Watching

One screen is the picture, the other the remote: a thumbnail strip to scrub, transport buttons, and chips for sound
track, subtitles, speed (0.5x to 2x), picture and sleep timer.

| Control | Action |
|---|---|
| A, Start | Play or pause |
| B | Back |
| Left / Right | 10 s (30 s held) |
| Up / Down | 1 minute |
| L / R | Chapter |
| X / Y / Select | Sound track / subtitles / picture |
| L2 / R2 | Speed |

- Tap the picture to pause; double-tap its left or right third to skip 10 s. Touching the picture on the top screen
  needs the RG DS (the Plus has no top touchscreen).
- Subtitles: embedded text and picture tracks, or an `.srt` or `.ass` beside the film. They can also show below.
- **Picture** fits, fills or stretches the frame and can swap the screens.
- A button at the top right opens volume and brightness sliders.
- Places are saved every 10 s, and the next episode in a folder is offered with a countdown.
- Sound uses the [music player's equaliser](MUSIC.md#equaliser) for the output in use.

## Reading

Select steps through three orientations, remembered per book:

| Orientation | Layout |
|---|---|
| Sideways | Held like a book: one page per screen, spreads and manga right to left, either hand |
| Upright | Held normally: the book runs down both screens |
| With controls | Page on top; slider, chapter and buttons below |

| Control | Action |
|---|---|
| D-pad, A, L / R | Turn pages |
| L2 / R2 | Ten pages back or forward |
| X, Start, or a tap in the middle | Menu: position, orientation, hand, paper (White, Sepia, Night), text size, direction |
| Y | Contents |
| B | Back |

Drag a page or tap near an outer edge to turn it (both screens on the RG DS).

## Limits

- Video decodes in software: the image's FFmpeg has no V4L2 request (hardware) decoder. 1080p HEVC is not expected
  to hold 30 fps.
- CBR and CB7 files are listed, but the reader has no RAR or 7z support.
- No pinch zoom, panel-by-panel comics or network sources in this app.
- Not measured on the handheld: decode speed, poster grid frame time, film open time and battery use.

## How it works

| Part | Does |
|---|---|
| `src/launcher/media_shelf.hpp`, `media_launch.hpp` | The shelves, drawn by the launcher, and the handover |
| `runtime/media.py` | Starts `rgds-media` with both panels; applies its volume and brightness requests |
| `play/src/media/` | `rgds-media`: the film player (FFmpeg, libass) and reader (MuPDF) |

- `rgds-media --index` writes `index.tsv` and posters; `--open FILE` plays or reads one. The launcher and
  `rgds-media` must ship together.
- State is in `<profile>/media/`: `index.tsv`, `places.tsv`, `launcher.ini`, `posters/`.
- On RG DS OS it is the Buildroot package `os/buildroot/package/rgds-media` (`/usr/bin/rgds-media`). MuPDF is
  AGPL-3.0, so that binary is too.

```bash
brew install ffmpeg libass mupdf sdl2
python3 tools/build_media.py host
python3 -m unittest tests.test_media tests.test_media_ui
```

# Music

The music player is the **Music** section of Home's [Media](MEDIA.md) tile. The lower screen is the player; the
upper screen shows what is playing.

[Adding music](#adding-music) · [Screens and controls](#screens-and-controls) · [Equaliser](#equaliser) ·
[Visualiser](#visualiser) · [Background play](#background-play) · [How it works](#how-it-works)

## Adding music

Copy files and folders, in any layout, into `/data/music` (USB drive mode, or the **Music** file share). Opening the
player scans for new and changed files.

- Formats: MP3, FLAC, AAC, Apple Lossless (`.m4a`), Ogg Vorbis, Opus, WAV, AIFF, WMA, Monkey's Audio, WavPack,
  Musepack, TTA, AC-3 and others FFmpeg decodes, plus tracker modules (MOD, XM, S3M, IT) through libopenmpt.
- Names, numbers and years come from tags; without them the file name and folder are used.
- Covers come from the tag, or a `cover`, `folder`, `front`, `album` or `artwork` picture (JPEG, PNG, WebP, BMP) in
  the same folder.

## Screens and controls

- **Library**: Songs, Albums, Artists, Folders and Lists (Favourites, Recently added). A song plays its whole page
  from there on. A bar along the bottom opens Now playing.
- **Now playing**: cover, seek bar, shuffle, repeat, and buttons for the visualiser, equaliser and favourite. Swipe
  the cover for previous or next; tap it to pause.
- **Queue**: what plays next. Tap a song to jump to it.

| Control | Library and queue | Now playing | Equaliser |
|---|---|---|---|
| D-pad | Up/Down a row, Left/Right a page | Left/Right 10 s, Up larger display, Down queue | Left/Right band, Up/Down 1 dB |
| A | Play or open | Play or pause | On or off |
| B | Back | Library | Back |
| X | Play next, Add to queue, favourite | Equaliser | Flat |
| Y | Now playing | Next visualiser | |
| L / R | Media sections (queue: previous, next) | Previous, next | Preset |
| L2 / R2 | Library tabs (deeper pages: shuffle, repeat) | Shuffle, repeat | Shuffle, repeat |
| Start | Play or pause | Play or pause | Play or pause |
| Touch | Tap to play, flick, hold a row for options | Seek, swipe the cover | Drag sliders, tap a half of the preset |

## Equaliser

Ten sliders from 31 Hz to 16 kHz, ±12 dB, and twelve presets. Speakers, headphones and Bluetooth each keep their
own curve. Boosts do not clip: the curve's peak is taken off in front and a limiter follows.

## Visualiser

21 pictures tinted with the accent colour, including spectrum, oscilloscope, VU meters, vectorscope, waterfall and
tunnel. **Y** steps through them; the header button lists them and offers **Larger display**. Over Bluetooth the
picture is delayed by 0.2 s to match the sound.

## Background play

- Music continues on Home, in the library and in Settings; four bars in the status bar show it. Menu sounds and
  music stand down.
- Starting a game pauses the song and frees the sound device.
- **Settings → Sound → Play with the lid closed** (on by default) plays on with the screens off and controls ignored.
  Paused or finished with the lid shut, the handheld sleeps after half a minute.
- A connected Bluetooth headset takes the sound, and its play, next and previous keys work. Losing it, or unplugging
  wired headphones, pauses.
- Volume keys set the output level. The speakers get 6 dB of make-up gain under the limiter.
- Queue, position, shuffle, repeat, visualiser and equaliser survive restarts.

## How it works

`rgds-music` (`src/music/engine.cpp`) is a separate process that decodes with FFmpeg and plays through SDL audio
(ALSA, so it follows `/etc/asound.conf`). Music therefore survives a busy or restarting menu, and a damaged file can
only take down the engine. It reads ahead for gapless albums.

- The launcher sends one-line commands over a Unix datagram socket (listed at the top of `engine.cpp`).
- The engine publishes state and visualiser data in a mapped block (`src/music/shared.hpp`).
- `rgds/music/` holds `library.tsv`, `queue.tsv`, favourites, session, equaliser and covers
  (`art/<key>-44.bmp`, `-88`, `-200`).
- Launcher side: `src/launcher/music_client.hpp`, `music_screen.hpp`, `music_viz.hpp`, `music_glyphs.hpp`. The Home
  icon comes from `tools/build_music_icon.py`.
- On RG DS OS it is the Buildroot package `os/buildroot/package/rgds-music`.

On the handheld:

```bash
rgds-music status --run /run/rgds/music        # what the engine publishes
rgds-music send --run /run/rgds/music next     # send a command
rgds-music probe FILE                          # what FFmpeg makes of a file
tail /run/rgds/music/engine.log
```

On a development machine:

```bash
brew install ffmpeg sdl2
python3 tools/build_music.py && python3 tools/build.py host
python3 -m unittest tests.test_music_player tests.test_music_ui
```

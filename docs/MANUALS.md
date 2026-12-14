# Manuals

Read a game's scanned manual on the lower screen while you play. Manuals can be PDF scans, CBZ files or folders of
pictures.

[Adding manuals](#adding-manuals) · [Reading](#reading) · [Nintendo DS](#nintendo-ds) · [Limits](#limits) ·
[How it works](#how-it-works)

## Adding manuals

Put one beside the game, named like it:

```
Golden Sun.gba
Golden Sun.pdf        (or Golden Sun.cbz, or a folder Golden Sun.manual/)
```

A zipped game uses the ZIP's name. A `manual.pdf`, `manual.cbz` or `manual` folder in the game's library folder also
works. A ScreenScraper account downloads manuals automatically ([SCREENSCRAPER.md](SCREENSCRAPER.md#manuals)).

Games with a manual show an open-book mark on their cover.

## Reading

On RG DS Play systems (GBA, GB, SNES and so on), tap the switch at the top right of the second screen until the book
icon's manual appears. The choice is remembered per game. The buttons stay the game's; the manual is all touch.

| Touch | Does |
| --- | --- |
| Swipe, or tap an edge | Turn the page |
| Drag | Pan when zoomed |
| Pinch | Zoom; let go near fit to snap back |
| Double tap | Cycle fit page, fit width, actual scan pixels |
| Pinch the whole page in, or tap the page number | Page overview; tap a page, or spread to leave |

Two-page spreads show one half at a time. The page you were on is remembered.

## Nintendo DS

Choose **Manual** in the game menu. Both DS screens move to the upper panel and the manual takes the lower one;
**Close manual** (or the close button) returns.

The game keeps running and the buttons and right stick still work. The pause button holds the game while you read, and
is remembered per player. You cannot touch the DS bottom screen while reading.

## Limits

- Game & Watch and 3DS have no reader. Screens-type games whose lower screen is the game have none either.
- Only the first manual found is opened.
- A PDF must be a **scan**: pages with real text or vector drawings show "This page is not a scan". Encrypted PDFs are
  refused.
- No maps, search, bookmarks or Game info button.
- DS reading mode has not been verified on a handheld.

## How it works

`play/src/reader/` holds it: `pages.cpp` lists pages and `manual.cpp` draws them, decoding on a worker thread.

- **No renderer and no conversion.** A PDF page is the JPEG or deflated pixels (also palette images) already in the
  file; CBZ entries may be stored or deflated. Pages wider than 2048 px are halved.
- Don't add MuPDF or poppler without reason: scanned manuals need neither, and both are large.
- `manual_reading.hpp` (`src/platform`) draws the DS reader on the bridge's own thread. DSCore's
  `rgds_set_reading(0|1|2)` means off, reading, reading with the game held.
- `src/launcher/manual_mark.hpp` mirrors `find_manuals` for the cover mark; keep the two in step.
- Page state is `manual-place.txt` in the library folder; DS pause is in `manual.ini`.

Tests: `play/tests/reader_tests.cpp` and `tests/test_manual_reading.py`.

# Rewind

Rewind lets you scrub back through the last minutes of a game and play on from any moment. It works for DS games and for RG DS Play systems.

[Using it](#using-it) · [Limits](#limits) · [Your saves](#your-saves) · [How it works](#how-it-works) · [Tests](#tests)

## Using it

Turn it on in **Settings → Library → Rewind**. It is off by default because taking moments can cause stutter and audio crackle in heavy DS games.

Open it from the game menu's **Rewind** tile, or the dock's clock button in RG DS Play. The game holds while you look.

| Input | Action |
| --- | --- |
| Left / Right | move one moment |
| L / R | move ten |
| Up / Down | switch to the other future |
| A, or **Play from here** | play from this moment |
| B | back to now |
| Drag, flick, tap | look only |

Cards show how long ago each moment was. Playing from an earlier moment keeps what you left as a branch.

## Limits

- Moments live in memory and are gone when the game closes.
- Not available for ScummVM, Flash, EasyRPG or Game & Watch (no save states), or for states over 24 MiB (PSP, Dreamcast).
- Not during a DS replay, recording or network session.
- Heavy states are kept less often (an N64 moment about every 30 s).

## Your saves

Before the first rewind of a session, the battery save is copied to `<save>.before-rewind`, which is never replaced. The latest one is `<save>.before-rewind.last`. If the copy can't be written, **Play from here** is refused.

While you only look, nothing is written: both engines restore "now" before saving or running a frame. After **Play from here** the cartridge RAM goes to the card (DSCore at once, libretro cores at their next battery check, mGBA at the game's next save).

## How it works

### Moments

| | RG DS Play | DSCore |
| --- | --- | --- |
| Code | `play/src/app/timeline.{hpp,cpp}` | `dscore/src/frontend/sdl/rewind_ring.h` |
| Interval | 1 s, longer for states over 512 KiB | 2 s |
| Budget | 48 MiB (states and pictures) | 128 MiB |
| Storage | deflated (zlib 1) on a worker | raw |
| Picture | up to 208x156 | both screens, 256x384 |
| Off / tune | `RGDS_PLAY_REWIND=0` | `DS_REWIND=0`, `DS_REWIND_SECONDS`, `DS_REWIND_MB` |

Moments form a tree. Past the budget the oldest go and their children hang from the parent. A core that refuses a state is retried a quarter step later; eight refusals before the first moment turn rewind off for that game. Errors (such as out of memory) are caught and never end the game.

### Screen and game menu

`play/src/companion/rewind.{hpp,cpp}` draws the screen; the launcher compiles it in (`src/launcher/rewind_menu.hpp`).

1. The menu calls `runtime/game_menu.py` (`rewind-open`, `rewind-show:<id>`, `rewind-play:<id>`, `rewind-back:<id>`).
2. The bridge (`src/platform/emulator_bridge.cpp`) calls the engine's `rgds_rewind_open/count/moment/rate/show/jump`.
3. The bridge writes `<control>.rewind` and pictures (format in `play/src/app/moments.hpp`) to `/run/rgds`; the menu deletes them after reading.

Leaving the page any way but Play sends `rewind-back`. From the dock, the player loads the chosen moment live on the top screen (no achievement checks).

### Don't retry

- Deflating DSCore moments: the worker ran real-time and dropped about a fifth of Mario Kart 2x frames.
- Loading a moment in DSCore just to preview it: the Vulkan renderer hung on the next frame. Show the stored picture.
- A 3D cover-flow stage: per-pixel drawing was too slow.

## Tests

`play-timeline-tests` (`tests/test_timeline.py`) covers the tree, eviction, big states, touch and pad, the bridge format and a session on the test cartridge.

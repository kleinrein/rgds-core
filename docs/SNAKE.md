# Snake

A nod to the snake every old phone had. It is an app (`apps/snake`, built on `sdk/appkit`) that RG DS OS installs at
first start and can be updated or removed like any app ([APPS.md](APPS.md)).

**Secret way in:** tap the battery on Home's upper screen five times quickly (each within 0.65 s). It starts Snake if it
is installed.

## Playing

The board fills the upper screen (27 x 20 cells; the outer columns run 4 px off each side). Score and switches are on
the lower one.

| Control | Does |
| --- | --- |
| D-pad, stick or swipe on either screen | Steer (the Plus has no upper touch) |
| A or Start | Start, pause, continue |
| B | Pause, then leave |
| L / R | Speed 1 to 9 (between games) |
| Y | Walls: edges kill instead of wrap (between games) |
| X | Classic screen: the pale green phone display |

An apple scores the speed. After every fifth, a beetle appears briefly and is worth more the sooner you catch it. A
sleeping or closed handheld pauses the game. A game in play is saved when Snake closes and comes back paused;
changing the speed or walls then asks before ending it. After 30 s untouched the ready screen stops moving. With Animations off the snake steps cell by cell.

## Developing

- `src/snake_game.hpp` is the game (pure C++); `src/main.cpp` draws and handles input; `locales/` has 23 languages;
  `make_icon.py` makes the icon.
- State is `state.ini` in the app's data folder: `speed`, `walls`, `classic`, `best`, `best_walls`, `game` (the one in play)
  and `game_best`. An old
  `userdata/snake.ini` is imported once (`imported=1`).
- The secret tap is `snake_secret_tap` in `src/launcher/library_zoom_screen.hpp`.
- Test options: `--seed N`, `--still`, `--autopilot`, `--report`.
- Tests: `tests/test_snake.py`; `tests/test_apps.py` `IncludedAppsTest` covers the included install.

Not yet verified on the handheld: frame cost (more on the Plus), the upper-screen swipe and the first-start install.

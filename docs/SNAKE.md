# Snake

A nod to the snake every old phone had. It began as a hidden game inside the launcher and is now an app of its own
(`apps/snake`, built on the app kit, `sdk/appkit`) that comes with the system: RG DS OS carries its zip and installs
it at the first start (`included=1`, see [APPS.md](APPS.md)). It is on the Apps shelf and in the Store like any app,
and can be updated or removed there. Removed, it stays removed.

**The secret way in still works:** on Home, tap the battery in the upper screen's status bar five times quickly (each
tap within 0.65 s of the last). The third and fourth taps give a faint haptic detent. The fifth starts the Snake app
when it is installed; without it the taps do nothing (`snake_secret_tap` in `src/launcher/library_zoom_screen.hpp`).

**Playing:** the board fills the upper screen edge to edge: 27 x 20 cells of 24 px (648 px wide, so the outer columns
run 4 px past each side and there is no margin). The score and the switches are on the lower screen. Before a game
starts the snake plays by itself behind the title card (`snake::Game::autopilot`).

- D-pad, stick or a swipe on either screen steers (the top panel's touch is the kit's `Input::top_touch`; the Plus
  has none there). Two quick presses inside one step are both kept, in order, so a tight U-turn works; a diagonal
  takes the way that turns the snake. A tap on the board starts, carries on or plays again.
- A or Start starts, pauses and carries on. B pauses, then leaves. Home closes the app (the kit saves first).
- L and R pick the speed (1 to 9), Y Walls (the edges kill instead of wrapping), X Classic screen (the pale green
  phone display). Speed and Walls change only between games.
- An apple is worth the speed. After every fifth apple a beetle appears for 60 steps and wanders a cell every third
  step; it is worth more the sooner it is caught, and its countdown shows faintly at the top right.
- **Across the hinge:** an eaten apple (or beetle) drops from the board through the hinge into the score below
  (a kit `Flight`), and the score counts it when it lands, with a little glow.
- A long gap in time while a game is in play (the lid shut, the handheld asleep) pauses it where it was.

**How it looks and moves:** the normal look is a soft checkerboard with a gliding tube of anti-aliased discs (shadow,
shine, a taper to the tail, swallowed apples as bulges), eyes that follow the apple and blink, a tongue, crumbs and
score pops, a lunge, shake and burst at the end. Classic screen is the old way, cell by cell on a dot-matrix LCD:
lit cells go through the LCD's dots (`Snake::fill` with `lcd_` on), fade in and out a little late and cast a faint
shadow. With Animations off the snake steps cell to cell and the drops land at once. Sounds are square-wave buzzer
tunes through the kit's `play_sound`; haptics are the kit's patterns.

**State:** the kit's `state.ini` in the app's data folder: `speed`, `walls`, `classic`, `best`, `best_walls`
(one best with walls, one without). On its first start the app takes the launcher's old `userdata/snake.ini` (the
hidden game's file), keeping the higher best scores; `imported=1` marks that done.

**Files:** `apps/snake/src/snake_game.hpp` (the game, pure C++), `apps/snake/src/main.cpp` (drawing, keys, touch,
sounds, the drop), `apps/snake/locales/` (its words in all 23 languages), `make_icon.py` (the icon).

**Tests:** `tests/test_snake.py`: the game under ASan/UBSan (`tests/snake_test.cpp`), the host app headless (ready
screen in light, dark and at the Plus's size, switches kept, a wall death and B leaving, B pausing, swipes on both
screens, the drop into the score with and without Animations, the import of `snake.ini`, the translations, the device
zip and its install as an included app), and the launcher's five battery taps starting the app.
`tests/test_apps.py` `IncludedAppsTest` covers `install_included`. App options for tests: `--seed N`, `--still`,
`--autopilot`, `--report`.

**Not verified on the handheld:** the frame cost of the CPU-drawn tube (a few hundred discs a frame, more at the
Plus's 1.6x), the top-panel swipe, and the first-start install from the image.

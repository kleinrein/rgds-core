# CORE Worlds

Open **Settings → Theme → CORE Worlds**. CORE Worlds is the first option in every theme. Press A to open the gallery. Move with the D-pad or tap a card to preview Home with Games selected on the upper panel. The checkmark stays on the saved theme. Flick vertically to coast through the collection, hold Up or Down, or drag the right edge to move quickly. Tap a category or press L or R to switch collections. Each collection remembers your place until you close the picker. Press Y or tap Shuffle to preview another theme in the current collection. Press A or tap Apply to save, or press B to cancel. The preview keeps the current soundtrack playing. Enable menu music in Sound to hear the selected loop.

Each pack controls how Home looks, its icons, backgrounds and colours. Which tiles Home shows is [your own choice](UI.md#home-tiles) and follows you through every pack. The Theme page keeps CORE Worlds, Home tiles, Animations and Typeface. Each world or variation sets its own light or dark palette, so Colour mode and the Control Center's Light/Dark tile belong to Classic. Switch back to Classic to restore its layout, icons, accent, time-of-day, High contrast and colour mode. The profile stores a directory ID in `ui.ini`. A missing pack falls back to CORE Classic.

## Theme transitions

New profiles start with **Theme** under **Settings → Theme → Animations → Style**. CORE Classic uses Core Pulse, a diamond opening from the hinge. Sky Breeze also uses Core Pulse. Other bundled worlds have their own reveals. Back plays the reverse. Variations start with their world's motion and supply their own highlight colour. Custom packs without a matching effect use Core Pulse.

To use any of the 19 motions, highlight **Style** and press **A** or tap **Browse motions**. Move through the list or tap a row to preview it once on the upper screen. Press **Y** or tap **Replay** to see it again. **A** applies the selection and **B** cancels. **World default** restores the original motion.

The preview travels from day to night and back, showing both navigation directions. Each motion has its own timing and shape. Speed still applies across motions.

Classic, Original and each named variation remember their own choices. Older world-wide selections still apply wherever you haven't saved a separate choice. Selecting Spring, Push, Zoom, Lift or Wave temporarily overrides it across worlds. Choose Theme to use the saved choices again. Applying a motion leaves both animation switches as they were. With interface animations off, the preview stays still.

## Touch feedback

Press and hold a Home tile to see the control and upper scene react together. In Crystal the glass sinks, nearby bubbles drift apart and fish dart across the reef. In Mochi Pals the icon squashes, its neighbours hop and the characters squint. In Pit Lane the gauge needle jumps. Each bundled World has its own response. Variations inherit the motion and supply their own colours.

Only the artwork moves. Touch targets stay fixed, including tilted tiles. Dragging clears the press and replaces the decoration with a small tracking mark. **Display → Touch indicator** controls the decorations independently of button and scene feedback. With Animations off, controls show a static pressed state and the scenery stays still.

## Variations

Apply a world in CORE Worlds, then open **Settings → Theme → Variation**. For example, choose **Onyx Pink** in **Retro Pearl**. The black pixel grid and magenta highlights keep Pearl’s carousel, Tile Shift and sounds. Choose **Original** to return to Pearl. Each profile remembers its choice for each world, even after switching worlds.

| World | Variations | Theme transition |
|---|---|---|
| Air Mail | Air Parcel · Polar Post | Envelope Fold |
| Capy Splash | Hot Springs · Island Breeze | Pool Splash |
| Crown Club | Emerald Court · Midnight Ball | Coronation |
| Crystal | Deep Sea · Tropical Lagoon | Rising Tide |
| Darkroom | Cyanotype · Sepia | Shutter |
| Frostfjord | Alpine Dawn · Glacier | Ridgeline |
| Koi Garden | Autumn Maples · Moonlit Pond | Pond Ripples |
| Mochi Pals | Lavender Dreams · Strawberry Milk | Petal Pop |
| Pit Lane | Electric Blue · Endurance Red | Starting Grid |
| Pocket Room | Midnight Loft · Mint Studio | Curtains |
| Red Express | Golden Hour · Night Train | Passing Train |
| Retro Pearl | Onyx Pink | Pixel Steps |
| Side B | Blue Note · Disco Fever | Vinyl Groove |
| Sky Breeze | Midnight | Core Pulse |
| Star Chart | Nebula · Solar Eclipse | Orbit |
| Sunfruit | Cherry Blossom · Lemon Grove | Falling Leaves |
| Tactile | Forest Leather · Oxblood | Page Turn |
| Violet Rush | Cyber Mint · Sunset Drive | Neon Split |
| Zero Trace | Amber Phosphor · Ice Terminal | Data Scan |

Packs can include up to 16 folders like `variants/onyx-pink/`. Use a lowercase directory ID with hyphens between words. Each folder needs a `palette.ini` with `schema=1` and any colour or mode overrides. Optional `base.bmp` and `scene.bmp` replace the lower and upper artwork respectively (up to 3 MiB each). Other assets and settings come from the parent. Missing variations fall back to Original.

To tint the artwork without duplicating bitmaps, add a `grade.txt` in the variation folder. Use one strength percentage (1–100) and five six-digit RGB colours from shadows to highlights. For example, Koi Garden’s Moonlit Pond uses the following line.

```text
79 07142d 153452 206379 5ea9b7 fde8b1
```

The launcher blends the mapped colours with the original artwork once when loading textures. This includes gallery thumbnails and Tactile’s leather and paper. Icons keep their original colours. An invalid grade skips only the affected variation.

## More worlds

| Pack | Home and activity | Post-PIN animation |
| --- | --- | --- |
| Zero Trace · `zerotrace` | A radar sweeps a phosphor-green globe. In Live Wire, rotate the connectors to light all 16 nodes from the top left. | Columns of bits clear across both panels. |
| Violet Rush · `violet` | Reflections shimmer under the arcade skyline. Dodge 15 cars in Neon Run with three lives. | Twin neon lines sweep away from the hinge. |
| Tactile · `tactile` | A leather desk with turning brass wheels. In Brass Rings, move the stack to the right peg in as few moves as possible. | Brass-edged covers slide apart. |
| NDS Lite · `nds-lite` | The upper panel shows the active profile, clock and calendar. Select the small handheld below the slots for Settings, then press Y and open Theme to switch Worlds. Press Y for the full settings index or your usual Home tiles. |
| Sky Breeze · `sky-breeze` | Choose Original or Midnight under Theme → Variation. Games has a globe, Recents a clock, Settings moving gears and Last played a turning disc with the game icon when available. Favourites shows the same rotating star from Home and the toolbar. Chat has paired bubbles, Music a reflective disc with moving levels, Album a carousel of prints and Apps a turning bag. Display shows a five-cube orbit. The bottom action spans the screen when a shortcut has focus. GBA pins show a cartridge with a five-second turn cycle. Other pinned games use their icon with one of four movements and a tempo derived from the filename. Renaming or rearranging the tile preserves the motion. The Home editor and profile permissions determine which tiles appear. The cursor moves between three positions before the strip scrolls. Tap a side tile to select it, then tap again or press A to open it. Edge arrows move one place. Up moves to the shortcuts, Down returns to the carousel. The four-square shortcut opens Tile Shift. | Two panels fold away from the hinge. |
| Retro Pearl · `shell` | A live clock and monthly calendar sit above a sliding strip of original pixel-art tiles. Tap a side tile to center it. Tap it again or press Open to launch. Down moves to the dock. In Tile Shift, slide the eight numbered tiles into order. Its ElevenLabs bell loop plays on Home when menu music is enabled, with short matching controls and lid cues. | Two panels fold away from the hinge. |
| Sunfruit · `sunfruit` | Butterflies drift over the orchard. In Fruit Crush, merge matching fruit until one reaches 64. | Golden tips lift the canopy away. |
| Frostfjord · `summit` | An aurora rolls over a Nordic peak. In Ice Drift, slide across the glacier to collect all seven flags. | Wind sweeps away bands of ice. |
| Red Express · `express` | A vermilion train crosses a mountain pass. Switch tracks in Signal Box. | Shutters part across the two screens. |
| Side B · `sideb` | The selected icon sits on a record label. Time the stylus in Needle Drop. | Brass-edged covers slide apart. |
| Darkroom · `film` | Choose a negative. In Safelight, turn all lights off by toggling a light and its neighbours. | Shutters |
| Air Mail · `post` | Choose an envelope. In Post Sort, deliver eight letters to the correct postcode ranges. | Folio |
| Pit Lane · `pit` | Start from the racing grid. In Tyre Crew, fit four tyres in the order they light up. | Horizon |
| Koi Garden · `koi` | Follow lily pads. In Lily Leap, swap the two groups of fish by stepping forward or jumping an opposing fish. | Bloom |
| Star Chart · `stars` | Navigate a constellation. In Star Path, visit all nine stars exactly once along the lines. | Blizzard |
| Mochi Pals · `pals` | A bunny and kitten blink beneath a rainbow. In Twin Paws, uncover four pairs of matching cards. | Bloom |
| Crown Club · `royal` | Visit a pink palace. In Gem Code, follow higher and lower hints to guess five jewels. | Folio |
| Capy Splash · `yuzu` | Join a capybara and its ducks in the pool. In Pool Party, fill or drain the pool to reach 40 cm. | Shutters |

Each pack has an original 48-second instrumental and nine feedback sounds. Each bundled world has a different activity. Crystal has Reef Echo and Pocket Room has Beat Box.

## Play on the Home dock

Use Column home layout and tap the button beside the clock. With a controller, move down onto the dock, use Left or Right to highlight the activity, then press A. Press B to return home. A world can choose any activity independently of its controls and wallpaper.

**Live Wire** and **Tile Shift** use the D-pad and A or a tap on a tile. Live Wire turns a tile clockwise. Tile Shift moves a neighbour into the gap. Leave the empty slot at bottom right.

**Brass Rings** uses two taps or two presses of A. Choose the source peg, then the destination. A larger ring cannot sit on a smaller one. Choose the source again to put the ring back. The shortest solution takes 15 moves.

**Ice Drift** and **Fruit Crush** accept swipes, the on-screen arrows or a D-pad direction. Ice Drift slides until a rock or the edge stops you. In Fruit Crush every push slides all the fruit. Equal neighbours merge once per push and a new fruit appears after each successful move.

**Neon Run** starts when you tap a lane, steer or press A. Use Left and Right or tap to move the cyan car. Traffic speeds up after each clean pass. Three collisions end the run.

**Signal Box** gives you three numbered trains on the left and three platforms on the right. Route each train to its matching number. Tap a switch or use Left and Right to select one and A to toggle it. The numbers below each switch show which tracks it connects. Solve five timetables at your own pace.

**Needle Drop** asks you to land the moving needle inside a marked band. Tap the lower screen or press A to drop it. A miss lets you try again on the next pass. Each of the six grooves gets narrower and the needle speeds up. After the practice drop, the target location varies each game.

**Reef Echo** shows three numbered pearls on the upper display. Memorize them and press A or Ready to hide them. Select the matching pearls in order by touch or with the D-pad and A. An incorrect answer lets you study the same pattern again. Six rounds build to eight pearls. No response is timed.

**Beat Box** gives you four rows of eight steps. Tap a step or press A to toggle it. X starts or stops the loop. Y cycles through 75 to 150 BPM. Each column is an eighth note. The CRT shows the active channels and the bars track the pattern. The loop uses the menu sound setting. Menu music fades out in Beat Box and returns on exit. Patterns are held in memory for this launcher session.

## Build a pack

Copy [Crystal](../themes/worlds/crystal) or [Pocket Room](../themes/worlds/room) into a new directory under `themes/worlds`. Use 1–48 lowercase ASCII letters, digits, underscores or hyphens for its ID. Change the name in `world.ini` and restart the launcher. Set an optional category in `world.ini`, for example `category=Nature`. The bundled categories are Nature, Playful, Retro and Travel. A new name of up to 40 bytes creates a tab automatically. Every pack appears in All, including packs without a category. Invalid manifests and invalid layouts are skipped. The packs contain data only.

| File | Role |
| --- | --- |
| world.ini | Schema 1, name, materials, motion, layout styles, focus coordinates and particle settings |
| palette.ini | The pack's only palette, in the standard launcher format. `mode=dark` or `mode=light` tells the launcher how to draw shadows, glass and the status symbols around it. Packs without it use their `light.ini` |
| scene.bmp, base.bmp | Upper artwork below the status strip and lower artwork. Target 640 × 432 and 640 × 480 proportions |
| icons/*.bmp | Square transparent 32-bit BMPs. Use 128 × 128 for large artwork and 96 × 96 for compact controls. The [launcher icon list](../src/launcher/worlds.hpp) and the third column of screens.txt define the required set. |
| hide.bmp, paper.bmp | Optional leather header and paper card textures. Use Tactile as a sizing reference |
| screens.txt | Optional per-screen layouts, spacing, icons and transition paths |
| views.txt | Optional layout settings for each area of the launcher |
| home.txt | Optional touch layout and navigation order |
| positions.txt | Nine object centres and optional rotations for spatial Home layouts |
| layers.txt | Optional two-screen animation tracks |
| menu.wav | Optional menu loop. The bundled worlds use mono 32 kHz IMA ADPCM |
| sounds/*.wav | Optional feedback clips. Use mono 16-bit PCM at 32 kHz. Missing cues use the standard set |

Choose home style `orbit`, `shelf` or `breeze`, library `current` or `rack`, settings `bubbles` or `drawers`, material `glass` or `paper`, and motion `tide` or `snap`. Set `icon_x`, `icon_y`, `icon_size` and `float` to position the active item inside the upper artwork. Check both ends of its travel. The loader in [worlds.hpp](../src/launcher/worlds.hpp) defines all limits.

### Create and preview a world

Build the host launcher once. The following commands create a copy of Crystal, render two pages, then render the full preview set.

```sh
python3 tools/build.py host
python3 tools/world.py new tidepool --base crystal
python3 tools/world.py preview tidepool --page controls --page sound
python3 tools/world.py preview tidepool
```

`new` copies the base artwork so the layout can be previewed immediately. Replace the starter icons with a complete set illustrated for the new World. Choose objects, silhouettes, line weights and details that belong to its scenes. A palette swap or a new border around a shared drawing is insufficient. Supply all 49 launcher icons and any custom names in `screens.txt`.

Run `python3 tools/world.py icons tidepool` to check the pack against all installed Worlds. Omit the name to audit every pack. The audit leaves files untouched and reports missing or invalid BMPs, hard-edged transparency and exact artwork shared across packs, even under different names. The same checks run in `python3 -m unittest discover -s tests -p test_world_icons.py`.

Install Pillow and add `--proof` to the icons command to render a labelled sheet in `build/worlds/tidepool/icons.png`. Review it alongside the Home and Settings previews. The automated checks cannot judge stylistic consistency or catch recoloured copies.

Back arrows, checkmarks and chevrons follow the button colour. Older packs with missing artwork use related pack art or a smooth symbol in the active palette. Simple pixel remains a Classic preference.

Use `--base room` to start with paper controls. Any installed pack can be used as a base. Set the optional `finish` field in `world.ini` to `terminal`, `neon`, `lcd`, `orchard`, `frost` or `leather` to style the launcher controls and Home scene. For the bundled geometry use shelf rows with terminal, LCD or frost and orbit rows with neon, leather or orchard. Orchard and frost take every control colour from the pack's palette: an active capsule uses `accent` with `on_accent` text, a resting one `panel` with `ink`, and shadows follow `line` and `background`. LCD replaces the Home rows with a single horizontal strip and uses the launcher clock and calendar. With `finish=lcd` and the default row layout, `home=breeze` moves the shortcuts above the strip and replaces the clock and calendar with the selected icon and title. Shortcuts reuse the display, album, heart, chat, profile, update, grid and clock icons. Older packs can fall back to `bar-*` files if the corresponding icon is missing. LCD and leather use three columns in Settings. Neon offsets alternating rows in its four-column layout. The material still supplies the base widget geometry and the app and game palette conventions. The tool refuses to overwrite an existing pack. It uses an isolated profile and writes both panels into each BMP in `build/worlds/tidepool`. A preview fails if the launcher falls back to Classic. The preview set covers direct launcher entries. Use interactive preview for game menus, content-dependent views and motion.

### Screen layouts and motion

Copy a row from [Crystal](../themes/worlds/crystal/screens.txt) or [Pocket Room](../themes/worlds/room/screens.txt). Change one field at a time. For example, this pair keeps four columns in Settings and gives the in-game menu two columns.

```text
# screen layout icon bar heading opacity pitch enterX enterY bend
Settings island settings top center 72 82 0 -46 18
QuickMenu ticket games top left 72 80 68 6 -22
```

| Field | Effect |
| --- | --- |
| Screen | Case-sensitive ID. Omitted screens inherit the area in `views.txt` and native geometry. The bundled packs list all IDs, including reserved legacy pages. |
| Layout | `island` centers the subject, `cove` anchors it to a floating tray, `ledger` uses a bound note and `ticket` separates the subject with a perforation. These compositions apply to standard summary panels. Cove and ledger stack list values under their labels. |
| Icon | Filename stem in `icons`, up to 48 lowercase letters, digits, underscores or hyphens. BMPs are limited to 256 KiB each. Missing art uses built-in symbols on summary panels. |
| Bar and heading | `top` or `bottom` for the upper status bar, `left` or `center` for standard titles. Full-screen media and overlays keep their own bounds. |
| Opacity | 0–160 for secondary wallpaper. Stage and full-art views have their own opacity. |
| Pitch | 72–96 pixels between standard list rows. Files uses pitch minus 28. Motion clamps to 76–84. The renderer, scrolling and touch share these dimensions. |
| Entry X, Y and bend | Spring starts up to 120 pixels from center on each axis. Bend sets a horizontal curve from −48 to 48. Back reverses direction. Three zeros restore the standard spring. |

For QuickMenu and the default Settings board, island and cove use four columns. Ledger and ticket use two. Theme selection has its own two-column layout. Specialized widgets use the fields they support. A screen row does not reposition every individual control. The file is limited to 16 KiB. Unknown screen names, duplicate rows and out-of-range values invalidate the pack.

To see page movement, turn on interface animations and view transitions and choose Spring. Push, Zoom, Lift and Wave use the selected transition across all worlds. Home selection feedback follows the active palette. Try tapping a moving row, reversing direction and switching animations off. The launcher resolves screen settings at load time and indexes them directly during drawing.

### Standalone apps and RG DS Play

Rebuild bundled apps with `python3 tools/build_apps.py host` for preview or `python3 tools/build_apps.py device` for distribution. AppKit and Play read the selected world from the profile at startup using the installation in `RGDS_APP`. They share palettes, backgrounds and control materials. CORE Classic uses the profile's High contrast setting. Existing binaries need a rebuild to use these changes.

AppKit authors can use `world_box(classic, glass, paper)` inside an app to pick geometry for a control. Call the same helper for drawing, taps and animation destinations. See Calculator's `key_box` and Clock's `night_button`. AppKit does not interpret launcher screen IDs. External games and apps that supply their own rendering remain independent.

### Area defaults

Set `activity` to `reef`, `beats`, `signal`, `needle`, `lights`, `post`, `pit`, `jump`, `trace`, `match`, `crown`, `yuzu`, `wire`, `slide`, `rings`, `merge`, `glide` or `rush` in the manifest. The optional `activity_name` (1–24 characters) names it on the Home dock, the status strip and its own screen. Without it the finish picks a name, such as Night Mix or Beat Box. The optional `views.txt` groups launcher pages into areas. See [Crystal](../themes/worlds/crystal/views.txt) and [Pocket Room](../themes/worlds/room/views.txt) for all area IDs. Each row specifies the area, upper status strip position, standard heading alignment and wallpaper opacity for secondary pages.

```
settings bottom left 72
apps top center 125
```

The status strip can sit at the top or bottom of the non-touch panel. The whole content area moves with it. Full-screen images, boot and in-game overlays retain their own coordinates. Standard headings support left or center. Headers with tools reserve space for their buttons. Opacity ranges from 0 through 160. Home, activity scenes and artwork views have their own backgrounds. App-specific structures such as the Chat grid and music player are implemented by the launcher.

The reef uses four transparent fish sprites in `icons/fish0.bmp` through `fish3.bmp`, with matching left-facing sprites in `left0.bmp` through `left3.bmp`. The renderer uses simple shapes if sprites are absent.

### Home and Settings layouts

A pack can choose Home and the main Settings menu independently. Add either or both fields to `world.ini`. Omitting a field keeps the original layout rules for that screen. The finish still controls materials, the top scene and the smaller controls.

| World | `home_view` | `menu_view` |
| --- | --- | --- |
| Red Express | `stations` connects stations on a route map | `timetable` lists six destinations and their current settings per page |
| Side B | `records` lets you flip through sleeves | `stereo` groups dials on three equipment racks |
| Zero Trace | `directory` lists folders beside the selected icon | `console` shows two command columns |
| Frostfjord | `trail` follows a mountain path | `journal` pairs a waypoint map with a two-page index |
| Sunfruit | `branches` hangs fruit from the canopy | `market` puts four stalls under a striped awning |
| Tactile | `desktop` arranges papers and tokens on a desk | `binder` marks the selected row with a tab |
| Pocket Room | `room` places shortcuts around the room | `cabinet` pulls the selected drawer forward |
| Violet Rush | `arcade` centres one cabinet in a row | `mixer` raises the selected channel fader |

The eight newer layouts also support independent library styling.

| World | `home_view` | `menu_view` |
| --- | --- | --- |
| Darkroom | `negative` | `contact` |
| Air Mail | `letters` | `postal` |
| Pit Lane | `gridstart` | `garage` |
| Koi Garden | `pond` | `bamboo` |
| Star Chart | `sky` | `observatory` |
| Mochi Pals | `friends` | `playhouse` |
| Crown Club | `palace` | `court` |
| Capy Splash | `pool` | `splash` |

Set `library_view` to a menu style from either table, `reef` or `pearl` to choose the library's artwork placement, game information, carousel and grids. The game walls and the Systems grids draw each tile in the same style, such as stations on a route for `timetable` or frames of film for `contact`. Covers always keep a square card. All bundled worlds set this field. The menu style also supplies the controls and surfaces on deeper Settings pages. The screen layout in `screens.txt` still controls where help text and values go.

In records and arcade, use Left and Right or tap a side item to centre it. Tap the centre or press A to open it. Down moves to the dock. In Tile Shift, slide the eight numbered tiles into order. In directory, Up and Down move one item and Left and Right jump four. Other layouts follow the objects on screen. In timetable and journal, switch pages with Left and Right or tap the numbered tabs. Up and Down also cross page boundaries.

Custom Home views use the reading order of Games, Favorites, Recent and Settings in `home.txt`, followed by Last played and the available apps. The view supplies their positions. The row dimensions below apply to the original Home views. The Theme submenu and in-game actions use compact controls from the chosen menu view and keep their own touch geometry.

For spatial Home views (all named views except records, arcade and directory), supply `positions.txt` with nine lines of integer X and Y coordinates. A third integer optionally rotates the icon, caption, focus and touch area clockwise about the centre by −25 to 25 degrees. For example, [Tactile](../themes/worlds/tactile/positions.txt) uses `106 86 -7` on the Games note. Leave space around angled notes because the bounds check uses the unrotated rectangles. See [Red Express](../themes/worlds/express/positions.txt). Each pair centres a 140 × 100 touch target within the top 640 × 400 area of the lower screen. Targets must fit without overlap. The loader checks that the D-pad can reach every target, even when a profile hides some apps. Keep adjacent objects in a horizontal row within 74 pixels of one another vertically.

### Sky Breeze game animations

A world with `home=breeze` can include an optional `game-motion.txt` beside `world.ini`. Each line gives a quoted game filename including its extension, elapsed milliseconds, horizontal and vertical offsets in pixels, clockwise roll and yaw in degrees, and size as a percentage. For example, this pin lifts and tilts before settling.

```text
"Moon Lake.nds" 0 0 0 0 0 100
"Moon Lake.nds" 500 20 -12 10 45 80
"Moon Lake.nds" 1000 0 0 0 0 100
```

Start at zero and use increasing times up to 60,000 ms. Repeat the first pose at the end for a seamless loop. Keep offsets within −90 to 90 horizontally and −24 to 12 vertically, roll within ±180°, yaw within ±75° and scale between 50 and 110. The launcher reads up to 4,096 lines from files up to 256 KiB, with 2 to 128 poses per game. It eases between poses after a 280 ms hold. Missing or invalid tracks use automatic motion. Turning animations off keeps the game icon still.

### Home rows

Each line gives the top Y coordinate, height, maximum width per tile and ordered actions. The same rectangles drive hit testing and D-pad movement. Crystal uses this layout.

```
8 126 150 games resume favorites
140 124 150 recent settings
270 126 150 apps
```

Use all six actions exactly once in up to four non-overlapping rows within the first 400 pixels. Give apps its own row so it can adapt to profile restrictions. Shelf also needs a separate resume row at least 220 pixels wide. Orbit rows require 124 pixels of height. Shelf needs 74 for resume, 122 for cartridges and 86 for apps.

### Post-PIN reveal

Run `python3 tools/world.py unlock crystal` or `python3 tools/world.py unlock room` for a four-second demonstration. The preview writes a disposable profile in a temporary directory, enters its sample PIN and opens Home. It leaves your player profiles untouched.

In `world.ini`, choose `unlock=surf` for the wave and fish or `unlock=shutters` for folding paper. Other options are `decode`, `horizon`, `folio`, `bloom` and `blizzard`. Omit this setting or choose `none` for the standard transition. The destination profile supplies the theme. Successful PIN entry also triggers the effect when opening a protected setting. PIN creation, mistakes, cancellation, ordinary wake and unprotected profile selection skip it.

The reveal lasts up to 720 ms over the live destination. Input dismisses it and continues to the page. Turning off interface animations skips the visual effect. Menu sound settings govern the cue. Crystal and Pocket Room use variations of their open and confirm sounds in `sounds/lid-open.wav`, shared with wake.

Add `unlock` tracks to `layers.txt` for sparkles, bubbles, glows or blocks. The delay plus duration must fit within 720 ms. All tracks share the pack’s 32-track limit. For example, this bubble rises from the lower panel toward the upper one.

```
unlock bubble e5ffff 40 560 220 625 266 363 28 4 230 0
```

### Motion

The stage spans 640 × 960 pixels. The hinge falls at Y 480. Each track interpolates position, size and opacity. Use up to 32 lines with the following fields.

```
# event shape RGB delay_ms duration_ms x y end_x end_y size end_size alpha end_alpha
idle bubble d7ffff 0 9500 45 560 68 397 17 42 52 149
select spark ffffff 0 340 320 201 412 142 28 4 255 0
```

Idle loops use delay as a phase offset. Select tracks must finish within 350 ms. Launch tracks play during the launch transition. Shapes are glow, spark, block and bubble. Test with animations disabled as well.

Run `python3 tools/build.py host` and `python3 -m unittest tests.test_worlds` to exercise the loader, profile, audio, navigation and preview paths. Check a physical handheld for frame pacing, hinge alignment and speaker levels before release.


### NDS Lite controls

Select the DS or GBA slot to open that library. When the most recently played game belongs to that system, the slot shows its artwork and starts it. Press **Y** or tap the empty strip above the slots to see your regular Home tiles, including pins and favourites. **B** or **Y** returns from the tile view. PictoChat opens the launcher chat, subject to profile permissions. Download Play opens RG DS Nearby. It cannot communicate with Nintendo Download Play clients.

The sun cycles through four brightness levels on supported hardware. Select the small handheld for Settings. Press **Y** or tap the centre of the footer at the group or submenu level to open the full RG DS settings index, including Theme, Display, Controls, Sound and Connectivity. Press **B** to return.

| Group | Centre | Above | Right | Left |
| --- | --- | --- | --- | --- |
| Options | DS game language | How DS games start | Upper or lower screen for GBA games | |
| Clock | Alarm | Date format | Time format | |
| User | Nickname | Favourite colour | Local message | Birthday |

Use the arrows or touch a choice, then confirm with **A**. **B** cancels. On the keyboard **A** types and **Y** saves. Nicknames are shared with DS games and PictoChat. The message stays on this profile and is visible when you reopen its editor. The selected colour changes the clock hand, selection corners and menu bands. Profile restrictions still apply.

Start-up Mode controls the DS game default for continuing, asking or starting over. GBA Screen changes the GBA system default. Individual game overrides still apply. The clock reads local system time. Date and Time change the menu formats and leave the system clock alone.

Touch Screen opens an accuracy check. Tap the three red targets to see the largest distance from centre in 256 × 192 screen pixels. **A** retries and **B** exits. The check leaves device calibration unchanged.

On entering Settings the Home cards clear, the two bands slide in and the wrench rises and the other three icons slide out in sequence. The clock and calendar rise one row to make room for the help panel. Press a direction or choose a panel to skip ahead. Turning off animations shows the whole row immediately.

The alarm icon asks whether to use the current alarm time. Tap the message or use a direction to edit it. Clock → Alarm goes directly to editing. Adjust hours and minutes with the arrows, then select **Set**. Leave the countdown open and keep the device awake. The alarm runs only in this launcher session and uses menu sound volume. **A** stops it.

The `home=lite` layout uses `finish=lcd` with the default rows view. Run `python3 tools/build_lite_assets.py` with Pillow installed to rebuild the artwork and original effects. Menu music stays silent in this World.

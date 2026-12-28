CORE OS 0.9.4.3 brings PlayStation 2, Switch homebrew, Android games, updates and cheats for 3DS games, and a Pokémon companion for DS.

## New

- **PlayStation 2 (experimental):** Put discs in `roms/ps2` and turn on **Settings → Library → Systems → All systems**. No BIOS is needed. Heavy games run below full speed.
- **Switch homebrew (experimental):** Put `.nro` programs in `roms/switch`. No keys or firmware are needed. SuperTuxKart races at 35 to 48 fps on the RG DS; the RG DS Plus has less memory, so larger programs may close there.
- **Android games (experimental):** Put `.apk` files in `roms/android`, then open **Android** in the library. The handheld downloads Android itself the first time: 730 MB, and it needs 4.2 GB free on the card. Google Play is not included, and heavy games may not run well.
- **3DS updates, extra content and mods:** Copy decrypted files to the card or send them from your phone, then switch them on under **Game options → Updates & mods**.
- **3DS cheats:** Choose from a built-in list for about 640 games, or add your own codes.
- **DS Pokémon companion:** See your team, type matchups and Pokédex beside the game. Open **Companion** in the game menu. Only the US HeartGold has been checked so far.
- **Beam from any browser:** Scan a code to send games, music and books from a phone or computer. No router? Create a hotspot from the handheld.
- **Automatic 3D resolution for DS:** Choose it under **Game options**, and DSCore picks 2× to 4× as the game allows. Fixed settings stay as they are.
- **Theme animations:** Pick from 19 page transitions, and each CORE World now reacts to your touch.

## Games and fixes

- **3DS:** Games that ask for a name open the RG DS keyboard instead of getting stuck. Thanks to @mh-mazen. Automatic resolution is now the default, more games fill the screen, and leaving a game takes about a second.
- **3DS picture fixes:** Tales of the Abyss shows its picture and characters, and Metroid: Samus Returns no longer has a striped upper screen. A fault that could make any 3DS game hang at random is fixed.
- **DS:** 5× needs much less graphics time, rumble no longer slows Super Princess Peach, and the RG DS Plus draws 4× at its full 1024×768. Touch reacts a little sooner at high resolution.
- **Nintendo 64:** Homebrew that crashed at the start, or showed no picture, now runs.
- **PSP:** 30 fps games no longer run at double speed.
- **Charging light:** The amber light stays on while the handheld charges with the lid closed.
- **Battery:** The percentage at startup should no longer be far too high on an empty battery, or far too low after charging while switched off.
- **Charging while switched off:** This works, but updated handhelds show no light. With a newly flashed card, the amber light comes on for three seconds when you plug in. Use the charging port, not OTG.
- **RG DS Plus:** Wakes from sleep faster.

## Update and install

Make an in-game save first. On Wi-Fi, press **Y** on the Home update banner or open **Settings → Updates**. Your games, saves and settings stay where they are.

For a fresh install, use **RG DS Flasher** from Assets with a spare 8 GB or larger microSD card. On the Plus, use slot 1.

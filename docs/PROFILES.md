# Profiles

Share the handheld without sharing saves. Everyone who plays gets their own saves, favourites, recents, playtime,
look, language and DS name.

[Adding profiles](#adding-profiles) · [CORE Passport](#core-passport) · [Profile types](#adult-kid-and-little-kid) ·
[What a Kid sees](#what-a-kid-profile-sees) · [PIN](#the-pin) · [Removing](#removing-a-profile) ·
[Shared](#shared-between-profiles) · [How it works](#how-it-works)

## Adding profiles

Add one in **Settings → Profiles** (up to six). With one person, startup goes straight Home unless you set a PIN.

Once there are two, **Who's playing?** opens at startup (you can turn that off), and a chip on Home's bottom bar changes
who is playing. On Home's carousel layout use **Settings → Profiles → Change who's playing**.

## CORE Passport

On Home, open **Playtime** and press **X** or tap **Passport**. The top screen shows your profile picture,
most played game, playtime, games played and recorded achievement unlocks. The little fox hops when you
choose a stamp, unless animations are off.

- Tap a stamp or use the D-pad to see how to earn it. Small bars show progress on unfinished stamps.
  A check mark means you've earned it.
- **This month** counts different local dates when you started a game. Each check marks one of seven days.
  The count resets on the first of the month.
- **X** switches between stamps and your [Nearby friends](NETWORK.md#nearby). Pick a friend to see when you
  became friends, how many days you've met and your last encounter. Tap the page number or press **L / R** for more friends.
  Switching between friends and stamps keeps your place in each.
- **A** opens the play journal. **B** returns to the same card, then to Playtime.

Passport works offline. Its 12 stamps reflect this profile's current library, session history, screenshots,
unlocks and friends. Older activity counts too. Removing a game, photo or friend can change your stamps.

## Adult, Kid and Little kid

| | Owner | Adult | Kid | Little kid |
| --- | --- | --- | --- | --- |
| Who | The first player; cannot be removed | A second adult or older child | A child | The smallest players |
| Settings | Open, plus managing profiles | Open; managing profiles needs the owner's PIN | Partly locked | No menus at all |
| Age limit | None | None unless set | 7 at first | 3 at first |
| Games with no rating | Shown | Shown | Hidden | Hidden |

**Kid.** Only games that fit the age are shown. Theme, Display, Sound, Statistics, Profiles (switching) and Power off
stay open; everything else in Settings asks for the owner's PIN. Ports, Apps, Get apps, Homebrew, Chat, Cheats,
and Local wireless each have a switch on the profile's page and start off. With Local wireless on, enable
**Add friends without PIN** to let this child send and accept Nearby friend requests without the owner's PIN.
Other settings stay locked.

**Little kid.** The whole launcher is one screen: every game it may play, as big pictures, six to a page, in name order.

- Tap a picture, or press A, to play. Drag or flick the pages, or use the D-pad, L/R or the arrows.
- In a game, Menu shows two buttons: **Play** (also B, Select or Menu) and **Home**, which leaves as Return home does.
- A grown-up leaves by holding the small picture at the bottom for a second, then entering the owner's PIN.
- In a game, holding the small corner key for a second opens the full game menu, after the PIN.

## What a Kid profile sees

Choose an age from 3 to 16, **No limit**, or **Only games I pick**. Ratings come with game information, so run
**Library → Fetch missing artwork** while online.

**Many games have no rating**, including plenty of children's games, every PSP game and nearly every PS1 game. They stay
hidden until you allow them, so creating a Kid profile ends on its **No rating** list.

A profile's **Games** page lists every game with a box; ticked means shown.

- A ticks one game. A system heading ticks everything listed under it (after asking), but never a game rated above
  the age.
- **Search** (X), **System** (Y) and **Showing** (L/R: all, shown, hidden, no rating) narrow the list. B clears a search.
- A choice you make always beats the age.

Any profile can hide a game from itself with **Game options → Hide this game**, or **Visible to…** with several
profiles. The filter sheet's **Hidden games** brings them back.

## The PIN

A four-digit PIN keeps a child out of the settings and other profiles. Set the owner's on the owner's page under
**Settings → Profiles**; without it a Kid profile is filtered but **not locked**, and its page says so.

- A profile's PIN is required at startup and when switching to it, even from the owner profile.
  Turning off **Who's playing?** skips the picker but still asks for the PIN. An adult without a PIN uses
  the owner's PIN at startup and when switching from a Kid profile.
- On the PIN pad, **X** deletes a digit; **B** deletes one, or leaves when the pad is empty.
- After five wrong tries you wait 30 seconds, doubling up to 5 minutes, even across restarts.
- **Forgot it?** On a computer, create an empty file named `reset-pin` in the card's `rgds` folder. The next start
  removes the owner's PIN.

The PIN stops a child using the handheld. It does not stop someone with the card and a computer: saves are not
encrypted, and a four-digit PIN can be worked out from its stored form.

## Removing a profile

**Remove this profile** makes a backup in `userdata/exports`, which can take a minute, then moves the folder to
`userdata/profiles/.removed`. **Back up all saves** still includes it. **Erase removed profiles**, on the owner's page,
deletes those folders for good after asking.

## Shared between profiles

- **Ports** keep their saves in their own folders.
- A game that writes to a **loose C64 or ZX disk image** writes to that one file.
- Controls, volume, Wi-Fi and updates belong to the handheld.

Where each save lives: [SAVES.md](SAVES.md#locations).

## How it works

### Two roots

The **device root** is `userdata/`. The **player root** is `userdata/` itself for the owner, and
`userdata/profiles/<id>/` for anyone else. The owner's paths are the same as without profiles, so nothing migrates and
an older build still reads the owner's saves.

The data partition is exFAT (no symlinks or permissions), so separation is only in the paths.

```
userdata/profiles/
  index.ini            ask at boot; the owner's name, picture and PIN
  active               id of the current profile
  pin-state.ini        wrong tries and the wait
  p1/
    profile.ini        name, picture, restricted, simple, age, unrated, permissions, PIN
    visibility.ini     game key = hide | show (only differences from the age rule)
    preferences.ini ui.ini ds.ini pictochat.ini
    library/<key>/     the player's files only
    emulators/ save-history/ resume/ nearby/
```

| Device root, one copy | Player root, one per profile |
| --- | --- |
| `session/ device/ update/ scraper/ logs/ cache/ support/ setup.ini frames/ imports/ exports/` | `preferences.ini ui.ini ds.ini pictochat.ini` |
| `system.ini volume.ini boot.ini experience.ini performance.ini controls.ini` | `system-defaults/`, `cache/disks/`, `resume/`, `save-history/` |
| `library/<key>/`: artwork, `info.ini`, `synopsis.*`, port files | `library/<key>/`: `game.ini stats.ini sessions.tsv play.ini ds-input.ini controls.ini slots/ auto-*.dss* manual-state-backups/` |
| `usrcheat.dat`, `panvk.json`, Play's `cheats/` | `emulators/rgds-experimental/{saves,states,home,config.ini}`, `emulators/rgds-play/` |

- Only the launcher writes `active`, never while a game runs.
- `runtime/profiles.py` and `launcher/profile_store.hpp` hold the same rules. Profile ids (`p1`) never change.
- If profiles exist but `active` is missing or unknown, nothing launches; it never falls back to the owner.
- A game with no save imports an older one from beside the ROM for the owner only.
- A new profile's 3DS games get copies of the owner's shader and JIT `.list` files and `dspfirm.cdc`, which keep them
  at speed.
- A DS game sees the profile's DS name (10 characters), birthday, language and colour. A game's own DS nickname wins.
- A new profile starts with a copy of the owner's look and **Games opens all games** on.

### Age rule

Checked in this order:

1. Hidden by hand: hidden. 2. Shown by hand: visible. 3. No age limit: visible.
4. Rated: visible if the minimum age is at most the profile's age. 5. Unrated: the profile's setting.

Ports and Homebrew go by permission only; Apps go by permission first, then the rating in `app.ini`.

| Age | ESRB | PEGI | USK | CERO | GRB / CSRR |
| --- | --- | --- | --- | --- | --- |
| 3 | EC, E, KA | 3 (4: age 4) | 0 | A | ALL |
| 6 / 7 | | 6, 7 | 6 | | 6 (CSRR) |
| 10 | E10+ | | | | |
| 12 / 13 | T (13) | 12 | 12 | B (12) | 12 |
| 15 / 16 | | 16 | 16 | C (15) | 15 |
| 17 / 18 | M (17), AO (18) | 18 | 18 | D (17), Z (18) | 18 |

`NOT RATED`, a board with no value and anything else count as unrated. A DS or 3DS game with no rating of its own
takes the strictest rating of the same game's other regions. The table is in `launcher/age_rating.hpp` and
`runtime/age_rating.py`; a test keeps them equal.

While ratings are still being read, a profile with an age limit shows no games rather than all of them. A game is
checked again at launch.

### The lock

`enforce_lock` runs before each frame and asks for the PIN on any page not on the Kid's open list, so a new page or
shortcut is closed by default. In a running game there is no PIN pad: what is off stays off. Network file sharing left
on is turned off on a Kid profile.

The PIN is stored salted and hashed (2000 rounds of SHA-256).

Tests: `tests/test_profiles*.py`, `tests/test_profile_lock.py`, `tests/test_profile_visibility.py` and
`tests/test_profile_upgrade.py`. Not yet checked on a handheld: an OTA update from a build without profiles, and a
power cut while profile files are written.

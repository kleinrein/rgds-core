# Networking

Copy files from a PC or home server, see friends' handhelds nearby, and play DS and 3DS games together.

[Files and network places](#files-and-network-places) · [Nearby](#nearby) · [Playing together](#playing-together) ·
[How it works](#how-it-works) · [Radio rules](#shared-radio-rules)

| To | Use |
| --- | --- |
| Play a DS game over the internet | [Online play](#online-play) |
| Send games to another RG DS without a router | [Beam](BEAM.md) |
| Chat and draw | [PictoChat](PICTOCHAT.md) |
| Send files from a phone, tablet or computer | [Beam in a browser](BEAM.md#phone-tablet-or-computer) |
| Copy files from a computer | File sharing or USB drive (see the [README](../README.md)) |
| Fetch from an SMB share or SFTP server | [Files](#files-and-network-places) |
| Get RomM games and covers, sync in-game saves | [RomM](#romm) |

Without a router, choose [Beam → Phone or computer → Create hotspot](BEAM.md#without-a-router).
Beam temporarily takes over Wi-Fi and restores the old setting when you finish.

## Files and network places

**Settings → Files** manages the card. You can copy, move, rename, delete and unzip files. SMB, SFTP and RomM have not been verified against
real servers on a handheld.

L/R switches between **Games, Inbox, Screenshots, Music, Card**, the Plus's **Second card**, your network places and
**Trash**. A opens, X marks, Y opens the actions, B goes up.

- Delete moves to the Trash, kept 30 days (on the second card it deletes for good).
- Saves and settings need a second confirm.
- Names with `: * ? " < > |` are refused.

### Add a network place

Press Y on **Network** or an existing place and choose **Add network place**. For RomM, follow the [steps below](#romm).
For SMB or SFTP, choose the server type and sign in.

1. Pick a server that was found, or **Type an address** (`host:port` works).
2. Enter a user (empty means guest on SMB).
3. SMB: password, then pick a share. SFTP: a password or **This handheld's key** (add the shown key to the server's
   `authorized_keys`), then a folder.

The place is tested when added. A server whose SSH key changes later is refused.

### RomM

1. Open **Settings → Files**, use L/R to reach **Network** or an existing place, then press **Y → Add network place → RomM**.
2. Enter your server URL, for example `https://romm.example.org` or `http://192.168.1.20:8080`.
   A bare address uses HTTPS. Include any path prefix and use the final address after redirects.
   HTTP sends credentials in clear text. Use it only on a network you trust.
3. Enter your RomM username and password. To use a [Client API Token](https://docs.romm.app/latest/developers/client-api-tokens/),
   leave the username empty and enter the token on the next screen. Give it permission to read platforms and games
   and download games. Leave both fields empty if your server allows anonymous access.
4. Open a platform with **A**. Large platforms have numbered folders of up to 500 games. Select a game or mark
   several with **X**, then press **Y → Add to library**. For systems besides DS, enable **Settings → Library → Systems → All systems**.

Games are copied to the card for offline play. Files lists individual ROMs and archives such as `.zip` and `.7z`
that have card-safe filenames. It skips missing files, physical-only entries and folder-based games.
Downloads resume when the server supports byte ranges. Otherwise an interrupted download starts over.
**Y → Remove this place** forgets the login and keeps downloaded games.

**Covers** arrive with library downloads when RomM has one and the game has no local cover. To replace an existing
cover or retry a failed fetch, select one game on the RomM server and press **Y → Get RomM cover**.
A [custom PNG in `Imgs`](SCREENSCRAPER.md#custom-covers) stays visible until you rename or remove it.

#### Sync an in-game save

Save in the game and return to the launcher. In **Files**, select the same game on RomM and press
**Y → Sync save → Sync both ways**. This sends a local save to your RomM account or brings one back.
A token needs permission to read and write saves. Only the profile that added the place can sync its saves.
Each player should add a place with their own account.

- If one side has a save, the other gets a copy. After that, RGDS compares both copies with the last sync.
- If both have different progress, sync stops. Pick **Use handheld save** to upload or **Use RomM save** to download.
  RGDS backs up the previous bytes under the player's `library/<game key>/romm/` folder.
- After downloading, start the game from the beginning and load the in-game save. Resuming a checkpoint can
  undo the import.

Sync is manual and works with matching raw `.sav` files up to 16 MiB. The filename on RomM must match the ROM
stem. Saves of different sizes are refused. Supported games include DS cartridges (`.nds`), GB, GBC, GBA, NES,
SNES, Mega Drive, Master System, Game Gear, N64, PC Engine, Neo Geo Pocket, WonderSwan and Virtual Boy.
Checkpoints, DSiWare, shared memory cards, play history and save format conversion are outside this feature.
See [Saves](SAVES.md) for locations and backups.

### Copy from a place

On a file or folder, press Y:

- **Add to library** puts games in their system's folder.
- **Download to Inbox**, or **Copy** then **Paste here** anywhere on the card.

Downloads run in the background, resume after sleep or a dropped connection, and check the size. A file of unknown
system goes to Inbox; a same-size duplicate is skipped, another gets " (2)".

## Nearby

**Without a shared network**, press **Y** in Nearby on both handhelds. Invite on one and compare
the codes before accepting on the other. [Bluetooth discovery and direct chat](NEARBY_DIRECT.md)
use a temporary two-person Wi-Fi network. Press **Y** again on both to chat on that link.

Friends on the same Wi-Fi show up on Home ("Kari · playing Mario Kart DS") and in the Control Center's Nearby sheet.

- **Befriend:** open the Nearby sheet, pick someone, and they accept the request on theirs. Both screens can show the
  same four digits.
- **Wave** buzzes their handheld.
- **Stamps** collects one stamp per friend each day your handhelds see each other on the same Wi-Fi or during
  a [Bluetooth walk](#pocket-encounters). Open Nearby and press **X** or tap **Stamps** to see a two-screen friendship card.
  Turn pages with **L/R**, left/right or the arrows. The first eight days fill the card. Further visits change
  the ink on each stamp in turn. Missed days never reset the count.
- Press **A** on a nearby friend's card to play. When you invite them, **Play again** puts the last game you both
  accepted first if it is still available to this profile. Pick the game to send the invite. **B** goes back.
- **Settings → Connectivity → Nearby:** Visible to **Off / Friends / Everyone**, friends, and Forget.

| Who sees you | What |
| --- | --- |
| Friends | Name, colour and what you are doing |
| Strangers, visibility Everyone | Name and colour |
| Strangers looking to befriend (same Wi-Fi) | Name and colour |
| Other strangers | Only a count |

It is on by default (Friends), per profile. Kid profiles need **Local wireless** and their visibility is limited to Friends.
Sending or accepting a friend request asks for the owner's PIN if set. To skip that prompt for one child,
open **Settings → Profiles**, select their profile and turn on **Add friends without PIN**.

### Pocket encounters

**Off by default.** Both friends must start a walk each time. Save each other as friends first. Then turn on
Bluetooth and open **Control Center → Nearby → X Stamps → Y Pocket encounters → A Start**. You can tap the same
controls on screen. No shared Wi-Fi is needed. Leave a few seconds for each handheld to answer the other.
The card shows **Met on this walk**. You can collect only one stamp per friend per day across both radios.
Playing together still needs Wi-Fi.

Each walk lasts up to **15 minutes**. With the lid closed the screens go dark, but the system stays awake and
uses more battery. **Y** in Stamps stops the walk. **Power** stops it and requests normal sleep. If the timer
ends under a closed lid, the usual lid policy applies, including music playback. Walks never wake a sleeping
handheld or restart on wake. A walk stops at 15% battery or less unless charging, when opening Beam or scanning
for Bluetooth devices, launching a game, changing profile, forgetting a friend or turning off Nearby.

Only saved friends can earn stamps. The walk sends no name, game, location, signing key or friend list. A radio
observer can still see Bluetooth activity. The list of friends met lasts in memory until the next walk, turning
off Nearby, switching profiles or leaving the launcher. The normal stamp card persists.

## Online play

With [game information](SCREENSCRAPER.md#filtering-by-game-information) downloaded, press **Y** in the library
and filter by **Online play** to find games marked as online-capable.

1. Connect to Wi-Fi. In the library, highlight a DS game that supports Nintendo WFC.
2. Press **X** for **Game options**, scroll down to **Online play** and choose **Wiimmfi** or **WiiLink WFC**.
3. Start the game and connect from its **Nintendo WFC** menu. Both services are community-run. Game support varies.

The choice is saved per game and profile. During play, open the game menu and press **X → DS controls → Online play**
to change services or select **Off**. A change may restart the game. Kid profiles need wireless permission.

Fast-forward is unavailable while the game is connected to the emulated access point.
You can still use it offline with a service selected.

**Mario Kart DS error 86420** can occur after sign-in when players cannot connect to each other.
Return to **Nintendo WFC Match** and try **Worldwide** again. A different opponent may connect.
You can keep your existing save and friend code.

For local multiplayer, use [Nearby](#nearby). A Nearby session takes priority for that launch.

## Playing together

A friend's Nearby row has **Play** (invite them to one of your games) and **Join** (their game is waiting).
Both need the same DS game, matched by ROM header. During a session save states and fast forward are off.

**Play** also lists your [3DS games with local play](3DS.md#two-player-local-wireless-preview), two players at a time.
They need an accepted invitation and the direct link. **Join** on the shared Wi-Fi remains a DS feature.

- Both need the same 3DS game with the same update, or both without one. If they differ, both are told.
- Mods and cheats are off for that launch. Extra content stays on.
- Games below **Not tried yet** have not run together on your handheld. They leave that group after a minute
  of being connected.
- After a session, a checkpoint from before it is [not loaded without asking](SAVES.md#checkpoints-and-starting).

**The full 3DS list, the version check and playing a 3DS game over the direct link have not been tried between two
handhelds yet.**

### The direct link

After **Play** and a yes, both handhelds leave the router and link straight to each other until the game ends, then
rejoin their Wi-Fi. Neither has internet meanwhile. **Join** stays on the shared Wi-Fi.

`runtime/play_link.py` holds the link (Beam's ad-hoc cell, worked out from the two Nearby keys). If it fails, the
DS game starts and plays alone. A 3DS invitation reports the failure and stops the launch. Its latency has not been measured on handhelds yet.

## How it works

### Network places

| File | Holds |
| --- | --- |
| `network/sources.ini` | One section per place: `type`, `name`, `host`, `share`, `user`, `domain`, `port`, `path` |
| `private/network.ini` | Passwords and RomM tokens, per place |
| `private/ssh/id_ed25519` | The handheld's SFTP key |
| `network/known_hosts` | Server keys, trusted on first use |
| `network/romm/<place>/<rom id>.ini` | Library destination and system for each installed game |
| `network/transfers.json`, `network/incoming/` | The queue and partial downloads |

These are on the device root, not per profile. The card is exFAT, so only possession of the card protects them.

- `runtime/net_sources.py`: `local`, `smb` (bundled `smbclient`, SMB2-3, credentials in a 0600 file) and `sftp`
  (OpenSSH batch mode; `SSH_ASKPASS` for passwords). Passwords are never in argv.
- The `romm` source in the same helper reads `/api/platforms` and paginated `/api/roms`. It queues the ROM ID,
  expected size, system and original filename for [content downloads](https://docs.romm.app/latest/using/downloads/).
- `runtime/mdns.py` finds `_smb._tcp`, `_sftp-ssh._tcp` and `_ssh._tcp`.
- `runtime/transfers.py add SOURCE PATH [--to DIR] | list | cancel ID | retry ID | clear | run`. Status is
  `/run/rgds/transfers`.
- `runtime/files.py` does card changes and the confirm rules.
- SFTP and the OpenSSH config are in `rgds_os_defconfig`. SMB is tested only against a fake `smbclient`.

### Nearby

`runtime/nearby.py`, or its port `src/runtime/nearby.hpp` with the same packets: one helper per profile, UDP
**49330** broadcast, plus listening on 49320 to count PictoChat rooms. It reads its keys, then drops root.

- Presence every 3 s: signed (Ed25519), sealed with the friend-shared presence secret, under an id new in every packet.
- Befriending (protocol version 2): a searching handheld sends one-time X25519 keys; the pick and the answer are sealed
  under the shared secret and carry the signing key and presence secret.
- Wave and Play invites are sealed, signed and addressed to one friend; a Wave at most every 4 s.
- Crypto is `runtime/nearby_crypto.py` (OpenSSL through ctypes, HMAC-SHA256 encrypt-then-MAC).
- Files in `<profile>/nearby/`: `key`, `friends.tsv`, `settings.ini`, `stamps.tsv`. The album stays local.
  Each saved friend's key maps to the latest date seen, a day count and the last accepted invite's DS header ID.
  Forgetting a friend removes the card. Stamps never record strangers.
- 3DS games are matched by `CTR` and the last eight digits of the title ID, followed by `-` and the update's version when
  one is on (`src/platform/ctr_wireless.hpp`). `<profile>/nearby/played.tsv` holds the ones that have been connected for
  60 seconds.
- Join matches `game code-header CRC` and reads `session/twin-waiting`. Play sends a ticket in
  `session/play-together.ini`.

#### Bluetooth walks

`runtime/pocket.py` uses Beam's management socket code and the same exclusive lock. It requires an already
powered LE controller, drops root after opening it, and uses [BlueZ management commands](https://bluez.readthedocs.io/en/latest/mgmt-api/#add-advertising-command)
with a 15-second advertising timeout renewed during the walk. Discovery runs for 2.5 seconds every 5–7 seconds.
The helper and launcher both enforce the walk deadline. The helper also exits on a closed launcher pipe.

The 31-byte legacy advertisement includes a service UUID, kind, version and three seven-byte fields. A random
challenge changes every 45 seconds. A truncated HMAC of that challenge lets friends recognise a greeting.
The last field is random until answering a recognised friend, then binds both challenges and presence secrets.
A greeting alone earns nothing. Friends share presence secrets, so use these tags for stamps only. They give
no authority to launch games, add friends or establish a player's location. A former friend may still
recognise a greeting using a previously shared secret.

On two handhelds, test with Wi-Fi off, compare the stamp counts after a pass, then close both lids through the
timeout. Check `sleep.log` for ordinary suspend and no new wake sources. Compare the charge counter with a
normal sleep and measure walk drain separately. Repeat with Beam busy, with Bluetooth off and with one device
using Power mid-walk. Physical range and battery use still need measurement.

### Two-console netplay

LAN lockstep (`lan_mp.cpp`, UDP 7063 discovery, ENet 7064) waits a round trip on every exchange, about 2.4 a frame in
Mario Kart DS. Sessions therefore run **both consoles on each handheld** and send only inputs.

- The hidden console runs with `--no-display`. It skips every safe frame and keeps the rendering needed for display
  capture and FIFO. `TwinMp` (`dscore/src/net/twin_mp.cpp`) links the consoles through shared memory, ordered by game
  time only (512 us lead). On Linux, experimental `DS_TWIN_PARK=1` sleeps on a shared futex during longer waits.
  It saved CPU time but increased wake latency in a VM. Leave it off for the baseline race.
- `InputLink` (`input_link.cpp`) sends inputs over UDP, repeating the last eight frames. If a later frame arrives
  with a gap, the receiver requests the missing input immediately. While waiting on the local console's clock, the
  sender can answer requests and resend recent inputs even when neither player can advance. `net.input_delay = auto`
  picks 1-4 frames from 16 pings.
- The host first sends saves, firmware user blocks, emulation settings, RTC start and `slot2`. Both consoles must use
  the same frame edge, timing, BIOS and build, and run at native resolution.
- Both copies log a RAM hash every 60 frames for comparison after play. A stalled local clock times out after 10 s.
- Only your own console's save is kept.
- Each extra console costs about 5.6 ms a frame and a core, so more than three players is out.

Dev tools: headless `--twin PATH --twin-role host|guest`, `--input-send HOST:PORT`, `--input-recv PORT`,
`DS_FRAME_HASH`, `DS_TWIN_LOG=1`, `DS_TWIN_JITTER_US`.

#### Checking a slow race

Compare the same track through **Play** and **Join** at the same power setting and starting temperature. Run at
least 90 seconds of racing. Keep the engine log and `/tmp/rgds-twin-PID/{hidden,visible}.log` from both devices.

- The engine reports fps and time waiting for its hidden console every 600 frames after warm-up.
- The hidden log splits its waits between incoming inputs and the local visible console. A fast child can wait for
  inputs during normal pacing. Look for a rise that coincides with low fps and increased waits in the visible game.
  A slowdown with steady input waits calls for checking CPU clocks, temperature and rendering.
- Compare each visible log's `[twin-hash]` lines with the **other handheld's** hidden log at matching frame numbers.
  A mismatch means the copies diverged. The two logs on one handheld represent different players.

## Shared radio rules

| Resource | Beam | Nearby |
| --- | --- | --- |
| BLE advert instance | 1 | 2, or 1 on single-slot radios when free |
| 16-bit UUID 0x12ED, service data byte 0 | 0x01 | 0x02 |
| IBSS subnet | 10.79.0.0/16 | 10.78.0.0/16 (reserved) |
| Ports | TCP 7071 | UDP 49330-49339 |

PictoChat has UDP 49320; DS local wireless 7063/7064. The 3DS preview uses UDP 7065 on the direct link.

- Only one process may run LE discovery at a time. Beam scans only while its sheet is open and 10 minutes after.
- Whatever takes `wlan0` out of station mode writes `/run/rgds/wlan0.owner` (`<pid> <label>`), restores with
  `usr/libexec/rgds/net wifi`, then removes it.

**Hardware:** the Wi-Fi chip offers no P2P, mesh or NAN, and cannot host an access point while joined to a network. A
soft AP and ad-hoc both work, and ad-hoc had lower latency between two handhelds. Bluetooth is 4.2, legacy advertising
only.

# Networking

Copy files from a PC or home server, see friends' handhelds nearby, and play DS games together.

[Files and network places](#files-and-network-places) · [Nearby](#nearby) · [Playing together](#playing-ds-together) ·
[How it works](#how-it-works) · [Radio rules](#shared-radio-rules)

| To | Use |
| --- | --- |
| Send games to another RG DS without a router | [Beam](BEAM.md) |
| Chat and draw | [PictoChat](PICTOCHAT.md) |
| Copy files from a computer | File sharing or USB drive (see the [README](../README.md)) |
| Fetch from an SMB share or SFTP server | [Files](#files-and-network-places) |

## Files and network places

**Settings → Files** manages the card: copy, move, rename, delete, unzip. SMB and SFTP have not been verified against
real servers on a handheld.

L/R switches between **Games, Inbox, Screenshots, Music, Card**, the Plus's **Second card**, your network places and
**Trash**. A opens, X marks, Y opens the actions, B goes up.

- Delete moves to the Trash, kept 30 days (on the second card it deletes for good).
- Saves and settings need a second confirm.
- Names with `: * ? " < > |` are refused.

### Add a network place

Choose **Add network place**, then **SMB** or **SFTP**:

1. Pick a server that was found, or **Type an address** (`host:port` works).
2. Enter a user (empty means guest on SMB).
3. SMB: password, then pick a share. SFTP: a password or **This handheld's key** (add the shown key to the server's
   `authorized_keys`), then a folder.

The place is tested when added. A server whose SSH key changes later is refused.

### Copy from a place

On a file or folder, press Y:

- **Add to library** puts games in their system's folder.
- **Download to Inbox**, or **Copy** then **Paste here** anywhere on the card.

Downloads run in the background, resume after sleep or a dropped connection, and check the size. A file of unknown
system goes to Inbox; a same-size duplicate is skipped, another gets " (2)".

## Nearby

Friends on the same Wi-Fi show up on Home ("Kari · playing Mario Kart DS") and in the Control Center's Nearby sheet.

- **Befriend:** open the Nearby sheet, pick someone, and they accept the request on theirs. Both screens can show the
  same four digits.
- **Wave** buzzes their handheld.
- **Settings → Connectivity → Nearby:** Visible to **Off / Friends / Everyone**, friends, and Forget.

| Who sees you | What |
| --- | --- |
| Friends | Name, colour and what you are doing |
| Strangers, visibility Everyone | Name and colour |
| Strangers looking to befriend (same Wi-Fi) | Name and colour |
| Other strangers | Only a count |

It is on by default (Friends), per profile. A Kid profile needs wireless permission, is never visible to strangers, and
befriends only after the owner's PIN.

## Playing DS together

A friend's Nearby row has **Play** (invite them to one of your DS games) and **Join** (their game is waiting).
Both need the same game, matched by ROM header. During a session save states and fast forward are off.

### The direct link

After **Play** and a yes, both handhelds leave the router and link straight to each other until the game ends, then
rejoin their Wi-Fi. Neither has internet meanwhile. **Join** stays on the shared Wi-Fi.

`runtime/play_link.py` holds the link (Beam's ad-hoc cell, worked out from the two Nearby keys). If it fails, the
game starts and plays alone. Its latency has not been measured on handhelds yet.

## How it works

### Network places

| File | Holds |
| --- | --- |
| `network/sources.ini` | One section per place: `type`, `name`, `host`, `share`, `user`, `domain`, `port`, `path` |
| `private/network.ini` | Passwords, per place |
| `private/ssh/id_ed25519` | The handheld's SFTP key |
| `network/known_hosts` | Server keys, trusted on first use |
| `network/transfers.json`, `network/incoming/` | The queue and partial downloads |

These are on the device root, not per profile. The card is exFAT, so only possession of the card protects them.

- `runtime/net_sources.py`: `local`, `smb` (bundled `smbclient`, SMB2-3, credentials in a 0600 file) and `sftp`
  (OpenSSH batch mode; `SSH_ASKPASS` for passwords). Passwords are never in argv.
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
- Files in `<profile>/nearby/`: `key`, `friends.tsv`, `settings.ini`.
- Join matches `game code-header CRC` and reads `session/twin-waiting`. Play sends a ticket in
  `session/play-together.ini`.

### Two-console netplay

LAN lockstep (`lan_mp.cpp`, UDP 7063 discovery, ENet 7064) waits a round trip on every exchange, about 2.4 a frame in
Mario Kart DS. Sessions therefore run **both consoles on each handheld** and send only inputs.

- The hidden console is a headless child. `TwinMp` (`dscore/src/net/twin_mp.cpp`) links the two through shared memory,
  ordered by game time only (512 us lead).
- `InputLink` (`input_link.cpp`) sends inputs over UDP, repeating recent frames. `net.input_delay = auto` picks 1-4
  frames from 16 pings.
- The host first sends saves, firmware user blocks, emulation settings, RTC start and `slot2`. Both consoles must use
  the same frame edge, timing, BIOS and build, and run at native resolution.
- A RAM hash every 60 frames ends the session on a desync. A missing or stalled peer ends it after 10 s.
- Only your own console's save is kept.
- Each extra console costs about 5.6 ms a frame and a core, so more than three players is out.

Dev tools: headless `--twin PATH --twin-role host|guest`, `--input-send HOST:PORT`, `--input-recv PORT`,
`DS_FRAME_HASH`, `DS_TWIN_LOG=1`, `DS_TWIN_JITTER_US`.

## Shared radio rules

| Resource | Beam | Nearby |
| --- | --- | --- |
| BLE advert instance | 1 | 2 (reserved) |
| 16-bit UUID 0x12ED, service data byte 0 | 0x01 | 0x02 (reserved) |
| IBSS subnet | 10.79.0.0/16 | 10.78.0.0/16 (reserved) |
| Ports | TCP 7071 | UDP 49330-49339 |

PictoChat has UDP 49320; DS local wireless 7063/7064.

- Only one process may run LE discovery at a time. Beam scans only while its sheet is open and 10 minutes after.
- Whatever takes `wlan0` out of station mode writes `/run/rgds/wlan0.owner` (`<pid> <label>`), restores with
  `usr/libexec/rgds/net wifi`, then removes it.

**Hardware:** the Wi-Fi chip offers no P2P, mesh or NAN, and cannot host an access point while joined to a network. A
soft AP and ad-hoc both work, and ad-hoc had lower latency between two handhelds. Bluetooth is 4.2, legacy advertising
only.

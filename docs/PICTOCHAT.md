# PictoChat

A chat pad for RG DS handhelds, available from Home. It is an original app: it uses no Nintendo
code or artwork and cannot talk to the PictoChat in a real DS or DSi.

[Using it](#using-it) · [Controls](#controls) · [Wi-Fi and privacy](#wi-fi-and-privacy) · [How it works](#how-it-works)

![The lobby: four chat rooms with floor plans, how many people are in each, and your profile](images/pictochat-lobby.png)

![Chat Room C: the upper screen shows the log, the lower one the pad, tools and keyboard](images/pictochat-room.png)

## Using it

**Just two handhelds?** Press **Y** in both lobbies. Invite on one, check that the six digits match,
then accept on the other. Both enter a [direct chat](NEARBY_DIRECT.md) without a shared Wi-Fi network.
Press **B** to leave and restore Wi-Fi.

1. **Lobby:** Chat Rooms A to D show who is inside (up to 16 each). Nobody sees you until you join. Tap your profile to
   change name and colour.
2. **Pad** (lower screen): draw with the pen in eight inks or rainbow, erase, type or stamp, then **Send**.
3. **Log** (upper screen): everyone's messages on cards in their colour, with joins and leaves.

Your colour starts as *automatic* (the launcher's accent); pick one of the 16 DS colours to override it. It is stored in
`userdata/pictochat.ini`. In the keyboard, the key beside Q shows accents and the bottom-left key stamps.

Album pictures can be sent into a room ([SCREENSHOTS.md](SCREENSHOTS.md#getting-pictures-off-the-handheld)).

## Controls

| Control | Action |
| --- | --- |
| Touch | Draw; tap tools, inks, keys and arrows. Hold an arrow to scroll |
| D-pad | Move on the keyboard; in the lobby, between rooms |
| A | Press the key; in the lobby, open the room |
| Start | Send (lobby: join) |
| B, Anbernic | Leave the room; in the lobby, leave PictoChat |
| X / Y | Undo / pen and eraser |
| L / R | Scroll the log older / newer |
| L2 / R2 | Previous / next ink |

## Wi-Fi and privacy

For the regular lobby rooms, both handhelds need the same network, and the router must let devices see each other (guest networks and client
isolation block it). A phone hotspot works. Without a connection the pad still works alone.

**PictoChat does not encrypt messages or verify names.** Direct chat uses a temporary WPA2 network. Anyone in the same room on the same network can read what you
send and use any name. Use it with friends on a network you trust.

## How it works

`runtime/pictochat_net.py` runs only while PictoChat is open and broadcasts on **UDP 49320**, with no pairing or
account.

- It listens in the lobby but sends nothing until you join; then it says hello every 2 s, and goodbye on leaving.
- A message is at most 8 KiB, sent in pieces, twice. A sender gets a burst of 6, then 3 a second.
- The launcher runs as root, so it never reads packets. The helper drops root once its socket is bound and passes on
  only whole messages, which the launcher decodes strictly (fuzz-tested).

| File (`src/launcher/`) | Role |
| --- | --- |
| `keyboard.hpp` | The launcher's one keyboard, with accent and stamp layers |
| `pictochat_core.hpp` | Message format (pen, text, stamp and picture operations), decoder, pen and stamps |
| `pictochat_app.hpp` | Rooms, people, pad, sending and the helper process |

`tools/build_pictochat_icon.py` makes the Home icon. Messages are drawing operations, not images (typically 1-2 KB).

Run two copies on one computer:

```bash
RGDS_PICTOCHAT_ARGS="--port 45101 --bind 127.0.0.1 --targets 127.0.0.1:45102" build/host/rgds-launcher --preview --home --data /tmp/a
RGDS_PICTOCHAT_ARGS="--port 45102 --bind 127.0.0.1 --targets 127.0.0.1:45101" build/host/rgds-launcher --preview --home --data /tmp/b
```

Tests: `tests/test_pictochat_core.py`, `test_pictochat_app.py`, `test_pictochat_net.py`, `test_pictochat_ui.py`.

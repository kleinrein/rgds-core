# Two handhelds without a router

On RG DS OS, open **Control Center → Nearby** on both handhelds to meet or add a friend.
For a quick chat, both players can start in the **PictoChat lobby** instead. Use the same screen on both.

1. Tap **Bluetooth** or press **Y** on both. A four-character label identifies each screen for this search.
   Use Left and Right or tap the sides to pick a handheld if several are in range.
2. One person presses **A** to invite. Compare the six digits on the two screens. If they match, the other
   person presses **A** to accept. Press **B** to decline or cancel.
3. Both handhelds temporarily leave their Wi-Fi connections. The accepting handheld hosts a local WPA2
   network. The other one joins automatically. There is no system pairing, password entry or internet access.
4. In **Nearby**, pick the other person and use **Befriend** as usual. Accepting the connection alone
   saves no friend. Existing friends can wave. To chat on this link, press **Y** on both handhelds.
   Starting from **PictoChat** goes straight into a two-person Room A.
5. Press **B** to leave the room or close Nearby. Wi-Fi returns to its previous setting. The other
   handheld may take a few seconds to notice. To use the usual LAN rooms, join A–D from the lobby.

Search lasts two minutes. Invitations expire after 45 seconds. Finish any active Beam transfer first.
Bluetooth search takes over from idle Beam visibility and ends a Pocket walk. Kid profiles need wireless
permission and the relevant app permissions. The normal owner PIN check still applies to adding friends.

## How it works

- `runtime/nearby_direct.py` uses Beam's exclusive Bluetooth lock and management socket. Its 31-byte advert
  and 31-byte scan response use service UUID 0x12ED, kind 0x03, and carry a fresh X25519 public key split
  between the two fields. The mode separates chat from friend discovery. No name, game or permanent ID
  is advertised. With Nearby enabled, a keyed hint lets saved friends display a name from their local list.
  A former friend may still recognise this hint. It is never proof of identity.
- An invite targets a single ephemeral key. The shared secret and both public keys determine the comparison
  code, control tags, network name and random session password. Compare the codes in person. Display names
  in PictoChat remain unverified. The temporary network protects the radio link. PictoChat has no separate
  message encryption.
- Before borrowing wlan0 the launcher stops the normal LAN helpers. The link uses Beam's access point
  setup without its browser or DHCP server. The guest runs a temporary supplicant. Both use static
  10.78.x.1 and .2 addresses and exchange session heartbeats on UDP 49331. A missing peer ends the link
  after 10 seconds. The radio helper watches launcher EOF and restores the previous Wi-Fi state on exit.
- The launcher restarts Nearby (UDP 49330) or PictoChat (UDP 49320) with a single peer and interface.
  Direct mode skips broadcasts and drops other sources. DS multiplayer and group chat use their usual
  paths outside this two-person session.

## Verification

The launcher tests share a simulated Bluetooth directory via `RGDS_DIRECT_AIR` in preview, with loopback
in place of the radio. See `tests/test_nearby_direct.py`, `tests/test_nearby_ui.py` and
`tests/test_pictochat_ui.py`.

On hardware, repeat with Wi-Fi initially off and with different saved networks. Check discovery on both
boards, compare codes, decline once and then accept. Exchange a drawing each way, add a friend, wave,
and open chat from Nearby. Check recovery after a lid close during setup and after a lost peer. Confirm
both devices restore their prior Wi-Fi setting. Range, timing and coexistence with audio need hardware testing.

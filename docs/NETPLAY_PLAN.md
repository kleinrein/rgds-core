# Two-console netplay for DS local wireless

Status, 2026-11-26: phase 1 done (TwinMp, `dscore/src/net/twin_mp.cpp`, headless `--twin PATH --twin-role host|guest`).
Phase 2 done (`dscore/src/net/input_link.cpp`, headless `--input-send HOST:PORT`, `--input-recv PORT`,
`--input-delay D`). Phases 3-4 not started.

## Why

DS local wireless today is lockstep over the LAN (melonDS-style, `dscore/src/net/lan_mp.cpp`). Every multiplayer
exchange the game makes waits for a round trip between the handhelds. Mario Kart DS makes about 2.4 a frame in a
race, so the round trip sits inside every frame.

Measured in a real two-handheld race on 2026-11-26, after the Wi-Fi timer fix (below):

| | RG DS (host) | RG DS Plus (guest) |
|---|---|---|
| Race | 47-52 fps | 42-52 fps |
| Waiting on the network | 7-8.6 ms a frame | 7.5-9.3 ms a frame |
| Menus before the race | 60 fps, 0 ms | 59 fps, 0.1 ms |

The ping between the two averages 5.0 ms through the home router (2.6 min, 18 max); the spikes are the stutters.
A better router or the same Wi-Fi band shaves some of this, but the lag is still set by the network, and it only
works on one shared LAN.

## The idea

Each handheld runs **both** consoles: its own, shown on its screens, and the other player's, hidden. The two
consoles on one handheld talk local wireless to each other through shared memory, with no network in between. Only
the buttons and touches cross the network, a few bytes a frame, sent a few frames ahead (input delay), so a 5 ms
or even 50 ms round trip no longer stalls a frame. Both handhelds compute the same thing from the same inputs, so
the hidden console on one is the visible console on the other.

This also opens the door to playing over the internet (a relay server for the inputs), which lockstep can't do.

## Measured feasibility (RG DS Plus, MKDS, headless, 2026-11-26)

- **Cost of the hidden console.** With drawing skipped (`--frameskip`, which still draws frames the game reads
  back), a hidden MKDS console takes **5.6 ms a frame** mean, 9.3 ms p95, 11.7 ms p99, one core. A drawn one (CPU
  3D, one core) takes 13.1 ms. Both at once on separate cores: 13.5 and 5.8 ms, about 3% slower each. Four cores
  leave room for the GPU and present threads.
- **Skipping drawing does not change the game.** A run drawing every 10th frame matched a fully drawn run on all
  300 of the frames it drew (3000 frames).
- **Run to run.** Two runs: identical hashes on all 3000 frames.
- **Across handhelds.** RG DS and Plus: byte-identical frame hashes for 3000 frames (same engine binary).

The Wi-Fi timer fix that made this cheap: the 8 us Wi-Fi tick was a scheduler event each (125,000 a second, each
ending the JIT's run) and cost ~30% of a MKDS frame. `Wifi::us_timer(ticks)` now runs 4 ticks per event while the
radio is quiet (`radio_quiet()`), 8.2 vs 7.9 ms with the radio off.

## Design

### 1. The twin link (the hard part)

The two consoles on one handheld are two engine processes (the JIT runtime `g_rt` is global, so not two consoles in
one process). Their wireless exchange must come out identical on both handhelds whatever the scheduling, so it is
synchronised by **game time**, never wall time:

- `TwinMp` (`dscore/src/net/twin_mp.cpp`), an `MpTransport` over a file-backed shared block: a message ring each
  way and each side's published clock. Both consoles boot together, so their scheduler clocks are one timeline.
- A message sent at game time s reaches the other console at s + 512 us (the lead).
- A console at time c answers "nothing yet" only once the other's clock has passed c - lead: nothing older can
  still come. Otherwise it waits (a spin). Two consoles can never both wait, since each waits only for the other to
  be within the lead of it.
- The host, as its CMD goes out, promises to send nothing until the reply window ends, and collects replies until
  they are in or the other's clock passes the window: what the hardware does, decided in game time.
- Otherwise the queue rules are LanMp's, so the DS side behaves as over the LAN. No core change, nothing reads a
  clock. The frontend publishes the clock after every frame, so a console with its radio off holds the other up
  by a frame at most.

### 2. The input session (between handhelds)

- One handheld hosts, the other joins (the existing Play together page and discovery).
- **Start from the same place.** Before the start, the host sends the guest everything that shapes a console: both
  battery saves, both firmware user blocks (names, birthday), the config that changes emulation, and one clock
  start time for both RTCs. Each handheld then boots both consoles from that.
- **Inputs.** Every frame each handheld sends its pad and touch for frame n + D (D frames of input delay, about 3 to
  start: 50 ms, enough for a 5-30 ms round trip). A console runs frame n only when it has both players' inputs for
  n; if the other side's inputs are late, both consoles wait (a stall, not a desync).
- **Desync check.** Every 60 frames each side sends a hash of both consoles' RAM; a mismatch ends the session with
  a clear message (and a log of the frame).
- Transport: UDP with redundancy (each packet repeats the last few frames' inputs), so a lost packet costs nothing.

### 3. What the player sees

- Same Play together page: Local wireless, then Play now. The session tiles stay.
- Save states and rewind stay off in a session, as now.
- Leaving: the hidden console is closed; your own console's save is written as usual. The other player's console
  save on your handheld is thrown away (it belongs to the other handheld).

## Phase 1 result (2026-11-26)

Two headless consoles on the Mac (interpreter build), linked by TwinMp, driven by scripted taps (`tools/mkdsin.py`):
host Multiplayer -> Create group -> Normal -> Cut off -> VS, guest Multiplayer -> the group, then A through
character, kart and course; both hold A from frame 5000 and steer. They race on Figure-8 Circuit with items
(8000 frames). Frame hashes of both consoles were identical between a plain run and one with the guest started 3 s
late and six CPU hogs running (host waits 18 s vs 61 s).

## Phase 2 result (2026-11-26)

The RG DS and the RG DS Plus, each running both consoles as two headless processes (own core each, drawing
skipped), only inputs crossing the home Wi-Fi (UDP, 3 frames of delay, last 8 frames repeated in each packet):

- **Same game on both handhelds.** Main RAM, shared and ARM7 WRAM, DTCM and both CPUs' registers hashed every frame
  (`DS_FRAME_HASH`): identical on both handhelds, for both consoles, all 8000 frames (menus, lobby, a race).
- **Speed.** Unpaced, a race frame of the pair costs 7.6 ms mean (p99 9-10 ms) on either handheld. Paced at 60 fps
  (`--pace`), 3000 race frames took 50.1 s on all four consoles: a steady 60 fps (50.14 s is 60 fps).
- **The lead.** Publishing the clock only on transport calls (every 512 us on the host) made the twins take turns.
  Now `MpTransport::tick()` publishes it every Wi-Fi timer event, and the lead is 512 us: 128 us cost 10.6 ms a race
  frame, 512 us 7.4 ms, 2 ms 7.6 ms (one handheld, pair only).

Not yet measured: the visible console's drawing in the real engine (GPU) on top of the pair's 7.6 ms. Phase 3 will.

## Phase 3 status (2026-11-26): held back

Local wireless is hidden from players for now. A development handheld turns it on with the file
`dev/local-wireless` in its data folder (/data/rgds/userdata/dev/local-wireless), read by the launcher at start
(`g_local_wireless`) and by runtime/emulators.py (`local_wireless`). The engine side (`net.mode = twin`,
TwinSession, `rgds-twin`) stays in the tree.

What works: the handhelds find each other (a waiting LanMp host keeps beaconing; two hosts settle by address), seats
cross, the hidden console starts, both run at ~60 fps. Fixed on the way: a resume state put the shown console minutes
ahead of its copy (Smooth now always boots fresh); a send inside a promised reply window and a ring/clock read race in
TwinMp made the link's answers depend on the machine (a headless pair under `DS_TWIN_JITTER_US` now matches an
undisturbed run for all 7000 frames, race included); InputLink says goodbye and waits through the other's menu.

What fails: MKDS shows "An error has occurred". Each handheld now writes its shown console's `[twin-hash]` lines to
/tmp/rgds-twin-PID/visible.log beside the hidden one's hidden.log; the shown console and its copy on the other
handheld differ **at frame 0**. So the SDL engine and the headless child do not boot the same machine. Suspects,
in order: the firmware each builds (user settings, the Wi-Fi sidecar, language), settings only the SDL engine
applies at start (bridge hooks, DS_LID_PULSE, microphone, emu.* options from config.ini, frameskip), the RTC
start, save handling (the SDL engine's .sav path vs `--save`). Next round: dump both machines' state at frame 0
(DS_FRAME_HASH per region) and diff, then make the child take the exact options the engine resolved.

## Phase 3, round 2 (2026-11-30): the frame-0 difference found

The shown console and its copy on the other handheld differed from frame 0 because they did not cut their frames at
the same place. RG DS launches DSCore with `DS_FRAME_EDGE=vblank` (a frame ends where VBlank begins, a refresh less
input latency), but the core cuts at VBlank only for a frame it draws; the hidden copy draws nothing
(`--frameskip 1000`), so its frames end at line 0. Each input then landed 70 lines apart in the two copies, on either
side of the VBlank where games read the keys, and the RAM hashes were taken at different moments. On the Mac the pair
reproduces it exactly: with `DS_FRAME_EDGE=vblank` all 395 frames differ from frame 0; with the line-0 edge none of
400. runtime/emulators.py now launches a two-console session with `DS_FRAME_EDGE=line0` (one frame more latency, in a
session only).

Also fixed in this round (found by comparing the two programs' boot on the Mac):
- The engine put a Rumble Pak in slot 2 whenever rumble is on (`RGDS_RUMBLE`, 80 on the handhelds); the child never
  did. The seat now carries `slot2` and the child gets `--slot2 rumble`.
- `--timing turbo` in the headless child set the fast timing only; the seat now sends the resolved timing.
- The engine's frameskip may skip a frame the game reads back (`emu.frameskip_capture`); off in a session.
- The child is given the engine's BIOS and firmware paths, the BIOS ids are compared, and a live Online play
  toggle can no longer take the radio from a session.
- Built with one compiler: the shipped engine is GCC 13.3 + PGO, the old `rgds-twin` was clang. A test build of both
  from one tree: `build/engine-gcc/twin-test/` (scratch driver, not yet in tools/).
- A session runs native resolution: the Vulkan renderer's 3D differs from the software 3D the hidden copy uses in
  what a game reads back by display capture.
- The game is matched by ROM header (game code, header CRC) and size, not by file name.
- `DS_TWIN_WAITING_FILE`: the engine keeps the file while it looks for the other handheld (Nearby's Join reads it).

With the copies identical on the handhelds (52 checks, frames 0-3060), MKDS still said "An error has occurred" at
Cut off. Cause: TwinMp's reply window. A CMD sent at game time s reaches the client at s + lead (512 us); the client
answers when it sees it, and the reply is stamped s + lead + its own delay, so the host judged it against a window
of 112 + (clienttime + 10) us (~816 us for MKDS) without the lead, and missed every reply (695 of 695 CMDs, "got
0"). The join uses plain frames, so the lobby formed; the game acted on the missing replies when the group closed.
`TwinMp::recv_replies` now judges a reply as of `until + kLead` and closes the window once the other console's clock
has passed that: the exchange behaves as if there were no lead, still decided in game time only. (The earlier
"11000-frame race" on the Mac had in fact failed its first join and re-joined.) Mac proof after the fix, device
conditions (Rumble Pak, `--timing fast`, `DS_FRAME_EDGE=line0`, `DS_PACE=display`, the same nickname on both): the
SDL engines and the hidden copies identical for 11050 frames, both screens in a two-player race. `DS_TWIN_LOG=1`
prints every message and reply window. Still to see on the handhelds: the JIT pair and a full race; the host now
waits one lead longer per reply window.

## Phase 3, round 3 (2026-11-30): first race on the handhelds, then latency and leaving

The owner raced MKDS on both handhelds after the reply-window fix. Two problems followed, both fixed on the Mac:
- **Leaving hung the other handheld.** TwinMp's waits spun on the clock of a console that had died (its destructor
  never ran). The shared block now has `gone[2]`; a dead child (`child_running()`), a quit, or a clock that stands
  still for 10 s (`DS_TWIN_PATIENCE_MS`) counts as gone, after which the link answers like an empty radio: the game
  shows its own communication error and the engine stays responsive. Waits sleep after a spin, and an orphaned child
  exits by itself.
- **Input lag.** A session added 3 frames of input delay and one more from the line-0 frame edge. Now both consoles
  cut every frame at VBlank, drawn or not (`Gpu::set_edge_always`), so the low-latency edge stays on; and
  `net.input_delay = auto` picks the smallest delay that covers the link (host: 16 pings in the seat exchange,
  D x 16.7 ms >= 1.5 x p95/2 + 6 ms, 1..4). Mac: delay 1 on loopback; press-to-state 3 frames before, 1 after. The
  home Wi-Fi (~5 ms mean, 18 ms max) should give 1-2.

## Phase 3, round 4 (2026-12-01): a full race, a crash on quit, the setting removed

The owner raced with Nearby's Play together on the new image: delay 1 (link 4.5 ms p95), hashes matched. Three things:
- **Quit crashed the guest (launch error 139).** `run()` hooked TwinSession's TwinMp in as the radio's transport;
  at return `twin` was destroyed first, then `transport_off` (declared earlier, for the LAN path) called `end()` on
  the freed TwinMp, because the radio was still on. Only the side that quit first, in a session, hit it. A guard
  right after `twin` now unhooks it first. Mac repro (guest quits mid-race, `pair/early.sh`): 139 before, 0 after.
- **The per-game Local wireless setting is gone.** Only Nearby's Play or Join starts a session (its one-launch
  ticket, `session/play-together.ini`); a game's old `wireless=1` is ignored (runtime and the C++ plan). Game options
  and DS controls show Online play as their own row; the Play together page is the live session's only.
- **Frame rate sinks during a race:** both handhelds went 59.9 -> 47 fps over a 75 s race with 8-11 ms a frame
  waiting for the hidden console (it starts at 0.1-1 ms). Not yet looked at: heat (two consoles, the 80 C limit) or
  the hidden copy's software 3D in busier scenes.

## Phases

1. **TwinMp in headless:** two headless processes on one machine, linked by TwinMp, run MKDS (or Download Play)
   into a multiplayer session from recorded inputs. Check: the session forms, and two runs give identical hashes.
2. **Input session in headless:** two pairs on two handhelds over UDP, inputs only; desync checks pass for a full
   race.
3. **The SDL engine:** the visible console in `rgds-experimental`, the hidden one as a `--twin` headless child
   pinned to its own core; Play together wiring; save handling.
4. **More than two players:** each handheld runs every player's console (cost: 5.6 ms and a core per extra
   console, so three players is the limit on four cores).

## Open questions

- Battery saves: games that write the save during a session (MKDS records, Pokemon trades) write it on both
  handhelds' copies; only your own console's copy is kept.
- Heat: two consoles keep two more cores busy; the 80 C Performance mode limit needs a longer race test.
- Games that use the real-time clock or the microphone in multiplayer need those fed from the session too.

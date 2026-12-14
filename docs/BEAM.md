# Beam

Send games, music, videos and books from one RG DS or RG DS Plus to another nearby, with no router. Covers come along,
and saves never travel.

[Using it](#using-it) · [What is sent](#what-is-sent) · [Speed](#speed) · [How it works](#how-it-works) ·
[Testing](#testing)

## Using it

1. Both players open **Beam** in the Control Center (top row, beside Wi-Fi and Bluetooth). Tap the tile to turn it on;
   the chevron or X opens the sheet.
2. The sender picks a person ("Right here" means next to you).
3. Pick things: the pill in the header switches **Games / Music / Videos / Books** (Y opens it, L/R steps). X sends.
4. The receiver's shade comes down: **A** accepts, **No thanks** declines. B only closes the sheet.

Both handhelds leave their Wi-Fi network during the transfer and go back afterwards. Idle sleep waits while a request or
transfer is on. A closed lid still sleeps, and sending again carries on where it stopped.

## What is sent

| Kind | Sent | Lands in |
| --- | --- | --- |
| Games | All the game's files (tracks, discs, folder games), plus `box.bmp`, `title.bmp`, `snap.bmp`, `icon.bmp`, `info.ini`, `manual.pdf`, synopses | The system's games folder under the same subfolders (Game Gear, SG-1000 in `sms`) |
| Music | Album folders with cover and lyrics, or loose songs | The music folder, same artist and album folders |
| Videos, books | The same way; a film takes its subtitles and cover | `/data/videos`, `/data/books` |

Saves (`.sav`, `.srm`, `.dsv`, states) and `stats.ini` are **never** sent. A file already there at the same size is
skipped. A different file with the same name gets a number (`Zelda (2).gba`); nothing is overwritten.

## Speed

About 4-5 MB/s: a DS game in 15 seconds to a minute, a 1 GB game in under 4 minutes.

## How it works

| Step | Radio | What happens |
| --- | --- | --- |
| Open | Bluetooth LE | Each advertises DS name, colour, model and state, and scans while Beam is open and for 10 minutes after |
| Send | Bluetooth LE | The sender's advert becomes a knock: target, random nonce, count, size, first title and system |
| Accept / decline | Bluetooth LE | The receiver's advert answers with the nonce |
| Link | Wi-Fi ad-hoc (IBSS) | SSID, channel 1/6/11, cell address and 10.79.x.1 (sender) / .2 (receiver) all derive from the nonce |
| Move | TCP 7071 | The receiver proves the nonce, asks for the files it lacks and from where; the sender streams with `sendfile`, covers first |

**Security:** the ad-hoc link has no encryption (`key_mgmt=NONE`), and the nonce is visible in the advert. Don't treat a
transfer as private.

### Parts

- `runtime/beam.py`: the helper (BLE through the kernel management socket, wpa_supplicant `mode=1` for the link).
  Commands are JSON datagrams on `<run>/beam.sock` (`visible hide send accept decline cancel clear quit`); state is
  `session/beam.ini`; log `logs/beam.log`; one instance via `<run>/beam.lock`. It exits when neither visible nor moving
  and restores Wi-Fi and Bluetooth.
- `src/launcher/beam.hpp` (model) and `beam_screen.hpp` (tile, sheet, input).
- Partial files are kept in `beam/incoming/` for resume.
- Radio sharing with Nearby and PictoChat: [NETWORK.md](NETWORK.md#shared-radio-rules).

### Speed limit

The RTL8821CS with `rtw88` sends at most about 6 MB/s over SDIO (receiving is 10 MB/s or more). Don't retry a soft AP,
HT40 or 5 GHz to speed up Beam: all were measured and the send path is the limit. What is left is Beam's own overhead
(disk reads, writes, fsync) or the driver.

### Translations

Every Beam sentence is in all catalogs under `assets/locales`. Use at most one value per sentence, built in English and
looked up whole (`beam_t`, the `{0}` patterns), and put more specific patterns first: the first match wins.

## Testing

- `tests/test_beam.py` runs two helpers (transfer, skip, decline, name clash, resume, speed) and the model under
  sanitizers (`tests/beam_test.cpp`).
- `tests/test_beam_ui.py` drives the preview launcher against a helper.
- `RGDS_BEAM_AIR=<folder>` swaps the radios for files; `RGDS_BEAM_TEST_RATE=<bytes/s>` slows the loopback.
  `RGDS_BEAM_FREQ`, `RGDS_BEAM_COUNTRY` and `RGDS_BEAM_HT40` are dev switches.

Not yet verified on a handheld: sending from the Control Center sheet (the helper is verified both ways on both models),
starting with Wi-Fi off, a real game and album into the real folders, and closing the lid mid-transfer. When testing
an access point by hand, add a watchdog that restores Wi-Fi.

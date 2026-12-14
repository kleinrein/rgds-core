# Menu sounds and music

**Settings → Sound → Sounds & music** has:

| Setting | Default | Notes |
| --- | --- | --- |
| Menu effects | On | Cues for navigation, confirm, back, favourite, typing, save/load, resume, launch, lid |
| Effects volume | | Includes Mute; a preview picker plays each of the 17 sounds |
| Menu music | On | One loop on Home, library and settings |
| Music volume | 40% | Includes Mute |

System mute silences everything. The volume buttons scale the menu's audio as well (12 dB from 100% to silent).
Music stops for games, the game menu, the microphone test and sleep.

[Sleep sounds](#sleep-and-wake) · [How it works](#how-it-works) · [Sources and rebuilding](#sources-and-rebuilding)

## Sleep and wake

Closing the lid plays a short cue and blanks the screens. Reopening within 5 seconds restores them without deep sleep.
Opening after a longer closure plays the opening cue once the handheld has woken.

## How it works

- 17 mono PCM16 WAVs at 32 kHz in `assets/sounds/`; nothing is synthesized, read or allocated in the audio callback.
- Four voices at most, navigation one of them; rapid input is rate-limited, not queued. With effects and music off, no
  audio device is opened.
- Save and load cues play only after the supervisor acknowledges success. Launch waits for its sound at most 1.5 s.
- The lid cues are stereo because the RK817 rejects mono. RG DS processes share a private ALSA mixer (48 kHz stereo,
  512-frame periods); `/etc/asound.conf` is never edited, and custom configurations are respected.
- Music is `assets/music/menu.wav`: mono IMA ADPCM, 32 kHz, a 62 s loop, decoded once by `menu_music.hpp` on a helper
  thread (about 3.3 MB in memory).

## Sources and rebuilding

The cues and the music were generated with Suno v6-mini on a free account and edited; this records provenance, not a
claim of commercial redistribution rights (see `THIRD_PARTY.md`). None is a Nintendo recording.

- Cues: [Stardust Launch](https://suno.com/song/f35dab5d-67c0-450b-b6b1-7e4309aa1674),
  [Bubble Step](https://suno.com/song/e278d740-9123-407f-817c-6da9b746f979),
  [Pocket Portal](https://suno.com/song/1a165315-96a4-4938-b323-6ef37f9f009e),
  [Crystal Keepsake](https://suno.com/song/40ca4bc4-7c89-4ef1-95da-38732d39524c).
- Music: "RGDS – Heavenly Menu", seconds 32-96 with a 2 s crossfade.

Originals are kept locally under `build/menu-sounds/sources/` and `build/menu-music/sources/`. Rebuild (needs ffmpeg);
`build_menu_music.py --synth` renders an original fallback when there is no source:

```bash
python3 tools/build_menu_sounds.py --sources build/menu-sounds/sources
python3 tools/build_menu_music.py --source build/menu-music/sources/heavenly-menu-take1.m4a --start 32 --duration 64 --crossfade 2
python3 -m unittest discover -s tests -p test_menu_sounds.py -v
python3 -m unittest discover -s tests -p test_sleep_sounds.py -v
```

Host tests use SDL's dummy driver, which cannot reproduce RK817 behaviour.

# Sound toy

Record a word, play it back through 24 voices, and draw on the lower screen to bend it. One of the recordings can be the
startup sound.

[Using it](#using-it) · [Voices](#voices) · [How it works](#how-it-works) · [Testing](#testing)

## Using it

Open **Sound toy** on Home (hide it with **Settings → Sound → Sound toy**).

| Button | Does |
| --- | --- |
| **X** | Record up to 10 s (X, A or B stops). Silence is trimmed and the sound plays |
| **Left/Right**, or tap a face | Choose a voice; six to a page, swipe to turn |
| Draw on the pad | Bend pitch: left to right is time, up or down up to an octave. Works while playing |
| **Y** | Clear the curve; with none, press twice within 3 s to delete the sound |
| **L/R** or **Up/Down** | Six sound slots, each with its own voice and curve |
| **Start** | Make this the startup sound (up to 4 s), or turn it off. Mute keeps startup quiet |

## Voices

| Page | Voices |
| --- | --- |
| 1 | Normal, Chipmunk, Robot, Monster, Backwards, Echo |
| 2 | Alien, Giant, Ghost, Underwater, Choir, 8-bit |
| 3 | Telephone, Megaphone, Cave, Jelly, Scratch, Whisper |
| 4 | Sloth, Speedy, Astronaut, Dragon, Baby, Opera |

Sloth and Speedy change speed but keep your pitch.

## How it works

| Part | Where |
| --- | --- |
| Voices, curve, trimming, WAV | `src/launcher/voice_toy.hpp` (pure C++) |
| Faces | `src/launcher/voice_faces.hpp` |
| Screens, input, recording, startup | `voice_toy_screen.hpp`, state in `voice_toy_ui.hpp` |
| Playback | `MenuAudio::play_toy` in `menu_audio.hpp` |
| Microphone | `runtime/microphone_test.py --record` |

- Each voice is a `VoiceSpec` recipe (tape speed, pitch shifters, ring modulation, filters, drive, crusher, comb, echo,
  room, vocoder, scratch) ending in a soft limit.
- `voice_toy::Player` runs in the menu audio callback (no allocation, locks or files), so a curve drawn mid-sound is
  heard at once. It plays even with menu effects off.
- Recording streams mono PCM16 at 16 kHz for at most 11 s; nothing is written by the helper. Menu cues and music are
  silent meanwhile.
- Files in `userdata/sound-toy/`: `slot-N.wav`, `slot-N.ini` (`voice=`, 64 `bend=` values), `startup.wav` and
  `startup.ini`.
- The state file keeps old Home tile numbers: last played is written as `home 6`, tile 6 as `home 7`.

## Testing

The preview has no microphone: Record makes up a "hello", or reads the WAV named by `RGDS_SOUND_TOY_WAV` (mono PCM16,
up to 48 kHz). To make one on a Mac:

```bash
say -o /tmp/hello.aiff "Hello! Do you want to play with me?"
afconvert -f WAVE -d LEI16@16000 -c 1 /tmp/hello.aiff /tmp/hello.wav
RGDS_SOUND_TOY_WAV=/tmp/hello.wav make preview
```

```bash
python3 -m unittest tests.test_voice_toy -v
```

`RGDS_TEST_LAUNCHER` points the tests at another launcher build.

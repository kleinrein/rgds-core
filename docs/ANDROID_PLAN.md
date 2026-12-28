# Android games: plan

Can RG DS OS run Android games as one more engine? Written 2026-12-21 for the RG DS Plus (four Cortex-A55 cores, Mali-G52, 1 GB RAM).

**Recommendation: a per-game native loader (route 1).** Load the game's own arm64 library in a small Linux program and answer the Android calls it makes. It needs no kernel change, no compositor and no Android in memory. The price is that every game needs its own small profile, so this is a way to run chosen games, not "Android support" for any APK.

**Changed goal, 2026-12-22:** the owner wants every APK to open. Route 1 cannot do that; only a real Android (route 3) comes close. Route 1 stays as the fast path for chosen games. See [Opening every APK](#opening-every-apk).

[Comparison](#comparison) · [Route 1](#route-1-per-game-loader) · [Route 2](#route-2-android-translation-layer) · [Route 3](#route-3-android-in-a-container) · [The proof](#the-proof) · [Vice City](#gta-vice-city) · [Next steps](#next-steps)

## Comparison

"Checked" is read from this repo, a built kernel configuration or the project's own files. "Estimate" is a judgement with nothing measured behind it.

| | 1. Per-game loader | 2. Android Translation Layer | 3. Waydroid / redroid |
| --- | --- | --- | --- |
| Kernel changes | None (checked) | None expected (estimate) | Binder, binderfs, netfilter and more (checked) |
| New system parts | One program | ART, libcore, GTK 4, WebKitGTK, a compositor | A full Android, LXC or a container runtime; a compositor for Waydroid |
| Size | 66 KB (checked, built for the handheld) | About 34 MiB of its own, 26 MiB GTK 4, 118 MiB WebKitGTK, plus their dependencies (checked, Alpine's installed sizes) | 912 + 148 MB zipped for Waydroid, 640-880 MB compressed for redroid 13-16 (checked) |
| Memory beside the game | A few MB (estimate) | 100-200 MB (estimate) | 500 MB or more (estimate) |
| GPU | The game's GLES calls go straight to Mesa | Same, through a GTK window | Mesa inside Android; its Panfrost build must suit our kernel |
| Both screens, touch | We own both windows and all input | One GTK window an app; the lower screen needs our own work | One Android display; the lower screen needs our own work |
| Licence | Ours. gmloader (GPL) and the Vita loaders (MIT) are references | GPL-3.0; ART and the bionic layer Apache-2.0 | Waydroid GPL-3.0, the images many licences |
| Games it could run | Native-code games someone writes a profile for: tens, not thousands (estimate) | A minority, simple or native-heavy games; each needs trying (estimate) | Most that fit in memory, in theory; few on 1 GB (estimate) |

No source I found gives a measured share of games for any route, so that row is judgement only.

## Route 1: per-game loader

The approach of the PS Vita GTA ports and of [gmloader-next](https://github.com/PortsMaster/gmloader-next), which already runs Android's GameMaker runtime on Linux handhelds.

- **Kernel and libraries:** nothing to add. SDL2, Mesa's GLES and zlib are in the image.
- **What has to be supplied:** an ELF loader, the parts of bionic that differ from glibc, a JNI environment with no Java behind it, EGL, input, assets and OpenSL ES. Audio through Java's AudioTrack, video players and stores are per-game work.
- **Screens and touch:** the game draws on the upper panel. The lower one can show a copy as a touch pad, as ports' [touch mode](PORTS.md#playing) does, or a companion page.
- **Cannot run:** games whose logic is in Java or Kotlin, and games with copy protection or an online check. Unity and Unreal are possible in principle but expect much more of Java.
- **32-bit games:** armeabi-v7a passes floats in integer registers, the 32-bit libraries on Linux do not, so every such call needs a wrapper, and the image has no 32-bit system of its own. Prefer arm64 builds.

## Route 2: Android Translation Layer

[ATL](https://gitlab.com/android_translation_layer/android_translation_layer) keeps Android's ART and replaces the Java framework with its own on GTK 4. It runs unmodified APKs, among them Angry Birds 3.2.0 and Worms 2 Armageddon in its own screenshots.

- Its README says a random app will probably miss something and that the usual work is adding stubs until it starts.
- GTK 4 needs Wayland or X11. RG DS OS has [no compositor](OS.md#display), so one would have to be added and started for each game.
- ART adds a Java heap, a compiler and compiled code on storage. `/data` is exFAT, which has neither symlinks nor Unix permissions.
- Worth another look if Java-based games become the goal. Its bionic layer is Apache-2.0 and can be read or borrowed for route 1.

## Route 3: Android in a container

The kernel built for RG DS OS (7.2.7, its generated `.config`) has:

| Needed for | State |
| --- | --- |
| Binder and binderfs | **Off** (`CONFIG_ANDROID_BINDER_IPC` is not set) |
| Container networking | **Off**: `CONFIG_NETFILTER` ([board trim](BOARD.md#kernel-config)); bridge and veth are modules |
| Android 13's network code | **Off**: `CONFIG_BPF_SYSCALL` |
| EROFS images | **Off** |
| memfd in place of ashmem, namespaces, memory cgroups, PSI, overlayfs, dma-buf heaps, 4 KiB pages | On |

- All of that could be switched on, but it grows the kernel that was trimmed for boot time.
- A slot holds [768 MiB](OS.md#card-layout) and an update package 512 MiB, so the images could only be downloaded to the data partition.
- Memory is the main risk on the Plus, but the first version of this plan was wrong to say it rules the route out. [Google's minimum](https://developer.android.com/guide/topics/androidgo) is 1 GB for Android 11 and 12 and 2 GB for 13. Waydroid's current images are Android 13. I found no measured idle figure for a container. User reports describe trouble above 1 GB: [slow on a 2 GB box](https://forum.armbian.com/topic/57654-what-hardware-will-comfortably-run-waydroid/), and [apps killed on a phone with about 2.9 GB](https://forums.puri.sm/t/waydroid-under-memory-pressure/30316).
- Starting it means booting Android. Tens of seconds is an estimate, not a measurement.

## Opening every APK

- **RG DS (3 GB):** it is sold with Android, and a tester's unit has stock Android on its eMMC, which RG DS OS [never writes](OS.md#card-layout). Starting without our card should therefore give a full Android already. A "Restart to Android" entry in the menu would need work in U-Boot and has not been tried.
- **RG DS Plus (1 GB):** listings describe it as Linux only, so Android has to come from us: an Android 11 or 12 container, tuned for low memory, with the launcher stopped while it runs.
- **Still missing for a container:** the kernel options above, a way to show Android's picture on our panels without a compositor, touch and pad input, sound, and where a 0.7-1 GB image lives.
- **Never everything:** apps that need Google Play services or its integrity check, a newer Android, or more memory than is left will fail in any of these.

### The Android shelf

The owner wants Android as a system in the library, with "Restart to Android" only as an extra. The first version is built, see
[In the menu](#in-the-menu-the-same-evening); this was the proposal:

- APKs go in `roms/android` and show with their own name and icon.
- Picking one installs it the first time, starts Android in the container and opens that app full screen. Android's own home screen stays hidden.
- The Home menu, sleep, volume and Return home work as in other systems. Return home stops Android on the Plus to free its memory; the RG DS may be able to keep it paused.
- Android is an optional download to the data partition, not part of the OS image.
- A game with a loader profile can use route 1 instead, without starting Android.

How it would fit together (a design; only the kernel options were checked, in our built `.config`):

| Part | Plan |
| --- | --- |
| Kernel | Add binder and binderfs, `BPF_SYSCALL` with cgroup BPF, and `NETFILTER` for networking. Namespaces, memcg, PSI, overlayfs, squashfs, memfd and dma-buf heaps are already on |
| Android | Android 11 or 12 system image, read-only, in its own namespaces, with a writable data folder on the card |
| Graphics | Mesa's Panfrost built for Android, with `gbm_gralloc`; the apps draw on the real GPU |
| Screens | First choice: Android's `drm_hwcomposer` drives the panels directly while the launcher has let go of them. Fallback: Waydroid's Wayland output into a minimal compositor such as `cage`. No source found shows the first choice working in a container |
| Input | Pass the touch panels and pad through as input devices, with a key layout file; the Home button stays with us |
| Sound | An audio HAL that writes to our ALSA device |
| Launcher | A small helper installs the APK (`pm install`), opens it (`am start`), notices when it closes, and pauses or stops the container |

### Memory test, 2026-12-25

redroid Android 12 (`12.0.0-latest`, arm64) in the build VM, 1024x768, `ro.config.low_ram=true`, no swap, picture drawn in software. Run, not estimated:

| State | Total | Not reclaimable (anon + kernel) |
| --- | --- | --- |
| Started, nothing trimmed | 684 MB, peak 795 | 516 MB |
| Phone, Bluetooth, clock, calendar and others off | 595 MB | 409 MB |
| Endless Tunnel running (its own share 57 MB) | 629 MB | 439 MB |

- `sys.boot_completed` after 6 s the first time and 5 s from a cold cache under an 800 MB limit. The Plus will be slower.
- Endless Tunnel held 30 fps, the display limit we set, with the limit lowered to 800, 700 (27.6 in one sample) and 600 MB. Nothing was killed. gles3jni drew correctly at 7 fps in software.
- So a game on the Plus would have very roughly 300-400 MB before zram. That is a calculation from an assumed 750-800 MB for Android; what the Plus really has left was not measured.
- Lower than the real thing: the VM's CPU has no 32-bit mode, so the 32-bit zygote and media services were removed. The Plus can run them, or we ship 64-bit only and lose old 32-bit APKs.
- Not tested: GPU, sound output, touch, networking, any handheld, any commercial game, Waydroid's own Android 13.

Repeat with `tools/android_container/`: `fetch.py` (729 MB; expects to sit beside a `layers/` folder), then in the VM as root `setup.sh DIR`, `only64.sh`, `boot.sh LIMIT NAME`, `watch.sh`, `game.sh`, `play.sh`, `stop.sh`. APKs must be signed. **`boot.sh` does not keep Android from changing the host's sysctls** (it cleared `kernel.modprobe` and set `vm.overcommit_memory`): save `sysctl -a` first and restore it afterwards. On the handheld this needs a real fix.

### Trial kernel, 2026-12-25

`os/buildroot/board/rgds/linux-android.fragment` holds the kernel options; no normal build reads it. Built in a copy of the 0.9.5 tree with `tools/android_container/` (`kprep.sh`, `kbuild.sh`, `kpack.sh`, `push.py`), it is on the owner's RG DS Plus in slot a. Slot b keeps 0.9.5.

- Size: 4.5 MB more on the card, 3 MB more in an update, with both kernels' modules in the trial image.
- On the Plus it starts, commits its trial and offers binder and BPF. Panels, touch, pad, sound cards and Wi-Fi are detected as before. Sleep, games and the original RG DS were not tried.
- About 767 MB is available on the Plus with the launcher running, so the VM's 800 MB limit was close to the truth.

## The proof

`tools/android_loader/` loads an APK's arm64 libraries and runs them. It is not in the image, the launcher or any build.

| File | Does |
| --- | --- |
| `apk.c`, `elf.c` | Reads the APK; maps libraries, relocations (also Android's packed and RELR forms), constructors |
| `bionic.c` | The C library calls that differ: locks, thread attributes, `__sF`, `sysconf`, the stack guard's place |
| `android.c` | NativeActivity, loopers, input, assets, EGL over SDL2, the second screen |
| `jni.c`, `opensl.c` | A JNI environment without Java; OpenSL ES buffer players mixed into SDL |
| `probe.cpp` | Our own test library: exceptions, threads, locks, assets, JNI |
| `build.sh`, `test.sh` | Build, and run everything in the arm64 Linux VM |

Two open-source sample apps by Google, unmodified, from [ATL's test APKs](https://gitlab.com/android_translation_layer/atl_test_apks):

| APK | SHA-256 | Shows |
| --- | --- | --- |
| `ndk_sample_endless_tunnel.apk` (0.7 MB) | `7a56fe9e…122d509a` | A whole small game: NativeActivity, its own EGL context, GLES 2, touch, OpenSL ES |
| `gles3jni.apk` (0.4 MB) | `666e8113…ac9a116a` | Java owning the surface and calling native code, as GTA's Android versions do; GLES 3 |

To repeat, with the NDK installed and the build VM already running:

```bash
ARGS="--two-screens --tap 100:512,384,6" SHOT=400 tools/android_loader/test.sh ndk_sample_endless_tunnel.apk gles3jni.apk
```

Logs, screenshots and recorded sound land in `build/android-loader/`.

`android-loader GAME.apk --audit` lists every import of a game as `shim`, `app`, `host`, `ABI` (differs from glibc, not written yet) or `MISSING`, without starting it.

### Results

Run on 2026-12-21 in the arm64 Ubuntu 24.04 VM on the owner's Mac, with Mesa 25.2.8's software renderer on a virtual screen:

| Test | Result |
| --- | --- |
| Endless Tunnel | Menu drawn, a scripted tap on Play starts the game, the tunnel and score are drawn. 900 frames, no GL error |
| Its sound | Silent until the tap, then the game's own effects through the OpenSL layer (15 buffers in one run, checked in the recorded output) |
| Two screens | A second window shows the same picture, pixel for pixel, in both apps |
| `gles3jni` | Drawn correctly for 900 frames, no GL error |
| Probe | 18 checks pass, with ordinary and with packed relocations |
| Handheld build | Compiles and links with RG DS OS's own toolchain, 66 KB stripped; its libraries are all in the image. Not run |

The probe earned its place: it showed that bionic aligns its locks to 4 bytes, not 8, which neither sample app touches. Endless Tunnel has 164 imports: 80 answered by the loader and 84 by the host's own libraries.

What this does not show:

- **Speed.** The VM ran 34-152 frames a second on a Mac's CPU in software; it says nothing about the Plus.
- **Memory of the loader alone.** Endless Tunnel's process took 97-119 MB, most of it the software renderer.
- **Real input.** Taps were scripted into the game's input queue. A real touch panel and the pad go through SDL first, and that part has not been tried.

Nothing has run on a handheld, on Panfrost or on a Cortex-A55.

### Known gaps

ELF thread-local storage (libraries built for Android 10 and later only), `setjmp`, `sigaction`, `getaddrinfo`, shared EGL contexts, more than one finger, triggers and the right stick, AAudio and AudioTrack. The loader refuses or names these instead of guessing. App code runs with the loader's own rights: there is no sandbox.

## GTA Vice City

**A good fit, better than any other route here.** Others already run the Android version this way:

- [glOSports-gtavc](https://github.com/nyakaspeter/glOSports-gtavc) (MIT) runs the 32-bit version 1.0.7 on a Linux handheld. Its author reports 55 fps in the menu and a steady 30 in the game with the limiter on, with saves working. I could not confirm that handheld's hardware, so this is not a prediction for the Plus.
- A web search described a Linux and SDL3 port (`7otalnoob/ADVC`) of the arm64 `libGame.so` from version 2.11.311, based on a Switch loader. The repository answered 404 on 2026-12-21, so I have not read it.

What that means here:

- Version 2.11.311 or another with `lib/arm64-v8a` avoids the 32-bit problem. The older 1.0.7 has only armeabi-v7a in the reports above.
- A profile is needed: pad calls, saves, button prompts, the touch layout, videos. glOSports-gtavc's list shows the kind and amount of work, a loader of about 140 KB of C source.
- Speed on the Plus is unknown. Native code avoids the PS2's emulation cost, which is why I expect it to do better than the 50% measured with ARMSX2, but nothing here measures it.
- The game must be the owner's own copy, and is never shipped or linked. A Switch port of the reverse-engineered PC version was once taken down by a copyright claim, so keep any profile free of game code and data.

## Next steps

1. With the owner's yes, run the two sample apps on the RG DS Plus: Panfrost, both panels, touch, sound, memory.
2. Ask whether the owner has the Android version of Vice City, and which version. Run `--audit` on their APK. That lists the missing calls before any work is promised.
3. If the list is short, write the Vice City profile and measure frame time on the Plus before building any launcher support.
4. Only then: a launcher entry with the shared game menu, and a user who can add their own APK.

## Sources

Kernel and image facts: `os/buildroot`, the generated kernel `.config`, [OS.md](OS.md), [BOARD.md](BOARD.md), [PORTS.md](PORTS.md). ATL: its [README](https://gitlab.com/android_translation_layer/android_translation_layer), [build notes](https://gitlab.com/android_translation_layer/android_translation_layer/-/blob/master/doc/Build.md) and [Alpine packages](https://pkgs.alpinelinux.org/packages?name=*translation*&branch=edge&arch=aarch64). Waydroid: [system](https://sourceforge.net/projects/waydroid/files/images/system/lineage/waydroid_arm64/) and [vendor](https://sourceforge.net/projects/waydroid/files/images/vendor/waydroid_arm64/) images. redroid: [documentation](https://github.com/remote-android/redroid-doc) and [image tags](https://hub.docker.com/r/redroid/redroid/tags).

## Android on the RG DS Plus, 2026-12-25

redroid Android 12 runs on the Plus on the trial kernel, first hidden (the screens came later the same
day, see below), and draws
with the real GPU: `Mesa, Mali-G52 r1 (Panfrost), OpenGL ES 3.1 Mesa 24.0.8`. The launcher kept running beside it.

| | Result |
|---|---|
| Download on the Plus over Wi-Fi | 729 MB in 117 s, SHA-256 checked |
| Making the disks and unpacking | 104 s + 92 s (a ready-packed image would skip both) |
| Start until `sys.boot_completed` | about 60 s, also the second time |
| Endless Tunnel, in its 3D tunnel, 1024x768 | 58.9 fps over 5.5 s (cap 60), longest frame 33 ms |
| gles3jni | draws correctly; 186 composed frames in a little over 3 s (Mac VM, software: 6.9 fps) |
| CPU with a game running | about a third of one core |
| Memory with a game running | 557-659 MB in all, plus 40-185 MB compressed in zram; 167-219 MB still available |
| Temperature | 55-58 C; 79 C while the lmkd fault below was looping |
| Host sysctls before and after | no difference |

Both are small Google samples. No commercial game, 32-bit app, sound, touch, buttons or network was tried; the 32-bit
zygote runs.

This first trial's scripts and its folder on the card are gone; it runs [from the menu](#in-the-menu-the-same-evening) now.

What it needed:

- **Fences.** Android mounts its own `/proc`, so a read-only bind does not protect the host. `runtime/android_files/container.py` attaches cgroup BPF
  programs instead: sysctl writes are refused except `kptr_restrict` and `mmap_rnd_*bits` (init reboots without those),
  and only harmless devices, binder and `renderD128` open. It tests both before starting Android.
- **Modules** loaded by the host, plus `dummy0`, and `nfnetlink_log`, which the trial kernel lacks: netd ends without it
  and takes zygote with it. `kmods.sh` builds it without a kernel build; it is in the fragment for the next kernel.
- **zram only for Android:** the host keeps swappiness 0; writing `120M swappiness=200` to the container's
  `memory.reclaim` compresses its idle memory.

Open faults:

- `lmkd` can fall into an endless `epoll_wait` error 22 loop when memory is tight (seen once, at a 650 MB limit); a
  restart of it helps. Cause not found.
- SystemUI crashed in a loop on the first start (null pointer inside ART). It is disabled in the trial, and there was no
  crash on the second start. Cause not found; if ART mishandles null pointers here, other apps could be hit too.
- 60 s to start is long. Not looked into yet.

### On the screens, the same evening

Android's picture runs on the Plus's panels without a copy: a steady 60.0 fps in the tunnel, longest frame 17-20 ms, with
the menu put aside by `session_hold.sh` and brought back afterwards.

- Android starts with `androidboot.use_redroid_stream=1`; `src/android/view.c` is the receiver.
- redroid's hwcomposer listens on `/ipc/hwcomposer.sock`. For each picture it sends 64 bytes of the gralloc handle, then
  the dma-buf, and waits for 3 bytes. The buffers are linear RGBA, 1024x768, and go straight on a plane.
- It needs three buffers (`ro.surface_flinger.max_frame_buffer_acquired_buffers=3`), so that the one still shown is
  never drawn into.
- In streaming mode redroid also starts its own `uinputd`, which ends without uinput and restarts zygote; `container.py`
  blanks its rc file.
- DSI-2 is the upper panel on RG DS OS, as in the rest of the system.

Touch: the view grabs the real touch screen and gives Android a virtual one (`RG DS touch`). The first version was
Flash's touch pad with a pointer. The owner found that wrong for Android games, which expect a finger where the picture
is. The second showed the same game on both screens, which was disturbing. Now the game is on the upper screen only, and
the lower one is a calm surface: a finger lands at the same place above, up to five fingers, with a mark above for the
first two. A faint picture of the game to aim by fades while playing and returns a second and a half after the last
touch. The pointer pad is behind the middle button; the others are Back and Close. `src/android/pad.h` has both.

What lies still is `src/android/screens.cpp`, drawn with RG DS Play's kit (`play/src/ui`), so theme, accent, background,
typeface and language follow Theme & display. While Android starts, the game's tile and name are above, as in the
library, and a card with the bar and the buttons below. The touch surface is dark in either mode and has the DS touch
screen's square tiles pressed into it (the owner liked the calm surface but wanted some texture). `preview.cpp` draws
them all to files on the Mac: `clang++ -std=c++20 -Isrc/android -Iplay/src -Isrc src/android/{screens,preview}.cpp
play/src/ui/{canvas,kit,look,words}.cpp -o preview && ./preview . DATA OUT_PREFIX`.

### In the menu, the same evening

`.apk` files in `/data/roms/android` are a system in the library, with Android's own home screen first on the shelf.
The shelf shows only on a kernel with binder. rgds-run starts them like a two-screen port, with `runtime/android.py`:

1. **Get:** the first start offers the download (729 MB; 4 GB on the card). It is unpacked while it downloads, resumes
   after a break and is checked by its SHA-256: under 3 minutes on the Plus over Wi-Fi. Nothing but two 32 KB disk heads,
   the view and the scripts is in the image.
2. **Start:** about 60 s; from the button to the game 78 s cold. `sys.boot_completed` comes before the user's storage is
   unlocked, and nothing opens until then, so it waits for `RUNNING_UNLOCKED`.
3. **Install and open:** the package name comes from the APK's manifest; `pm install`, then `am start` with the resolved
   activity. `monkey` never opened anything here.
4. **Close:** Menu or the cross. A process of its own waits for the game to end, however rgds-run ends it, closes the app
   and freezes Android. The next game then opens in seconds. After 5 minutes, or before any other game, Android stops:
   available memory went from 216 to 753 MB when a DS game started.

About 25 parts of Android that a console does not need are disabled (`NOT_NEEDED`), SystemUI among them.
The picture connection can drop while Android is busy just after a start; the view connects again, for up to 15 s.

Tried on the Plus with buttons in the real menu and a test profile: shelf, start, a tap below that pressed Play above,
Menu, back on the same game. 60.0 fps while running, with a hitch of about 0.2 s when a picture is saved or the game opens.

### Sound, 2026-12-26

Android still cannot open the sound card. redroid's own driver drops all sound; `src/android/hal.c` stands before it and
sends the sound to `/ipc/sound.sock`, where the view (`src/android/sound.c`) plays it on ALSA's default, the mix every
game uses. So the volume keys work, and headphones and Bluetooth follow the menu's choice; Android's own volume is set
to full. The driver is a 5 KB 32-bit file, as Android's sound service is 32-bit, and is kept built in
`runtime/android_files/` (`tools/android_container/hal.sh`, with zig).

The player takes 10 ms at a time and answers with how much is still ahead of it, which paces Android and tells it when a
sound is really heard. Tried on the Plus with a tone (`tools/android_container/tone.c`) beside a drawing game: 14 s
without a gap, the level that went in came out, 60 fps, volume keys, a change of output while it played, closing
while it played. An app that keeps 80 ms ready itself is heard 130-170 ms after it writes; apps that ask for short
buffers should be faster (not measured). The speaker is let go when Android has been silent for some seconds.

Not tried: real headphones and Bluetooth, a game's own music, sleep while it plays. The microphone gives silence.

### A faster start, buttons, parts, 2026-12-26

A cold start of Android took 78 s and took 27 s on the Plus before SystemUI came back (below); from the menu to Endless
Tunnel ready, 47 s with it. What held it:

- 30 s of waiting for a wallpaper that is never drawn (`config_checkWallpaperAtBoot`; WindowManager gives up after 30 s).
  `runtime/android_files/overlay.apk` (`tools/android_container/overlay.sh`) turns the check off. `cmd overlay fabricate`
  is too late: the system server has read its resources by then.
- The disk files were cached twice, as files on the card and again as Android's disks. With direct I/O on the loop devices
  a start reads about 650 MB instead of 1200-1350.
- Some 25 phone apps have no use here: `container.py` hides them (`HIDDEN`), in the layer in memory only. SystemUI has to
  stay: without it nothing draws between the home screen and a game, the input side keeps an old list in which the
  game's window is hidden, and a game that waits for focus before it draws (Endless Tunnel) never starts.

Tried without gain: a higher memory limit during the start, and reading the largest files early.

Buttons: Android gets an Xbox 360 pad of our own (`src/android/buttons.h`), as its key table has no entry for the
handheld's D-pad and few games read its right stick. A is where the handheld says A. For games that only take touches, the
pad key on the lower panel gives each button, the D-pad and the sticks a place in the picture; kept for each game in
`userdata/android-buttons/`. Seen with getevent on the Plus: D-pad, A, R2, Start, and A given a place.

Apps in parts (`runtime/android_apk.py`): .apks, .xapk and .apkm are installed without the parts for other processors, and
.obb data goes where the game looks for it, from the archive or from beside the .apk. Each app's own icon becomes its
cover (at the next start of the handheld). Seen on the Plus with an .xapk made from Endless Tunnel: both parts installed,
the .obb in its place, the game running. No commercial split app has been tried.

Start, later on 2026-12-26, tested on the Mac only and not yet measured on a handheld: one shell inside Android waits for
the start instead of several programs every half second; finding and opening an app is one command; `svc`, a whole Java
program, became a setting made once; modules already loaded are skipped. An unsuitable or broken APK is refused before
Android starts. With more than 1 GB of memory a closed game keeps Android for 30 minutes instead of 5.

RG DS: `rgds-android-view-480`, touch on the upper screen too, more memory for Android. Built and tested on the Mac's VM,
not on an RG DS (its kernel needs `linux-android.fragment`).

Sleep: Android has a cgroup of its own, so the runner's pause did not reach it. `PortSession::freeze` now freezes both.
Tested on the Plus with a stand-in for the suspend itself (6 s): frozen, then on at 56 fps. Not yet with the real lid.

The Plus stopped answering once (pings only, some 15 minutes): out of memory. A test had started a 3DS game outside the
menu while Android was still kept, frozen, after its game. The menu stops Android first; the keeper now also lets go of it
when less than 160 MB is available.

To try it on the trial kernel: `tools/android_container/menu_trial.sh on` on the handheld puts the new menu over the
installed one until a restart; `menu_test.sh` and `launch_trial.sh` run it with a test profile. Wait until the menu is
back before borrowing the panels again: a second `session_hold.sh on` too soon saves its own waiting script as the
session, and the menu does not return.

### Into a release

The owner decided on 2026-12-27 that Android goes into 0.9.4.3. `rgds_os_defconfig` now names `linux-android.fragment`
(last, as it takes back what `linux-board.fragment` leaves out) and `BR2_PACKAGE_RGDS_ANDROID`, which builds both views
(`os/buildroot/package/rgds-android`; compiled with the package's own commands, not yet in an image). The next build needs
`--reconfigure`. It adds about 3 MB to an update. That kernel has `nfnetlink_log` itself; the spare modules in
`/data/android/kmods` are only for the trial kernel.

On the RG DS (2026-12-27, 640x480 panels, touch on both): the download and unpacking take about 5 minutes, the first
start 57 s. Upper touch arrives unscaled, lower touch scaled to the game, buttons and sound work, reopening a kept Android
takes about 4 s. The power button in a game froze Android and woke it again, with a stand-in for the real suspend.

**`CONFIG_CROSS_MEMORY_ATTACH` must be on.** Without it `process_vm_readv` is ENOSYS, ART cannot turn a null pointer into
a Java exception, and any app that relies on that dies natively. SystemUI did so in a loop, also behind a game: about half
a core and hitches of 0.4-0.5 s. With it on the RG DS wrote no new tombstone in two cold starts and two reopenings
(judge by date: Android keeps 50 and overwrites them), and Endless Tunnel went from
52-54 fps with hitches to a steady 60 fps, longest frame 17-21 ms after the first five seconds. The Plus still runs the
kernel without it. The menu-to-game time from cold went from 54 s to 39 s, together with
`debug.sf.nobootanimation=1` and hidden system bars.

`kmods/` holds modules for the first trial kernel only. `container.py` asks `modprobe` first, because a kernel of its own
refuses them ("exports duplicate symbol").

Network (2026-12-27, the Plus): works, and Android's own check calls it validated. `android_files/network.py` runs a veth
cable to a wired `eth0`, whose settings redroid's `ipconfigstore` reads at start, and writes the NAT and filter tables itself
(the image has no iptables). Android's name server is the handheld's end of the cable, which hands questions to whatever
server the handheld uses at the moment. Nothing in Android reaches the handheld itself. The keeper follows the handheld to
another network, and turns forwarding on again when a sleep reloaded the Wi-Fi driver. Android may write `net/` sysctls,
which in its own namespace are its own; without them its IpClient gives up. IPv4 only.

Not tried: the real lid, a commercial game or split app, Android's sticks in a real game.

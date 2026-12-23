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

The owner wants Android as a system in the library, with "Restart to Android" only as an extra. Proposed, nothing built:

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

First test: start such an image in the VM with 1 GB of memory and measure what is left for a game.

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

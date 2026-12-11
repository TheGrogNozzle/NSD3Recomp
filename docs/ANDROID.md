# Android

**Status: beta** (since v0.4.8; testers report in
[#41](https://github.com/loremipsum1077/NSD3Recomp/issues/41)). The game builds for Android
(x86-64 for the Android Studio emulator, ARM64 for phones and tablets) and runs from a Switch
copy only. No release holds an APK: the Windows release builds a personal one from your copy.
See [What has been checked](#what-has-been-checked).

Android runs the same program as Linux, built with the Android NDK into one shared library,
`libmain.so`, inside a small app: SDL's Java activity (`android/`) loads SDL and the game and
calls the game's `SDL_main`. It draws with the Vulkan renderer (`src/gfx/vulkan/`) and needs
Vulkan 1.3.

As everywhere, the game's files come from your own copy and nothing from the game goes into
git. The APK holds code made from your own dump (`tools/extract_data.py`): keep it to yourself.

## From the Windows release (beta)

The release's setup can put the game on an Android phone or tablet connected to the PC with
USB. It is a **beta**: it needs players to test it on their devices, and its option may change.
It only uses your own Switch copy (the folder with `exefs/` and `romfs/`, or a `.nup` of it).

1. On the device, turn on Developer options (Settings > About > tap Build number seven
   times), then USB debugging in them. Connect it to the PC and allow the PC when it asks.
2. From a command prompt in the release's folder:

   ```
   NSD3Recomp.exe --android --game=<your extracted Switch game, or its .nup>
   ```

It first does the usual setup for the PC (skipped when done), then:

- downloads the Android tools into `recompdata\android\tools` (about 4 GB: a Java runtime
  from Eclipse Temurin, Google's Android SDK command-line tools, and with them the NDK, CMake,
  the platform and the build tools). They are not in the release, which does not grow for
  players who don't use this. Google's licence for the SDK is shown first: type `y` to
  accept it, or pass `--accept-android-licence` once you have read it. Without it nothing
  is downloaded from Google;
- builds the game for the device's processor (ARM64 on phones and tablets, x86-64 in the
  emulator) and makes the APK, `recompdata\android\NSD3Recomp.apk`, signed with a key made on
  your PC (`recompdata\android\key.jks`; keep it: a newer build signed with it installs over
  the app and keeps the save);
- installs it, and copies your copy's RomFS (about 17 GB) and the translated shaders onto
  the device, then a `d3.cfg` with only comments. Run again, it copies only what changed.

The shaders are all there from the start: the PC setup translates every shader program in
your copy's shader files (1,315 in 2.7.7; `tools/switch_shaders.py`), not only the ones a
first run of the game meets. Should the game still meet one the PC has not translated, the
device records it, and the next `--android` run brings it back, translates it and copies it.

The APK holds code made from your own copy: keep it to yourself, don't share it. With several
devices connected, choose one with `--android-device=<serial>` (`adb devices` lists them).
The step runs `tools/android_setup.py` (through `tools/release.py --android`); on Linux and
macOS, build by hand as below for now.

If the app starts without its files (or shaders), it says what is missing and closes.

## What you need

To build by hand, on the PC that builds (Windows, Linux or macOS):

- Everything [BUILDING.md](BUILDING.md) lists for the Switch route: the decomp checkout with
  its generated bindings, your Switch dump (`exefs/main` is read at build time), Python 3.
- The Android SDK with `platform-tools`, `platforms;android-35`, `build-tools;35.0.0`,
  `ndk;28.2.13676358` (r28 or newer) and `cmake;3.31.6` (or any CMake 3.24+ and Ninja). Android
  Studio installs them, or `sdkmanager` from the command-line tools.
- Gradle 9.1 or newer and a JDK 17 or newer, to make the APK (Android Studio has both).
- Translated shaders for the Switch data, made on the PC: `python tools/switch_shaders.py
  --romfs <dump>/romfs --cache <cache>` writes every shader program in your copy to the cache,
  then `python tools/shader_translate.py --cache <cache> --glsl` translates them
  ([SHADERS.md](SHADERS.md)). Android only reads them: it cannot run the translator, and a
  draw whose shader is missing is skipped.

## Building

Set `ANDROID_NDK_HOME` to the NDK's folder, then, with the same options as a desktop build
(`D3_DECOMP_DIR`, `D3_GAME_DIR` for your dump, and so on):

```sh
cmake --preset android-x64 -DD3_DECOMP_DIR=/path/to/NSDiablo3Decomp -DD3_GAME_DIR=/path/to/switch-dump
cmake --build build/android-x64
cd android
gradle assembleDebug
```

`android-arm64` builds for phones in `build/android-arm64`; to put both in one APK, pass
`-Pd3.nativeBuilds=../build/android-x64,../build/android-arm64` to Gradle. The APK is
`android/app/build/outputs/apk/debug/app-debug.apk`.

The CMake build downloads SDL2's source (2.30.12) and bcdec (a BC texture decoder, see
below), each checked against its SHA-256; the Gradle project takes SDL's Java files from that
same SDL download. The release's Android step makes the same APK without Gradle, with the
SDK's own tools (`javac`, `d8`, `aapt2`, `zipalign`, `apksigner`).

## Putting the game on the device

The app reads everything from its external files folder,
`/sdcard/Android/data/com.nsd3recomp.game/files/`, which needs no permission and which
`adb` can write (start the app once so that Android makes the folder):

| Folder or file  | What                                                          |
| --------------- | ------------------------------------------------------------- |
| `game/romfs/`   | your Switch copy's RomFS (`exefs/` is not needed on the device) |
| `shaders/`      | the translated shaders (the cache from the PC)                  |
| `save/`         | the save, the settings (`mods.txt`) and the log, `d3.log`       |
| `d3.cfg`        | settings, one `KEY=VALUE` per line                              |

```sh
adb install -r android/app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n com.nsd3recomp.game/.D3Activity
adb shell am force-stop com.nsd3recomp.game
adb push /path/to/switch-dump/romfs /sdcard/Android/data/com.nsd3recomp.game/files/game/
adb push <cache>/. /sdcard/Android/data/com.nsd3recomp.game/files/shaders/
```

Uninstalling the app deletes that folder, the save with it.

### d3.cfg

An app has no environment of its own, so the `D3_*` settings that desktop players put in the
environment go into `d3.cfg`, one per line (`#` starts a comment); other names are ignored.
`D3_GAME_DIR`, `D3_SAVE_DIR` and `D3_SHADER_CACHE` move the folders above. The app's Java side
(`D3Activity`) puts them, and the rest of `d3.cfg`, in the environment before the game's library
loads, because the game reads `mods.txt` (the Season setting among others) while it loads. For example:

```
D3_FPS=1
D3_VULKAN_STATS=1
```

`SDL_GAMECONTROLLERCONFIG` is the one other name it takes: a corrected SDL mapping line for a
controller whose buttons come out wrong. The log's `controller: player 1 has ... mapping ...` line
shows the mapping SDL uses, and `D3_INPUT_TRACE=1` logs each button and axis the controller sends
(`input: joystick 0 button 7 down`), so the line can be fixed by hand.

### The log

Everything the game prints goes to logcat, tag `NSD3Recomp`, and to `save/d3.log`:

```sh
adb logcat -s NSD3Recomp
```

Every 30 s, and whenever either changes, the log notes memory and heat:
`android: memory: game 2900 MB, phone 4100 MB free of 11500 MB; heat light; low-memory warning none`.
A phone short of memory, or too hot, slows the game down long before Android closes it.

A crash is reported by Android itself (`adb logcat`, tag `DEBUG`), with `libmain.so`'s
function names.

## Differences from the desktop builds

- **BC textures.** The game's textures are BC1-BC7, which desktop GPUs read directly and most
  phone GPUs (Mali, Adreno, PowerVR) do not. Where the GPU lacks them
  (`textureCompressionBC`), each is decoded to plain RGBA on the CPU as it is uploaded, with
  [bcdec](https://github.com/iOrange/bcdec). That takes more memory and time than on a
  desktop GPU: a phone ran at over 5 GB (#41). On a phone that runs out of memory,
  `D3_VULKAN_TEXTURE_HALF=1` in `d3.cfg` keeps decoded textures 512 texels or larger that have
  mipmaps from their second level. That saved about 8% in a test (most of the memory is in large
  textures without mipmaps) and makes heroes a little softer up close.
  `D3_VULKAN_DECODE_BC=1` decodes on any GPU, to test it; `-DD3_BC_DECODE=ON` builds the decoder
  into a desktop build too.
- **Restarting.** Settings that apply at the next start end the game instead of restarting
  it; start it again from the launcher.
- **Shaders** are only read (above).
- **On-screen controls.** Without a controller the game draws a virtual Switch pad over the
  picture, with a layout editor behind the gear in the bottom-left corner; the layout is saved
  in `save/touch_layout.cfg`. The controls and the editor are shared with iOS
  (`src/host/touch.cpp`; [IOS.md](IOS.md#on-screen-controls) describes them). Here the Vulkan
  renderer draws them with a small pipeline of its own (`src/gfx/vulkan/touch/`, compiled to
  SPIR-V by `tools/touch_shaders.py`). `D3_TOUCH=0` in `d3.cfg` turns them off.
- **Controllers with several modes.** Some pads (for example LiteEMF-based ones) have an
  "Android HID" mode in which Android sees them as two devices, sticks on one and triggers on the
  other, so R2 never reaches the player (#41). Switch such a pad to its Xbox mode. The log's
  `controller: player N has ... mapping ...` lines show how each device is read.
- **LAN play over a VPN** (Tailscale and the like, which carry no broadcasts): type the other
  players' addresses in **Options > Network Settings > LAN addresses**
  ([LAN-COOP.md](LAN-COOP.md#when-a-game-is-not-listed)), or put `D3_LDN_PEERS=...` in `d3.cfg`.

## The emulator

The Android Studio emulator runs the x86-64 build at the PC's speed and passes Vulkan through
to the PC's GPU (gfxstream). Use a Google APIs x86-64 system image of Android 14 (API 34) or
newer for Vulkan 1.3, give the virtual device plenty of memory (8 GB) and storage (the RomFS is
about 16 GB), and start it with the host GPU:

```sh
avdmanager create avd -n d3 -k "system-images;android-35;google_apis;x86_64" -d pixel_tablet
# in ~/.android/avd/d3.avd/config.ini: hw.ramSize=8192, disk.dataPartition.size=64G,
# hw.gpu.enabled=yes, hw.gpu.mode=host, hw.keyboard=yes
emulator -avd d3 -gpu host -memory 8192 -feature Vulkan
```

On Windows the emulator needs the Windows Hypervisor Platform. The PC's keyboard is player
one's controller as on the desktop (WASD, space, escape...).

To drive the game from the PC, put `D3_INPUT_FILE=/sdcard/Android/data/com.nsd3recomp.game/files/input.txt`
in `d3.cfg` and append button names (`adb shell "echo A >> .../input.txt"`); `adb shell input
keyevent` taps are too short for the game to see.

## What has been checked

In the Android Studio emulator (Android 15, Google APIs x86-64, host GPU through gfxstream
on an NVIDIA RTX card, which reports Vulkan 1.3 with BC textures), with a Switch 2.7.7 copy
and the shader cache from the Windows build: the game starts in about 30 seconds, plays the
intro video with sound, draws the title screen and takes input through the gamma screen to
hero creation. The ARM64 build compiles and links but has not been run on a device yet, and
the CPU BC decoding has not been exercised on a GPU without BC.

The release's Android step was run from a checkout (`tools/release.py --android`) on Windows
against that emulator, from an empty data folder and with the app uninstalled: it showed
Google's licence and stopped without `--accept-android-licence`, then downloaded the tools,
built for x86-64, made and installed the APK, copied the RomFS (16 GB, about 9 minutes) and
the shaders, and the game started into its intro. Run again, it rebuilt nothing, copied
nothing and the app kept its files. Started without the files, the app shows what is
missing. `NSD3Recomp.exe --android` itself (the release's launcher) and a real phone over USB
have not been tried yet.

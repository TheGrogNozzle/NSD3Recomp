# iOS and iPadOS

**Status: bring-up.** The game builds for the iOS Simulator on an Apple silicon Mac and runs
there from a Switch 2.7.7 copy: it plays the intro video and reaches the game's licence
screen (see [What has been checked](#what-has-been-checked)). The build for
iPhone and iPad (`ios-arm64`) compiles and links, but has not been signed or run on a device yet.

As everywhere, the game's files come from your own copy and nothing from the game goes into
git. `D3.app` holds code made from your own dump (`tools/extract_data.py`): keep it to yourself.

## How it fits together

- **Renderer:** the same native Metal renderer as macOS (`src/gfx/metal/nvn_metal.mm`), built
  with UIKit instead of AppKit. iOS has no vsync switch (the display always paces presenting).
  MetalFX is not in the Simulator's SDK, so there the "upscale" filter falls back to a plain
  stretch.
- **BC textures:** the Simulator's Metal claims BC formats but rejects BC textures, so there
  every BC texture is decoded on the CPU as it is uploaded, with
  [bcdec](https://github.com/iOrange/bcdec) (as Android does where the GPU lacks them).
  Real iPhones and iPads with iOS 16.4+ that report `supportsBCTextureCompression` use the
  BC textures directly; `D3_METAL_DECODE_BC=1` forces decoding to test it.
- **Shaders:** translated on the Mac (`tools/switch_shaders.py` + `tools/shader_translate.py`)
  into `.metal` files and copied into the app. The app compiles them with Metal at start-up but
  never runs the translator; a draw whose shader is missing is skipped.
- **Window and input:** SDL2 2.30.12, built from source as a static library with SDL2main
  (`CMakeLists.txt`). Apps built with the iOS 27 SDK must use the UIScene life cycle or UIKit
  stops them at launch, and SDL2 predates it: the Info.plist declares one scene whose delegate
  (`D3SceneDelegate`, `src/host/ios.mm`) takes it, and SDL's window is moved into that scene
  when the game opens it. Controllers through SDL's GameController support (MFi, Xbox,
  PlayStation, Switch pads paired with the device).
- **The C++ library.** The game defines the global `operator new`/`delete` on its own heap, as
  on the Switch, so it must not share the system's C++ library (`libc++.dylib`): memory would be
  allocated on one side and freed on the other. The desktop builds link a private static libc++
  from Homebrew's LLVM, which has none for iOS. So `tools/ios_setup.py` builds `libc++.a` and
  `libc++abi.a` from LLVM 23.1.5's source (the same version as Homebrew's headers) with Xcode's
  clang and the iOS SDK, one for the Simulator (`build/ios-deps/libcxx-iossim`) and one for
  devices (`build/ios-deps/libcxx-ios`). The game is compiled against those headers and links
  them statically; it exports only `main`, so no system framework binds to its C++ symbols, and
  the binary does not load `libc++.dylib` at all. Apple's own unwinder (libSystem) is used.
- **Files:** the app has no environment or command line, so as on Android its `Documents`
  folder holds everything (`src/host/ios.mm`):

  | In Documents   | What                                                        |
  | -------------- | ----------------------------------------------------------- |
  | `game/romfs/`  | your Switch copy's RomFS (`exefs/` is not needed)           |
  | `shaders/`     | the translated shaders (`<hash>.metal`)                     |
  | `save/`        | the save, the settings (`mods.txt`) and the log, `d3.log`   |
  | `d3.cfg`       | `D3_*` settings, one `KEY=VALUE` per line (`#` comments)    |

  `UIFileSharingEnabled` and `LSSupportsOpeningDocumentsInPlace` are on, so the Files app and
  Finder (device connected) can reach the folder. If the game's files or the shaders are
  missing, the app says so and closes.
- **Restarting:** settings that apply at the next start end the game instead of restarting it
  (an app cannot replace its own process); start it again from the home screen.
- **Log:** everything the game prints goes to `save/d3.log` and to the process's standard
  error (`xcrun simctl launch --console-pty`, Xcode's console).

## What you need

- A Mac with Apple silicon, Xcode (with the iOS SDK and a Simulator runtime), CMake 3.24+,
  Ninja and Python 3.
- Everything [BUILDING.md](BUILDING.md) lists for the Switch route: the decomp checkout with
  its generated bindings and your Switch dump (`exefs/main` is read at build time).

## Building and running in the Simulator

One command does it all (the first run downloads LLVM's source, about 170 MB, checked against
its SHA-256, and builds libc++, a few minutes):

```sh
python3 tools/ios_setup.py --game /path/to/switch-dump --decomp /path/to/NSDiablo3Decomp --launch
```

It builds libc++ for the Simulator, translates the shaders into `cache/shaders-2.7.7` (the
desktop build's cache; `--shaders` picks another), builds `build/ios-sim/D3.app`, boots a
Simulator (`--simulator "iPhone 18 Pro"` names one), installs the app, and in its Documents
folder links `game/romfs` to your copy's RomFS (the Simulator runs on the Mac, so the 17 GB
need not be copied; `--copy-romfs` copies it), copies the shaders and writes a `d3.cfg`.
Run again, it rebuilds only what changed. Shaders the game met and could not draw (`<hash>.code`
left in `shaders/`) are brought back, translated and copied again.

By hand:

```sh
python3 tools/ios_setup.py --libcxx-only
cmake --preset ios-sim -DD3_DECOMP_DIR=/path/to/NSDiablo3Decomp -DD3_GAME_DIR=/path/to/switch-dump
cmake --build build/ios-sim
xcrun simctl install booted build/ios-sim/D3.app
xcrun simctl get_app_container booted com.nsd3recomp.game data   # then fill Documents/ as above
xcrun simctl launch --console-pty booted com.nsd3recomp.game
xcrun simctl io booted screenshot shot.png
```

The Simulator passes a controller connected to the Mac through to the app. To drive the game
from a shell instead, put `D3_INPUT_FILE=<Documents path>/input.txt` in `d3.cfg` and append
button names to that file (`echo A >> .../input.txt`; names as in `src/host/window.cpp`).

## Devices (not done yet)

`--device` (or `cmake --preset ios-arm64`) builds libc++ and the app for iPhone and iPad, but
nothing signs or installs it yet. Still to do:

- Signing: a development team and provisioning profile (Xcode's automatic signing on an
  Xcode project generated with `-G Xcode`, or `codesign` with your own profile), then
  `xcrun devicectl device install app`.
- **Memory:** the game reserves large heaps as on the Switch. Device builds will need the
  *Increased Memory Limit* (`com.apple.developer.kernel.increased-memory-limit`) and probably
  *Extended Virtual Addressing* (`com.apple.developer.kernel.extended-virtual-addressing`)
  entitlements, enabled on the App ID.
- Copying the RomFS (about 17 GB) and the shaders into the app's Documents folder: Finder's
  file sharing, the Files app, or `xcrun devicectl device copy to --domain-type appDataContainer`.
- Touch controls: none yet; a controller is needed (`GCSupportedGameControllers` declares an
  extended gamepad). SDL turns touches into mouse events for the mouse mod.
- The MetalFX path and BC textures on a real GPU, and performance and heat on a phone.

## What has been checked

On an Apple silicon Mac with Xcode 27.2, the iOS 27.2 Simulator ("iPhone 18 Pro"), a Switch
2.7.7 copy and shaders translated by `tools/ios_setup.py` (1,315 of 1,315): the app starts,
compiles the shaders in about 16 seconds, plays the intro video landscape (drawn at 1600x900,
scaled to the full screen), and with `D3_INPUT_FILE` presses skips it to the game's licence
screen, drawn correctly with its textures (decoded from BC on the CPU) and fonts. Hero creation has not been reached yet in the Simulator.
Sound has not been checked. The device build (`ios-arm64`, with its own libc++ from
`tools/ios_setup.py --device`) compiles and links into an unsigned `build/ios-arm64/D3.app`.

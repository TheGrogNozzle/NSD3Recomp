# iOS and iPadOS

**Status: beta, sideload only** (since v0.4.9; testers report in
[#44](https://github.com/loremipsum1077/NSD3Recomp/issues/44)). It will never be on the App
Store, and no release holds an app: you build it on your own Mac from your own Switch 2.7.7
copy, sign it with your own Apple ID and install it. It runs in the iOS Simulator and on an
iPhone 18 Pro (see [What has been checked](#what-has-been-checked)); other iPhones and iPads
need players to try them.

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
  into `.metal` files and copied into the app. The app never runs the translator; a draw whose
  shader is missing is skipped. Compiling all ~1,300 from source took 50 s at every start on an
  iPhone, so `tools/ios_setup.py` also compiles each into a `<hash>.metallib` on the Mac, which
  the app loads instead (this needs Xcode's Metal Toolchain: `xcodebuild -downloadComponent
  MetalToolchain`; without it, or for one that did not compile, the app compiles the source).
  Either way the app prepares them on all cores as the renderer starts, not one at a time as
  the game asks for them (`D3_SHADER_PREPARE=0` turns that off).
- **Window and input:** SDL2 2.30.12, built from source as a static library with SDL2main
  (`CMakeLists.txt`). Apps built with the iOS 27 SDK must use the UIScene life cycle or UIKit
  stops them at launch, and SDL2 predates it: the Info.plist declares one scene whose delegate
  (`D3SceneDelegate`, `src/host/ios.mm`) takes it, and SDL's window is moved into that scene
  when the game opens it. Controllers through SDL's GameController support (MFi, Xbox,
  PlayStation, Switch pads paired with the device), or the [on-screen controls](#on-screen-controls).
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
- **Restarting:** an app cannot start itself again, so on iOS (and Android) the Options
  menu's Mods pages end with **Save and close** instead of "Restart now": it saves, closes the
  game, and the settings marked * (the season, for one) apply when you open it again from the
  home screen. The settings live in `save/mods.txt`. The folders are set before anything
  else runs, since the game asks for the save folder while it is still loading: before that,
  `mods.txt` was written to a folder the device does not have and those settings were lost.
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

Xcode 27 shows Simulators in its DeviceHub app (Xcode's own Applications folder) instead of
the old Simulator app; `tools/ios_setup.py` opens it. Click into the device's screen to type
to the game. The Simulator passes a controller connected to the Mac through to the app. To drive the game
from a shell instead, put `D3_INPUT_FILE=<Documents path>/input.txt` in `d3.cfg` and append
button names to that file (`echo A >> .../input.txt`; names as in `src/host/window.cpp`).

## On your iPhone or iPad

What you need once: Xcode signed in with your Apple ID (Xcode > Settings > Accounts; a free
Personal Team works), the device connected with USB (or on the same network, paired) and
trusted, and Developer Mode on (Settings > Privacy & Security > Developer Mode).

```sh
python3 tools/ios_setup.py --device --game /path/to/switch-dump --decomp /path/to/NSDiablo3Decomp --install
```

It builds libc++ for devices and `build/ios-arm64/D3.app` (with Ninja, like the Simulator
build), then signs it for your team:

- **Signing.** Xcode's automatic signing makes the development provisioning profile. It cannot
  sign an app it did not build, so the script builds a stand-in app with the game's bundle ID
  and entitlements (`cmake/ios/signing/`) with `xcodebuild -allowProvisioningUpdates`. That
  registers the bundle ID (`com.nsd3recomp.game`) and the connected device on your team and
  makes the profile. The stand-in's profile and entitlements then sign `D3.app` (`codesign`).
  `--team` picks the team when Xcode has more than one.
- **Memory.** The game reserves large heaps as on the Switch, so the app asks for the
  *Increased Memory Limit* entitlement. If your team cannot have it (Xcode's signing step then
  fails, naming it), run again with `--no-increased-memory`. *Extended Virtual Addressing* is
  only for paid teams and is off.
- **Installing** (`--install`): `xcrun devicectl` installs the app, then copies into its
  Documents folder a `d3.cfg`, the translated shaders and the RomFS (about 17 GB, a while over
  USB; run again, it skips files already there). `--phone` names the device when several are
  connected. The first time, iOS may ask you to trust the developer: Settings > General >
  VPN & Device Management.

Without `--install` it stops once the app is signed. `--no-sign` builds without signing.

A free Personal Team's profile lasts 7 days: after that the app does not open until you run the
command again (with `--no-build` to skip the build), which renews the profile and reinstalls
the app. The app's files and save stay.

Still to do:

- Checking the BC textures and MetalFX on a real GPU, sound, and performance and heat.

## On-screen controls

Without a controller the game draws a virtual Switch pad over the picture (`src/host/touch.cpp`,
drawn by the Metal renderer after the frame, with labels set in the system font). The layout
stays where it is put (it does not follow your thumb), and you can [change it](#changing-the-layout). By default, on a phone the 16:9 picture leaves a black bar each side, and the controls keep to
those bars and the corners. They stay clear of the Dynamic Island and of the game's HUD
(health orb, potion and skills bottom left, minimap bottom right):

- **Left stick** on the left, at mid-height. It moves by how far your thumb is from its
  centre while the thumb stays down. **Right stick** (the evade roll) in the bottom-right
  corner. A double tap on a stick holds its click.
- **A B X Y** in a diamond on the right, as on the Switch (A on the right, a little larger).
- **ZL** above **L** in the left bar, **ZR** above **R** in the right bar.
- One row of small buttons along the bottom middle: **-**, the d-pad's four directions, **+**.
- Touches anywhere else do nothing.

A tap on a d-pad button is one short press, however long the finger stays on the glass up
to about 0.7 s; held longer, it presses again and stays down, so the game's menus scroll.
(The menus repeat a held direction after about a fifth of a second, so a plain tap often
moved two places.) The home indicator hides, but the system's edge gestures are not deferred:
deferring them made iOS hold back the lift of a finger near the bottom edge, where the d-pad
is, by up to a second, and a tap stepped twice. Every button stays down at least 80 ms, so a quick tap is not missed.

### Changing the layout

The faint gear in the bottom-left corner opens the layout editor. While it is open the game
gets no input from the touch controls, and the controls are drawn more strongly.

- **Move:** drag any control anywhere. Controls that belong together move as one: the row of
  -, d-pad and + buttons, the A/B/X/Y diamond, ZL with L, and ZR with R. To move just one of
  them, hold it still for half a second until only it lights up, then drag.
- **Lining up:** a dragged control snaps to the centre line of any other control, and to the
  middle of the screen, while it is within about 2 per cent of the screen. A blue guide line
  shows what it snapped to. Nothing moves until the finger has travelled a little, so a tap
  never nudges a control. Controls are kept clear of the gear.
- **Resize:** tap a control to select it (it lights up), then use **-** and **+**, or hold it
  with one finger and pinch with a second. A selected group grows or shrinks together, its
  spacing too.
- **Opacity:** the half-filled circle steps through 30, 45, 60, 80 and 100 per cent.
- **Stick feel:** select a stick (with none selected these change the left stick), then
  **Sens** steps its sensitivity 1 to 5 and **Dead** its dead zone 1 to 4. Sensitivity 1 and 2
  need the thumb at the rim for a full tilt and are finer near the centre; 4 and 5 reach full
  tilt with the thumb 80 and 60 per cent of the way out. The dead zones are 4, 8, 12 and 20
  per cent of the stick's radius. 3 and 3 are the default.
- **Undo** takes back the last change (a move, a resize, Reset, or a Sens, Dead or opacity
  step), as far back as when the editor was opened.
- **Reset** puts every control back where it started. **Done** saves and locks the layout.

The editor's buttons sit in a strip along the top, between the shoulder buttons. If a control
is moved under the strip, it moves to the middle or the bottom, wherever it covers least.

The layout is saved in `save/touch_layout.cfg`, as fractions of the screen, so it fits any
device. It stays through restarts and reinstalls. Delete the file to go back to the
default layout.

A controller's sticks have their own settings in the Options menu, under Mods: Gameplay:
**Stick dead zone** (off, 5 to 30 per cent of full tilt, the rest stretched to fill) and
**Stick sensitivity** (the tilt multiplied, 0.5 to 2). They apply at once, on every system.

They hide once a controller is used (a button or a stick moved: some devices, the Simulator
included, report a controller that is not there). They come back on a touch or when the
controller goes away. `D3_TOUCH=0` in `d3.cfg` turns them off; `D3_TOUCH_ALPHA` (0 to 1,
default 0.6) sets how opaque they are until the editor saves its own. Touches do not move the mouse. The input code is shared
with Android, whose Vulkan renderer draws the same overlay (docs/ANDROID.md).

## What has been checked

On an Apple silicon Mac with Xcode 27.2, the iOS 27.2 Simulator ("iPhone 18 Pro"), a Switch
2.7.7 copy and shaders translated by `tools/ios_setup.py` (1,315 of 1,315): the app starts,
compiles the shaders in about 16 seconds, plays the intro video landscape (drawn at 1600x900,
scaled to the full screen), and with `D3_INPUT_FILE` presses skips it to the game's licence
screen, drawn correctly with its textures (decoded from BC on the CPU) and fonts. Past it, with the
Mac's keyboard, the game reaches hero creation: every class listed, the animated 3D hero and
the class's preview video drawn.
Start-up, from a cold Metal cache: the first frame came at 53.6 s with the shaders compiled
one at a time from source, 28.1 s compiled on all cores, and 4.4 s with the `.metallib` files.
With the on-screen controls, a tap on A leaves the title screen and the stick moves through
the class list. Sound has not been checked.

On an iPhone 18 Pro, signed with a free Personal Team (the Increased Memory Limit entitlement
was granted): installed with `--device --install`, the app compiled the shaders in about 50
seconds on its first start and reached the title screen, with nothing wrong in `d3.log`.

# NSD3Recomp

<a href="https://recomplauncher.com/game/nsd3recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A native port of **Diablo III 2.7.7 (Nintendo Switch)**, the game's last update, built
by recompiling the decompiled source from
[NSDiablo3Decomp](https://github.com/loremipsum1077/NSDiablo3Decomp) for desktop
platforms. macOS on Apple silicon is the first target.

**A recompilation from source, not a static recompilation.** Some projects called
recomps translate a game's machine code into C one instruction at a time. That output
runs, but nobody can read it, so changes have to be patched around it. This one
compiles NSDiablo3Decomp, the game rewritten by hand as readable C++ with real names,
classes and structures, which makes it a source port. Only the Switch-specific
layers are replaced: Metal draws in place of NVN, a new sound engine stands in for
FMOD, and the Nintendo SDK calls get desktop versions. Every system in the game can be
changed in its source, from loot and seasons to PvP, the camera and the renderer. The
[mods](#mods) below are all made this way, as is porting 1.0's PvP arenas into 2.7.7.
A few data tables are still read from your own copy of the game when it is built
(`tools/extract_data.py`). Some 2.7.7 functions are best-effort C++ that does not yet
compile to the exact original instructions. Neither of these is translated machine code.

> **Not affiliated with Blizzard Entertainment or Nintendo.** This is an unofficial
> fan project, not endorsed by either company. Diablo is a trademark of Blizzard
> Entertainment, Inc.; Nintendo Switch is a trademark of Nintendo. This repository
> contains no game data, game code or Nintendo SDK material. To use it you need
> your own legally obtained copy of Diablo III: Eternal Collection for Nintendo Switch,
> or of Reaper of Souls – Ultimate Evil Edition for PS4.

## Which copy do you have?

| Your copy | How to get it running |
|---|---|
| **Nintendo Switch**: Diablo III: Eternal Collection, updated to 2.7.7 | **[Easy install with a Switch copy](#easy-install-with-a-switch-copy)**: extract your dump into a folder, download a release, and point it at that folder. Or build it from this repository with the setup page ([the easy way](#the-easy-way)). [RecompLauncher](https://recomplauncher.com/game/nsd3recomp) takes the folder or a `.nup` from v0.4.3 on. |
| **PS4**: Reaper of Souls – Ultimate Evil Edition (`CUSA00242`, or the European `CUSA00433`), with its update to 2.7.7 | Download a [release](https://github.com/loremipsum1077/NSD3Recomp/releases) for Windows, Linux, the Steam Deck or a Mac with Apple silicon, or install it from [RecompLauncher](https://recomplauncher.com/game/nsd3recomp). [docs/INSTALL.md](docs/INSTALL.md) is the step-by-step guide. |

Only the game updated to 2.7.7 is needed. An older 2.6.2 cartridge dump is not.

## Features

**The game.** Diablo III: Eternal Collection as the Switch's last update (2.7.7) left it:
the campaign, Adventure Mode with bounties and rifts, Reaper of Souls and Rise of the
Necromancer. Heroes save to a folder on your computer. Not every part has been checked
one by one yet ([Status](#status)).

**Platforms and input**
- macOS on Apple silicon (Metal), Windows x86-64 (Vulkan), and Linux and the Steam Deck
  (Vulkan, experimental: [LINUX.md](docs/LINUX.md)).
- Keyboard, any game controller, and mouse or trackpad ([Mouse mod](#mods)). Button prompts
  for Xbox, PlayStation or Switch controllers.
- Up to four players on one computer, each with a controller: local co-op and PvP, as on
  the Switch.
- LAN play: pick Local Communication and play together on different computers on one home
  network or VPN, using the game's own local wireless play ([LAN-COOP.md](docs/LAN-COOP.md)).
- Full screen or a window, any size and shape.

**Two ways to get the game data**, both from your own copy:
- From a Switch dump ([Setup](#setup)), optionally with the PS4's larger textures,
  1080p cutscenes, 5.1 cutscene sound and sharper fonts on top ([PS4 pack](#ps4-pack)).
- From a PS4 copy alone, with no Switch files at all (experimental:
  [PS4-ONLY.md](docs/PS4-ONLY.md)).

**Mods**, switched in the game itself: the Options menu's **Mods** pages list them, and
most change at once, while you play. All are off until you pick them;
[Mods](#mods) has the detail.
- Picture: render at up to 4K, frame rates beyond 60, vsync, anisotropic filtering,
  sharper textures and shadows, a frame-rate counter, and live filters (colour looks,
  ambient occlusion, fog, outlines, Diablo 1's retro look, MetalFX upscaling). The
  filters and some picture options are on macOS only so far.
- Camera: pulled back further, or a third-person chase camera.
- Seasons offline: any season's Season Journey and seasonal heroes, with that season's
  theme. Challenge Rifts without the servers. Events the servers used to run: the
  Darkening of Tristram, the cow level, and secret areas such as Development Hell.
- Gameplay and loot: faster heroes, instant portals, identifying and crafting, how
  ancients and primals roll, and looser drop rules.
- New content: Deckard Cain selling custom legendary gems, Kanai's Cube corrupting
  legendaries with boss skills, the PlayStation-only Last of Us rift, and 1.0's PvP
  arenas, announcer and token merchant brought back into 2.7.7.
- Tools: cheats, rules for games, Blizzard's developer views and test worlds, and the
  BlizzCon demo.

**Changeable at the source.** The whole game is readable C++ from
[NSDiablo3Decomp](https://github.com/loremipsum1077/NSDiablo3Decomp), so any system can be
changed: every mod above is a small patch to it, made at build time
([Mods](#mods)).

Not offered: anything online. Battle.net, online seasons and leaderboards, and Blizzard's
or Nintendo's servers are never contacted.

## Branches

- **`dev`**: 2.7.7, built from the decomp's `dev` branch. All work happens here.
- **`2.6.2`**: builds the cartridge version 2.6.2 from the decomp's `2.6.2` branch. It is
  kept as it is and changes only if 2.6.2 itself needs a fix.

## Status

**The whole game should be playable, though not all of it has been verified.**
Every decomp source file compiles and links into one macOS executable that runs from
your own game data. The campaign has been played from a cold start into Act V, and
Adventure Mode works: the world map with bounties, Nephalem Rifts opened from the
obelisk, and the Act V town. Nothing seen so far points to a part of the game that
does not work. Seen working, in play and in scripted runs on 2026-11-23:

- Start-up, the gamma and safe-area screens, the welcome dialogs and the main menu.
- Hero Creation, including the class video panel and seasonal heroes (with the
  season mod), then the intro story and the first area.
- Combat, experience and levels, skills, quests, checkpoints and waypoints, towns,
  merchants and the stash.
- Adventure Mode: bounties on the world map, the Nephalem obelisk and rifts.
- Dying, and the resurrect choices that follow.
- Saving: heroes and progress are written to `save/2.7.7/`, and the same hero loads back
  in on the next start.
- Sound, through a replacement for FMOD: in a three-minute run about 1,700 sounds
  were decoded, none failed, and up to 43 played at once. Each area's room reverb, the
  effects sound definitions ask for, occlusion and doppler are applied, and music is
  streamed rather than decoded whole. These effects are this port's own, written after
  FMOD's documentation, so they do not sound exactly like FMOD's.

Not verified yet, or not working:

- Every act played through to the end, each act's bosses, Greater Rifts outside the
  Challenge Rifts (which the Challenge mod runs offline), and the Necromancer and other
  DLC content have not been checked one by one. Please open
  an issue if something breaks.
- The first run draws nothing until shaders are translated (see Setup).
- Online features are absent by design: network calls behave like a console with
  nothing attached, and console system dialogs do nothing. The one exception is
  Local Communication, which carries the game's own local wireless play over a home network
  ([LAN-COOP.md](docs/LAN-COOP.md)); nothing listens on the network until a player picks it.
- macOS on Apple silicon is the best tested. Windows x86-64 has been played; Linux
  and the Steam Deck build and start, but have not been played on real hardware
  ([LINUX.md](docs/LINUX.md)).

See the [roadmap](docs/ROADMAP.md) for the detail.

## Screenshots

Captured on an Apple silicon Mac, drawn at 2560x1440 with the camera pulled back to
1.5x its normal distance (the render-size and camera mods, see [Mods](#mods)).

| | |
|---|---|
| ![The Survivors' Enclave, the Act V town](docs/images/act5-survivors-enclave.jpg) | ![The Adventure Mode world map with bounties](docs/images/adventure-map.jpg) |
| Act V: the Survivors' Enclave | Adventure Mode: the world map and bounties |
| ![Choosing a rift at the Nephalem obelisk](docs/images/rift-obelisk.jpg) | ![Fighting demons inside a Nephalem Rift](docs/images/nephalem-rift.jpg) |
| The Nephalem obelisk | Inside a Nephalem Rift |
| ![Fighting the risen dead at the gates of New Tristram](docs/images/combat-gates.jpg) | ![A ten-kill massacre bonus at the gates](docs/images/massacre.jpg) |
| Act I: the gates of New Tristram | Ten kills at once: the massacre bonus |
| ![New Tristram at night, beside the stash](docs/images/new-tristram.jpg) | ![Buying from Tashun the Miner](docs/images/merchant.jpg) |
| New Tristram, beside the stash | A merchant's shop |
| ![The stash holding the Signet Ring of the Blizzard](docs/images/stash-ring.jpg) | ![The death screen inside a rift](docs/images/died-in-rift.jpg) |
| The stash, with the Signet Ring of the Blizzard | Dying in a rift |

### Showcase

What the [mods](#mods) add, captured at 2560x1440 with the scripts in
[`tools/showcase`](tools/showcase/README.md).

![PvP, a Challenge Rift, the chase camera and the Darkening of Tristram look](docs/images/showcase-headline.jpg)

PvP in a 1.0 arena, an offline Challenge Rift, the chase camera, and the Darkening of
Tristram's Diablo 1 look in Caldeum.

| | |
|---|---|
| ![Season 22 offline: the main menu, Season Journey, seasonal hero creation and rewards](docs/images/showcase-offline-seasons.jpg) | ![Offline Challenge Rifts: choosing one, its start and two fights](docs/images/showcase-challenge-rifts.jpg) |
| Seasons offline: the Season Journey, seasonal heroes and rewards ([Season](#mods)) | Challenge Rifts offline, with the original runner's time to beat ([Challenge](#mods)) |
| ![Team deathmatch and free-for-all in a 1.0 PvP arena](docs/images/showcase-pvp.jpg) | ![Twelve 1.0 PvP arenas running in 2.7.7](docs/images/showcase-pvp-arenas.jpg) |
| 1.0's team deathmatch and free-for-all ([PvP](#mods)) | 1.0's PvP arenas, ported into 2.7.7 ([1.0 arenas](#10-arenas)) |
| ![Untextured test arenas from the 1.0 files](docs/images/showcase-unfinished-arenas.jpg) | ![The chase camera in Westmarch and Caldeum](docs/images/showcase-chase-camera.jpg) |
| Arenas that were still grey boxes in 1.0 | The chase camera (F4) |
| ![Normal and retro looks side by side in Caldeum and Bastion's Keep](docs/images/showcase-darkening-anywhere.jpg) | ![The picture filters: colour looks, scanlines, pixel art and more](docs/images/showcase-picture-filters.jpg) |
| The Darkening of Tristram look anywhere: normal, then `retro` ([Filters](#mods)) | Picture filters, switched while the game runs |
| ![Pages of Fate, Malthael's test arena, the rift hub and Development Hell](docs/images/showcase-secret-areas.jpg) | ![Whole worlds orbited by the free camera: the Hidden Camp, Bastion's Keep, the goblin realm and more](docs/images/showcase-towns-and-worlds.jpg) |
| Hidden and unused areas: Pages of Fate, Malthael's test arena, the rift hub, Development Hell | Whole worlds from the free camera, every scene loaded |

<img src="docs/images/showcase-act1-map.jpg" alt="A map of the whole of Act 1, taken from above with every scene loaded" width="600">

All of Act 1 in one top-down map (the free camera's map, `D3_MAP_SIZE=world`).

## What is and is not in this repository

In: the build system, the platform layer that replaces the Switch SDK (system
services, graphics, audio, input), compatibility headers, and tools.

Not in, ever: game data, original executables, keys, or Nintendo SDK files. You
supply data from your own copy of the game in `game/`, which git ignores. The
decompiled game source also stays in its own repository and is referenced by path.

## Layout

| Path | Purpose |
|---|---|
| `src/host/` | Program entry, window, main loop, crash reporter |
| `src/nn/` | The Switch SDK services the game calls (`os`, `fs`, `hid`, `account`, ...), on macOS |
| `src/gfx/` | The NVN graphics driver: `metal/` draws, `null/` draws nothing |
| `src/audio/` | The FMOD functions the game uses, on a software mixer through SDL |
| `src/libc/`, `src/replace/` | Switch libc pieces and functions the decomp has no source for |
| `src/compat/` | Headers that let the decomp compile with a host compiler |
| `src/shader/` | Switch GPU instruction table used by the shader translator |
| `cmake/` | Build helpers, including how the decomp is located and how mods patch it |
| `config/` | Data symbols to extract from the dump; the list of mods |
| `tools/` | Shader translator, mods page, data extraction, progress meters, the 1.0 arena porter (`port10/`), the PS4 pack (`ps4/`), the showcase capture scripts (`showcase/`) |
| `docs/` | [Installing (players)](docs/INSTALL.md), [roadmap](docs/ROADMAP.md), [architecture](docs/ARCHITECTURE.md), [shaders](docs/SHADERS.md), [PS4 only](docs/PS4-ONLY.md), [Linux and Steam Deck](docs/LINUX.md) |
| `game/` | **Ignored by git.** Your game dump |
| `save/`, `cache/` | **Ignored by git.** Save files; captured and translated shaders |
| `build/` | **Ignored by git.** Build output |

## Getting the game files

This is for a **Switch** copy. With a PS4 copy, [docs/INSTALL.md](docs/INSTALL.md) has the
whole route (a release does every step for you); building from source with a PS4 copy is
[docs/PS4-ONLY.md](docs/PS4-ONLY.md), and building for Linux is [docs/LINUX.md](docs/LINUX.md).

Nothing from the game is in this repository or the decomp, and nobody can give it to
you. You make it yourself from a copy you own:

1. **Own the game.** Diablo III: Eternal Collection for Nintendo Switch (title ID
   `01001B300B9BE000`), on cartridge or from the eShop.
2. **Update it to 2.7.7 on your Switch.** The title screen shows the version in small print
   at the bottom: it must read `C2.7.7.92380`.
3. **Dump it from your own Switch.** This needs a console that can run homebrew and a
   dumping tool such as nxdumptool, which reads the installed game with your console's own
   keys. Follow that tool's documentation. This project does not provide keys, firmware or
   instructions for getting around the console's protections; do not download the game or
   keys from anywhere else.
4. **Get the updated game's ExeFS and RomFS into one folder.** Either save them straight
   from your dumping tool with the 2.7.7 update applied, if it offers that, or dump the game and its update
   as files (XCI or NSP) and extract them with hactool and your own console's keys. The
   decomp's [AGENTS.md](https://github.com/loremipsum1077/NSDiablo3Decomp/blob/dev/AGENTS.md#1-extract-the-277-update-with-hactool)
   lists the hactool commands. The update's RomFS is a patch on the base game's, so
   extracting it this way needs both. Allow about 30 GB free while extracting. The folder
   should look like this, under any name and anywhere:

   ```
   Diablo III 2.7.7/
     exefs/main         (with main.npdm, rtld and sdk beside it)
     romfs/             (CPKs/, Update/ and the rest: about 16 GB)
   ```

   The setup page checks that the folder holds `exefs/main` and `romfs/`, and its game data
   step stops if the program isn't 2.7.7.
5. **Set it up**: follow [Easy install with a Switch copy](#easy-install-with-a-switch-copy)
   below, or use [the easy way](#the-easy-way) and choose the folder when the page asks for
   your game files.

Your game folder stays outside git (`game/` is ignored, and the page can read the folder from
anywhere). Keep the dump private: do not commit, upload or share it.

<details>
<summary>The 2.6.2 cartridge dump (optional, for decomp work)</summary>

Earlier setups also read the debug file of the **cartridge version 2.6.2.52309** (no updates
installed; the title screen shows `C2.6.2.52309`). Playing doesn't need it: without it the
build works out data sizes itself. If you have it, extract it into `game/exefs/` and
`game/romfs/`; the build then takes its data sizes from it, and the decomp can check it with
`python3 -B tools/verify_original_inputs.py --input-root ../NSD3Recomp/game` (run from the
decomp checkout).

</details>

## Setup

### Easy install with a Switch copy

No programming tools needed (on a Mac, only Apple's free Command Line Tools). Releases from
[v0.4.0](https://github.com/loremipsum1077/NSD3Recomp/releases/tag/v0.4.0) on take a Switch copy.

1. **Get your game files** as [Getting the game files](#getting-the-game-files) says: one
   folder holding `exefs/` and `romfs/`, extracted with the 2.7.7 update applied. A release
   can't open an NSP or XCI itself: extracting one needs your console's keys, which this
   project never handles. A [`.nup`](https://github.com/a55uka/nup) holding the game and its
   2.7.7 update works too, in place of the folder (releases after v0.4.2): it is plain files
   in one container, so the setup unpacks it with no keys. It then needs about 18 GB free
   instead of 2, for the unpacked game.
2. **Download the release for your system** from the
   [releases page](https://github.com/loremipsum1077/NSD3Recomp/releases) and unpack it into a
   folder of its own, where it will stay:
   - Windows 10 or 11: `NSD3Recomp-<version>-windows-x64.zip` (not inside `Program Files`).
   - Linux or the Steam Deck: `NSD3Recomp-<version>-linux-x64.tar.xz`, on a Linux drive (not
     FAT or exFAT).
   - Mac with Apple silicon, macOS 14 or newer: `NSD3Recomp-<version>-macos-arm64.zip`. First
     install Apple's Command Line Tools (`xcode-select --install` in Terminal). After
     unzipping, clear the downloaded-file mark once:
     `xattr -dr com.apple.quarantine /path/to/NSD3Recomp-<version>`.
3. **Set it up**, choosing your Switch folder as the game. There is no update to choose: it
   is already in the folder.
   - Windows: open a command prompt in the release's folder and run, with your own folder:

     ```bat
     start /wait NSD3Recomp.exe --prepare --game="D:\Switch\Diablo III 2.7.7"
     ```

   - Linux or the Steam Deck: start `NSD3Recomp.sh` (double-click it, or run it in a
     terminal) and choose your Switch folder when it asks.
   - Mac: double-click `NSD3Recomp.command`, then drag your Switch folder onto the Terminal
     window and press Return.

   For a `.nup`, give the file in place of the folder: `--game="D:\Switch\Diablo III.nup"`
   on Windows, or `./NSD3Recomp.sh --prepare --game="/path/to/Diablo III.nup"` on Linux and
   the Mac (dragging it onto the Mac's Terminal window works too).

   The setup checks that your copy is 2.7.7, builds the game on your computer and translates
   its first shaders. It takes a few minutes and needs about 2 GB free. It ends with
   **Ready to play**.
4. **Play**: double-click `NSD3Recomp.exe` (Windows), `NSD3Recomp.sh` (Linux; on the Deck, add
   it to Steam as a non-Steam game) or `NSD3Recomp.command` (Mac).

Keep your Switch folder where it is: the game reads its archives from there. The game draws
with the Switch's own shaders, translated as it meets them; a shader it meets for the first
time is translated before the next start, so a new area may miss a few effects on your first
visit. Saves and logs are in `recompdata/` beside the program. So far a Switch copy has been
set up and started from a release on a Mac; reports from Windows, Linux and the Deck are
welcome.

### Releases: Windows, Linux, the Steam Deck and macOS

**Players with a PS4 copy: [docs/INSTALL.md](docs/INSTALL.md) is the step-by-step guide**, for
Windows, Linux, the Steam Deck and macOS.

Each [release](https://github.com/loremipsum1077/NSD3Recomp/releases) has a portable
`NSD3Recomp-<version>-windows-x64.zip`, `NSD3Recomp-<version>-linux-x64.tar.xz` (the same
Linux folder also comes as `NSD3Recomp-<version>-linux-x64.AppImage`) and
`NSD3Recomp-<version>-macos-arm64.zip`. They hold
no game files and no built game: they hold this repository's and the decomp's source, every
tool the build needs (compiler, CMake, Python, FFmpeg, the shader translator; THIRD-PARTY.txt
lists them and their licences), and one program, `NSD3Recomp.exe` or `NSD3Recomp.sh`. Its setup
step builds the game from your own dumped PS4 copy (the game folder, `CUSA00242` or the European
`CUSA00433`, and its update to 2.7.7) on your computer, and from then on the same program starts the game. Nothing needs
installing, and nothing is downloaded while it sets up.

**With a Switch copy**, the same release takes the folder you extracted it into as the game,
with no update: [Easy install with a Switch copy](#easy-install-with-a-switch-copy) has the
steps. The setup then makes the decomp's game data from your 2.7.7 program, builds the game,
and starts it once hidden to translate its first shaders. It converts nothing, so it is quicker
and needs far less space than a PS4 copy.

- **With [RecompLauncher](https://recomplauncher.com)**: the zip carries its
  `recomplauncher.json`, so the launcher asks for your two folders, runs the setup step and
  plays. From v0.4.3 on it also takes a Switch copy (its folder or a `.nup`) in place of the PS4
  game, with no update.
- **By itself on Windows**: unzip it, then in a command prompt there run
  `start /wait NSD3Recomp.exe --prepare --game="D:\PS4\CUSA00242" --update="D:\PS4\CUSA00242-patch"`,
  and double-click `NSD3Recomp.exe` to play.
- **By itself on Linux or the Steam Deck**: unpack it and start `NSD3Recomp.sh`. The first
  time, it asks for your two folders and sets up; then it plays. On the Deck, add it to Steam
  as a non-Steam game to play in Gaming Mode.
- **By itself on macOS** (Apple silicon, macOS 14 or newer): install Apple's Command Line Tools
  (`xcode-select --install`), which bring the compiler; the release can't ship Apple's. Unzip
  it, clear the downloaded-file mark with `xattr -dr com.apple.quarantine` on its folder, and
  double-click `NSD3Recomp.command`. Its README.txt has the steps.

The first setup converts your copy (about 30 GB) and compiles the game: minutes on a fast PC, an
hour or more on a slow one. Everything it makes is in `recompdata\` (saves in
`recompdata\saves`, the game's output in `recompdata\logs`). `tools/release/` makes the
archives (`make_release.py`, `make_release_linux.py` and `make_release_macos.py`, run by
`.github/workflows/release.yml` for each `v*` tag), and `tools/release.py` is the setup step.

### The easy way

This is how to play from a **Switch** copy. Get your game files first ([Getting the game
files](#getting-the-game-files); the game updated to 2.7.7 is all this needs). Then:

```sh
git clone https://github.com/loremipsum1077/NSD3Recomp
```

and in that folder double-click **`Diablo III.command`** on macOS (**`Diablo III.bat`** on
Windows, `./diablo3.sh` on Linux). On Windows and Linux, install the build tools first
([Windows tools](#windows-tools); Linux: [LINUX.md](docs/LINUX.md)). The command opens a page
in your browser, served from this computer only, that does each step for you:

1. **Tools**: checks for the compilers and libraries the build needs. On macOS it installs
   the missing ones with Homebrew. Apple's command line tools and Homebrew itself ask for
   your password, so the page tells you how to get them.
2. **Your game files**: choose the folder holding your extracted 2.7.7 game (`exefs/` and
   `romfs/`), or your PS4 copy ([PS4-ONLY.md](docs/PS4-ONLY.md)). Nothing from the game is
   downloaded.
3. **The decomp**: an NSDiablo3Decomp checkout is used where the build would find one
   (next to this folder, or `D3_DECOMP_DIR`). Otherwise the page downloads it from GitHub
   into `extern/NSDiablo3Decomp` (about 110 MB), and its Update button keeps it current.
4. **Game data**: the decomp's private inputs, made once from your 2.7.7 program, with no
   2.6.2 dump (`bootstrap_game_data.py --only 2.7.7`, then the protobuf bindings with
   protoc 2.6.0 built from Google's release).
5. **Build** the game.
6. **Graphics**: the game is started once in a hidden window so that it meets its first
   shaders, which are then translated. After each game, the new shaders it met are
   translated, and they draw from the next start.

**Set up everything** does every step not done yet, in order; the first time takes about
half an hour. After that the page says **Ready to play**, and it is where you start the
game from. Mods are chosen in the game (the pause menu's **Mods**). The page's choices are
kept in `build/installer.json`, and `tools/installer.py` is the program behind it.

Built for macOS first. On Windows and Linux the page checks the tools and does every
other step, but you install the tools yourself ([Windows tools](#windows-tools); Linux: [LINUX.md](docs/LINUX.md)).

### By hand

1. Check out NSDiablo3Decomp next to this repository (`../NSDiablo3Decomp`), or point
   `D3_DECOMP_DIR` at it.
2. Put your 2.7.7 game folder (`exefs/` and `romfs/`, see
   [Getting the game files](#getting-the-game-files)) at `game/2.7.7/`. The build reads
   its program, and the game reads its data from `game/2.7.7/romfs/` when it runs.
3. Generate the decomp's private inputs (the 2.7.7 program as an ELF, game Protobuf
   bindings and data tables) from it, once, in the decomp checkout. These are the steps the
   page runs, and the decomp's
   [AGENTS.md](https://github.com/loremipsum1077/NSDiablo3Decomp/blob/dev/AGENTS.md#2-generate-the-game-data-from-277-alone)
   explains them:

```sh
cd ../NSDiablo3Decomp
python3 tools/bootstrap_game_data.py --only 2.7.7 ../NSD3Recomp/game/2.7.7
python3 -c "import sys, pathlib; sys.path.insert(0, 'tools'); from game_protoc import build_protoc; print(build_protoc(pathlib.Path('build')))"
python3 tools/bootstrap_protobuf.py
cd ../NSD3Recomp
```

4. Build (`-DD3_SIZE_HINTS=` because there is no 2.6.2 debug file; leave it out if you put
   one in `game/romfs/`):

```sh
cmake --preset macos -DD3_SIZE_HINTS=
cmake --build build/macos
./build/macos/d3
```

Requires CMake 3.24+, Ninja, the Xcode command line tools, SDL2 and LLVM
(`brew install sdl2 llvm`; LLVM supplies the static C++ library the program links).

The first run draws nothing: the game's shaders have to be translated once.
Run the program for half a minute, quit, then:

```sh
python3 tools/shader_translate.py --cache cache/shaders-2.7.7
```

and run it again. Repeat when a new area shows missing objects.

### Windows tools

The [Windows release](#releases-windows-linux-the-steam-deck-and-macos) carries all of these. To build from a checkout
(with the page or by hand), put them in `build\win-tools\`, which git ignores. The page, the Mods
page and CMake look there; the same tools on `PATH` work too. These are the versions the release
ships:

| Folder in `build\win-tools\` | What to download | What is used |
|---|---|---|
| `llvm-mingw\` | [llvm-mingw 20261117](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261117), `llvm-mingw-20261117-ucrt-x86_64.zip` | the compiler: `llvm-mingw\llvm-mingw-20261117-ucrt-x86_64\bin` |
| `sdl2\` | [SDL 2.32.10](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10), `SDL2-devel-2.32.10-mingw.zip` | `sdl2\SDL2-2.32.10\cmake` |
| `vulkan-headers\` | [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers/tags) (vulkan-sdk-1.4.363.0), the source zip | `vulkan-headers\Vulkan-Headers-vulkan-sdk-1.4.363.0\include` |
| `glslang\` | [glslang 16.7.0](https://github.com/KhronosGroup/glslang/releases/tag/16.7.0), `glslang-16.7.0-windows-x86_64-release.zip` | `glslang\bin\glslang.exe` |
| `venv\` | made with Python, below: CMake, Ninja and numpy | `venv\Scripts` |

Unzip each into its folder as it comes (the first three keep their own top folder; glslang's zip
has `bin\` at its top). Then, in this folder, with [Python 3](https://www.python.org/downloads/)
installed:

```bat
py -3 -m venv build\win-tools\venv
build\win-tools\venv\Scripts\python.exe -m pip install "cmake<4" ninja -r requirements.txt
```

For PS4 files also install FFmpeg (the pack's sound conversion needs its ATRAC9 decoder), for
example `winget install Gyan.FFmpeg`, then start the page again so it sees the new `PATH`. The
Vulkan driver comes with your graphics card's driver: it needs Vulkan 1.3.

## Controls

A game controller maps by position: the right-hand face button is the Switch's A.
Up to four players: the keyboard and the first controller are player 1, and each further
controller is the next player, for local co-op (the game's own drop-in) and local PvP.

| Keyboard | Switch |
|---|---|
| W A S D | Left stick |
| I J K L | Right stick |
| Arrow keys | D-pad |
| Space or Return | A |
| Escape | B |
| E / Q | X / Y |
| 1 / 2 / 3 / 4 | L / R / ZL / ZR |
| Tab / Backspace | Plus / Minus |

The same table is on the Mods page (`Mods.command`).

The game opens full screen (macOS full screen, in a Space of its own). `F11` or `Cmd+F`
switches between full screen and a window, and the choice is kept for next time in
`window.txt` in the save folder. `D3_WINDOWED=1` always starts in a window, and `0` full
screen; the Mods page's **Start full screen** box sets it. The picture keeps its shape: on a
screen or window of another shape (a Mac's 16:10 screen, say) it is shown as large as fits,
with black bars filling the rest, and the mouse is mapped onto it.

To quit, pick **Exit Game** at the bottom of the main menu (from a game, the pause
menu's Quit goes back to the main menu first). The game asks to confirm, saves the
hero and closes. The Switch build has no such entry; this is its unused "Quit Demo"
entry for store demo units, turned on by `D3_MOD_EXIT_GAME` (on unless you build
with `-DD3_MOD_EXIT_GAME=OFF`). Closing the window does the same.

A new hero's name is typed in the game, as on the PC. Where the Switch opens its on-screen
keyboard, the game's own Hero Name dialog shows the PC's text field, holding the name the
game suggests. Type over it and press Return (or A) to accept, or Escape (or B) to cancel.
With only a controller, A takes the suggested name. While the field is open the keyboard
types and does not move or press buttons. This is `D3_MOD_NAME_ENTRY`
(`src/mods/name_entry.cpp`), on unless you build with `-DD3_MOD_NAME_ENTRY=OFF`. Without
it, or with `D3_HERO_NAME` set, the name is `D3_HERO_NAME` (or "Hero").

## Useful switches

Environment variables: `D3_HEADLESS=1` (no window), `D3_LANGUAGE=fr` (a Switch
language code), `D3_PLAYER_NAME=...` (account nickname), `D3_HERO_NAME=...` (the
answer to the game's name prompt, with no dialog; `D3_HEADLESS`, `D3_INPUT_SCRIPT` and
`D3_MOUSE_SCRIPT` skip the dialog too), `D3_NAME_ENTRY_TRACE=1` (what the name dialog
asked and got), `D3_GAME_DIR`, `D3_SAVE_DIR` and
`D3_SHADER_CACHE` (other folders than `game/2.7.7/`, `save/2.7.7/` and
`cache/shaders-2.7.7/`),
`D3_NVN_TRACE=frames` or `all`,
`D3_INPUT_TRACE=1`, `D3_INPUT_SCRIPT="5:A 8:PLUS"` (press buttons at given seconds;
`LSUP` and the like push the left stick, `RSUP` and the like the right one;
`F1`-`F9` press those hotkeys once),
`D3_MOUSE_SCRIPT="40:left:0.5,0.4 45:move:0.3,0.3 50:right:0.6,0.5@2"` (with the Mouse
mod: click or move at a fraction of the window at given seconds, `@` holds that long;
the real pointer is ignored), `D3_MOUSE_TRACE=1` (what each click hit),
`D3_SCREENSHOT=file.png` with `D3_SCREENSHOT_FRAME=2500`, `D3_METAL_STATS=1`,
`D3_FS_TRACE=1`, `D3_TEXTURE_LIST=1`, `D3_DRAW_LOG=<frame>` and `D3_DRAW_SWEEP=<frame>,<n>`
(list a frame's draws; leave out a different slice of them each frame, to find the
one that draws wrongly), `D3_METAL_PIPELINES=1`, `D3_SHADER_SKIP=<hash>,...`, `D3_SOUND_STATS=1` (what was decoded or streamed, each room reverb, how loud the output and the reverb are),
`D3_SOUND_REVERB=0` (no room reverb), `D3_SOUND_EFFECTS=0` (no per-sound effects),
`D3_SOUND_DUMP=<directory>` (first decoded samples as WAV), `D3_NO_SOUND=1`,
`D3_INPUT_FILE=<file>` (press the button named on each line added to the file, while the
game runs: `echo A >> file`; a line `SHOT` saves the next frame as `<file>-<n>.png` on
Metal; while the name field is open, `TYPE <text>` types and `KEY BACKSPACE` (or `DELETE`,
`LEFT`, `RIGHT`, `HOME`, `END`, `RETURN`, `ESCAPE`) presses that key; `F1`-`F9` press those
hotkeys), `D3_WINDOW_HIDDEN=1` (a window that is never shown, so a test driven by
`D3_INPUT_FILE` and its screenshots runs without taking over the screen), `D3_LDN_PEERS`, `D3_LDN_PORT` and `D3_LDN_DATA_PORT` (LAN play,
[LAN-COOP.md](docs/LAN-COOP.md#settings)).

Arguments after `d3` go to the game as its own command line, as Blizzard's tools passed
them. `-blizzcon` starts the BlizzCon demo (use the `D3_MOD_BLIZZCON` mod instead, which
also fixes its UI). `-test badlinks` runs Blizzard's data audit: it checks every link
between the game's files, writes `\BadLinks.txt` (backslash included) in the folder the
game was started from, and quits. Nearly all of its entries are empty links; the rest
name worlds, areas and quests that were left out of the Switch build.

## Mods

A deliberate change to the game is made here, never in the decomp, which has to stay
identical to the original. A mod is a patched copy of one decomp source file compiled in
place of the original (`cmake/DecompSources.cmake`, `tools/patch_source.py`). Every build
has every mod's patch; each patched line asks the mod's setting whether to act
(`src/compat/d3_mod_settings.h`), so mods are switched in the game, not by rebuilding.
All are off by default.

**The Options menu's Mods pages.** Options (on the main menu, or the pause menu in a game)
lists **Mods: Gameplay**, **Mods: Picture** and **Mods: World and events** after Controller.
An on/off setting is a checkbox; a setting with several values steps with left and right.
The pages:

- **Gameplay**: run speed, camera distance, the chase camera, the mouse, the quality-of-life
  changes one by one, how ancients roll, the level world drops roll at, the loot rules,
  Challenge Rifts, the PlayStation exclusives, PvP, Deckard Cain's gems, Kanai's Cube
  corruption and the developer keys.
- **Picture**: the frame counter, frame cap, vsync, the filters, render size, anisotropic
  filtering, sharper textures and shadows, reflections, the controller's button pictures
  and LAN play.
- **World and events**: the season, the events and the world boss.

A setting the game only reads as it starts (render size, the season, LAN play, the sharper
textures and shadows, among others) says so in its description, and its name has a ` *`
while a change waits. Each page ends with **Restart now**: pressed twice, it saves and starts
the game again, so those changes take effect. Under NSD3Recomp.exe on Windows the launcher
starts it again; on Mac and Linux the program replaces itself.

**Safe start.** A setting chosen for the next start can't keep you out of the menus that
change it. A start that never gets to the title screen (it crashes, hangs and is closed, or
is killed) has its untested changes undone at the next start: the game goes back to the
settings it last started with (kept as `<save>/mods-lastgood.txt`), or the build's when it
never started, and keeps the ones it tried as `<save>/mods-failed.txt`. The Mods pages' entries in
Options say when this has happened. Closing the game normally doesn't count as a failed start.

**The Mods menu.** In a game, **Mods** on the pause menu (Minus), above Quit, F8, or both
sticks pressed in together (L3 + R3) opens the rest: **Cheats** (with the Cheat keys row
on), **Quests**, **Season themes** (the one in use marked `[on]`) and **Music**, the
developer pages described under `D3_MOD_DEV_TOOLS`. Its settings pages moved to Options.

| | |
|---|---|
| ![The pause menu, with Mods above Quit](docs/images/mods-menu-pause.jpg) | ![The Mods menu's pages: Cheats, Quests, Gameplay, Picture, World and events, Music](docs/images/mods-menu-pages.jpg) |
| ![The Gameplay page: run speed, camera distance, the chase camera, the mouse and the quality-of-life changes](docs/images/mods-menu-gameplay.jpg) | ![The Picture page: frame counter, frame cap, vsync, sharpen and the filters](docs/images/mods-menu-picture.jpg) |
| ![The World and events page: the season and events on the left, the season themes on the right](docs/images/mods-menu-world.jpg) | |

The page headings are still the designer menu's own ("Game specific console commands",
"Quick options"): they are in the game's layout data, not its code.

Most settings take effect at once.
Deckard Cain's gems and the cube corruption make items that only load with the mod on, so
turning either off asks for a second press within five seconds.

The choices are saved in `<save>/mods.txt`, one `name = value` line each (an INI file that
RecompLauncher also edits; older `name value` lines are read too), and kept for later
starts; a setting not in the file takes the build's value. The `-DD3_MOD_*` options below
are those build values: what a new save starts with, so a build can ship with mods already
on. The game reads `mods.txt` again within a second of it changing, so it can also be
edited by hand while the game runs.

**The Mods page is deprecated.** [`Diablo III.command`](#the-easy-way) builds and starts the
game now. `Mods.command` (`python3 tools/mods.py`) still works, and its PS4 pack and 1.0
arena tools are still there, but its mod switches only
set the build values above, and its Armory tab is gone: the game has its own armory beside
the stash. Choose mods in the game.

- `-DD3_MOD_RENDER_SIZE=2560x1440`: draw the game at that size instead of the
  Switch's docked 1600x900. The game's memory budget for screen-sized buffers is
  raised to match. Turn it off with `-DD3_MOD_RENDER_SIZE=`.
- `-DD3_MOD_GRAPHICS=Anisotropic,TextureDetail,Sharpen,Shadows`: picture improvements,
  comma-separated. `Anisotropic` turns on 16x anisotropic filtering in the Metal renderer,
  so slanted textures such as the floor stay sharp into the distance. `TextureDetail`
  makes textures use a sharper mip level (a bias of -0.5, added to the translated
  shaders as they load, since Metal samplers have no bias). `Sharpen` runs a light
  sharpening filter over the finished picture, kept within each pixel's neighbours so
  edges get no halo; the game already smooths edges with its own FXAA pass. `Shadows`
  draws the shadow map at 2048 texels a side instead of the Switch's 1024, and raises
  the graphics memory budget to fit. `Reflections` turns on the game's reflection
  setting, which the Switch build hard-codes to off; it runs, but has not yet been seen
  on water. Ambient occlusion is not offered: the game can be made to draw it, but
  the Switch's material shaders never read it. The game's clutter and physics detail
  are already at their highest. Turn it off with `-DD3_MOD_GRAPHICS=`.
- Picture filters, switched while the game runs from the Mods menu's Picture page (the
  `filter_*` settings; see `src/mods/filters.cpp`). Colour looks
  (vivid, gritty, noir, sepia, warm, cold, bleach bypass), vignette, film grain, colour
  fringing, scanlines, pixel art, tilt-shift, and three that read the depth buffer:
  ambient occlusion (worked out by the Metal renderer itself, since the game's own SSAO
  never reaches the Switch's materials), distance fog and outlines. They are drawn once
  the 3D picture is finished and before the HUD, so menus and text are left alone.
  `retro` puts every area in the Darkening of Tristram's Diablo 1 look (the 2017
  anniversary event's filter: every area is given that dungeon's weather, whose colour
  grade, lights and retro switch make the look), and
  `upscale` scales the picture to the window with Apple's MetalFX spatial upscaler when
  the window is larger. Starting the game with `D3_FILTERS=<file>` reads another file;
  `D3_FILTER_DEBUG=ao` or `depth` shows the ambient occlusion or the distances alone.
- `-DD3_MOD_CHASE_CAMERA=1`: F4 switches to a chase camera behind and above the hero (a
  third-person view) and back; `D3_CHASE_CAMERA=1` starts with it on. It swings round
  behind the hero while they walk; the left stick already works through the screen, so up
  always walks away from the camera.
- `-DD3_MOD_CAMERA_DISTANCE=1.5`: move the in-game camera to that multiple of its
  normal distance from the hero. Turn it off with `-DD3_MOD_CAMERA_DISTANCE=`.
- `-DD3_MOD_SEASON=1`: make that season number active without the online service,
  so the Season Journey and seasonal heroes are available. The game's data holds 12 sets
  of seasonal content that repeat, so 1 to 12 already cover every Season Journey; 14 to 37
  also give that season's theme with `-DD3_MOD_THEME=Season` (the Mods menu offers only
  these). Seasonal heroes belong to the season they were made in, so changing the number
  turns them into normal heroes, as when a season ended online. Leaderboards and the
  other online parts of seasons stay unavailable. Turn it off with `-DD3_MOD_SEASON=`.
- `-DD3_MOD_THEME=Season`: turn on a season theme. In 2.7.7 the themes are
  "community buffs" that Blizzard's servers switched on for a season, so offline none
  start. `Season` takes the theme of the season `D3_MOD_SEASON` makes active, from a table
  of seasons 14 to 37 in `src/mods/theme.cpp` (following
  [d3hack](https://github.com/god-jester/d3hack)'s season map; season 23's theme is built
  into 2.7.7). Otherwise the value is the buff names, comma-separated: `DoubleGoblins` (season 14),
  `DoubleBountyBags` (15), `RoyalGrandeur` (16), `LegacyOfNightmares` (17),
  `TriunesWill` (18), `Pandemonium` (19), `KanaiPowers` (20, 31), `TrialsOfTempests`
  (21), `ShadowClones,FourthKanaisCubeSlot` (22, 33), `EtherealItems` (24, 32), `SoulShards`
  (25, 30, 36), `SwarmRifts` (26), `SanctifiedItems` (27, 34), `DarkAlchemy` (28) and
  `NestingPortals` (29); the game also reads `DoubleBloodShards`, `DoubleRiftKeystones` and
  `ParagonCap`.
  The theme applies to every hero. With any theme on, the Altar of Rites and Visions of
  Enmity are on too, as in 2.7.7. Turn it off with `-DD3_MOD_THEME=`.

  **Switching themes while you play.** With the mod on (`Pick` builds it with no theme at
  the start), any season's theme can be put on at any time, on every hero in the game:
  from the Mods menu's World and events page, which lists seasons 14 to 37. The game takes
  the old theme's powers off and puts the new ones on within a second, through the
  server's own perk code. The choice is kept as the `theme` setting in `<save>/mods.txt`;
  "The build's theme" goes back to the `D3_MOD_THEME` value. Buffs from `D3_MOD_EVENTS` stay on whatever the theme.
- `-DD3_MOD_EVENTS=Anniversary`: events Blizzard's servers ran, comma-separated.
  `Anniversary` opens the Darkening of Tristram (its portal is in New Tristram) and gives
  the anniversary buff; without it the dungeon still opens every January, from the game's
  own dates. `CowLevel` is the game's not-a-cow-level easter egg. `SecretAreas` opens
  Development Hell (a crypt under the Act 1 graveyard whose Unburied are named after the
  developers, Jay Wilson among them) and the Quality Well (an Act 1 cave): the game ships
  both, but their entrance scripts keep the entrance at a chance of 0.0. The mod makes the
  chance certain as each script loads; the entrances still appear in adventure mode only.
  `DoubleBloodShards` and
  `DoubleRiftKeystones` double those rewards. The first two change the defaults of the
  settings the servers would have sent; the doubles are community buffs, given as the
  theme mod gives its own. `src/mods/events.cpp`; turn it off with `-DD3_MOD_EVENTS=`.
  `WorldBoss` is our own event (`src/mods/worldboss.cpp`): every
  `D3_MOD_WORLD_BOSS_MINUTES` minutes (10 by default), while a hero is out of town and not
  in a rift, the game announces on screen and in chat that a world boss, one of the rift
  guardians, waits in an area it names, and marks a random walkable spot elsewhere in the
  hero's area on the minimap. Nothing is loaded or spawned then: the boss appears when the
  hero gets near the spot, once the game has loaded that part of the map. It then shows on
  the minimap as a quest monster, and its death is announced. The timer starts again once
  it dies or the hero leaves its area. For testing, when starting the game:
  `D3_WORLD_BOSS_SECONDS` overrides the time, `D3_WORLD_BOSS_TEST=1` lets a boss come in
  town, `D3_WORLD_BOSS_NEAR=1` puts the spot close by, `D3_WORLD_BOSS_SPOT=x,y` picks it,
  and `D3_WORLD_BOSS_TRACE=1` logs more.
- `-DD3_MOD_CHALLENGE=rotate`: Challenge Rifts offline. On the Switch the game
  downloaded each week's challenge as two files from Blizzard's servers:
  `challengerift_config.dat` (the challenge's number, times and orb multiplier) and
  `challengerift_NN.dat` (the rift, and the hero and account to play it with). Offline
  nothing arrives, so the game reads them from a folder instead: `D3_CHALLENGE_DIR`,
  else `rift_data` in the game folder. No challenge files ship with this project, as
  they hold another player's hero and account; use files you saved yourself. With
  `rotate` the distinct challenges in the folder take turns, moving on each time a reward
  is earned; a number (`-DD3_MOD_CHALLENGE=3`) always plays `challengerift_03.dat`.
  The challenge never expires, the reward cache counts offline, and leaderboards stay
  unavailable. Challenge Rifts open once a hero on the account has cleared a solo
  Greater Rift; the `rifts 70` cheat below does that. `src/mods/challenge.cpp`; turn it
  off with `-DD3_MOD_CHALLENGE=`.
- `-DD3_MOD_QOL=InstantPortal,InstantIdentify,InstantCraft,NoAutosaveNotice`: quality-of-life changes for
  offline play, comma-separated:
  - `InstantPortal`: Town Portal skips its 3-second channel.
  - `InstantIdentify`: identifying an item, and reading the Book of Cain, take no time.
  - `InstantCraft`: the blacksmith, the Mystic and Kanai's Cube skip their waits.
  - `FreeCube`: Cube recipes keep their materials and gold. You still need them to
    start the recipe, and the item a recipe changes is still used up.
  - `GemUpgrade`: legendary gem upgrades at the Urshi always succeed.
  - `GemMax`: one upgrade takes a legendary gem straight to rank 150.
  - `AnySocket`: any gem fits any socket, legendary gems included. A normal gem gives
    no bonus where the game's table has none for it.
  - `AnySlot`: armour and jewellery go in any armour or jewellery slot. Weapons and
    off-hands stay in the hands. A hero saved wearing items this way needs the mod
    left on to load them there.
  - `NoUniqueEquip`: wear two of a unique-equipped legendary, such as a ring.
  - `AutoPickup`: walking over a legendary or set item picks it up, like gold. Items
    the hero drops stay on the ground.
  - `NoAchievementPopups`: the banner the game shows for each achievement earned is not
    shown, so a new game or world starts without a row of them. Achievements are still
    earned and their rewards given.
  - `NoAutosaveNotice`: the start-up screen about autosaving is skipped; the title
    screen comes up as soon as the game's first loading is done, about a second in.
- `-DD3_MOD_ANCIENTS=NoPrimals`: how legendary and set items roll ancient, for drops,
  Kadala, crafting and the Cube. `NoPrimals` keeps ancients but no primal ancients;
  `None` turns ancients off; `Ancient` or `Primal` makes every level-70 legendary and
  set item that. Only level-70 items can be ancient, as in the game.
- `-DD3_MOD_ITEM_LEVEL=70`: world drops (monsters, chests and so on) roll as if the area
  were this level, 1 to 70. Kadala, crafting and the Cube keep their own levels.
- `-DD3_MOD_LOOT=NoTormentGate`: looser drop rules, comma-separated:
  - `NoTormentGate`: items marked Torment-only drop on every difficulty.
  - `NoRestrictions`: items kept for later acts, for rifts, for hardcore heroes or for
    a season's unlocks drop anywhere.
  - `KadalaLegendaries`: every Kadala purchase is a legendary or set item.
- `-DD3_MOD_FPS_CAP=120`: draw up to that many frames a second instead of the Switch's 60;
  `0` leaves only the game's own limit of 150 (about 130 to 140 on an M-series Mac at
  2560x1440). Game time is measured, not counted in frames, so the game plays at the same
  speed: a scripted fight lasts the same 85 to 88 seconds at 60 and at 130. `D3_FPS_CAP=N`
  when starting the game overrides it.
- `-DD3_MOD_VSYNC=1`: show each frame in step with the display, so the picture doesn't tear.
  The display then sets the frame rate (a steady 120 on a ProMotion MacBook Pro) unless
  `D3_MOD_FPS_CAP` asks for another. `D3_VSYNC=0` or `1` when starting the game overrides it.
- `-DD3_MOD_FPS=1`: a frame-rate counter in the window's top-left corner: frames per
  second, the time per frame, and how much of it the game's own work (CPU) and drawing
  (GPU) took, averaged over half a second and printed every ten seconds. `D3_FPS=0` or `1`
  when starting the game hides or shows it whatever the build says, and
  `D3_SCREENSHOT_WINDOW=1` makes `D3_SCREENSHOT` save the window, counter included.
  Turn it off with `-DD3_MOD_FPS=`.
- `-DD3_MOD_RUN_SPEED=2.0`: heroes walk, run and sprint at that multiple of the
  game's speed. Turn it off again with `-DD3_MOD_RUN_SPEED=`.
- `-DD3_MOD_CHEATS=1`: cheats for testing. In the game, F1 raises the hero to level 70,
  F2 adds 100 paragon levels and F3 adds 10,000,000 gold. While the game runs, the Mods
  page's Cheats tab can do the same, add any amount of gold, give any item, found
  by its in-game name, unlock Kanai's Cube, count greater rifts up to a tier as cleared
  solo (which opens Challenge Rifts), and give Horadric Caches from any act (for
  the game's current difficulty). Everything goes
  through the game's own level-up and item code (`src/mods/cheats.cpp`), so it is
  saved with the hero like anything earned. The page and the game exchange small
  files in `<save folder>/cheats/`; if you start the game yourself with a different
  `D3_SAVE_DIR`, write commands to that folder's `cheats/commands.txt` instead
  (`level 70`, `paragon 100`, `gold 1000000`, `item Unique_Helm_002_p1`, `cube`, `rifts 70`,
  `cache 3 5` for five act III caches, `spawn X1_LR_Boss_MorluSpellcaster_Ice boss`). The
  Cheats tab can also spawn any monster beside the hero by its actor name, as normal,
  champion, rare or boss; it suggests Rime, the ice rift guardian of the BlizzCon 2017 rift.
  Its Game rules section switches, while the game runs, the rules each kind of game is made
  with (the campaign, the PvP arenas, Challenge Rifts): reveal the minimap, health bars over
  monsters, no durability loss, gold for every kill, vendors that restock on talk, no
  experience, no Area Damage, and turning off town portals, headstones and the like. The
  page writes them to `cheats/rules.txt` in the save folder and they stay for later games;
  rules that would lose saves are not offered. Turn it off
  with `-DD3_MOD_CHEATS=`.
- `-DD3_MOD_MOUSE=1`: a mouse or trackpad alongside the controller. The Switch's menus
  only follow the controller, so the pointer drives them the same way: pointing at a
  menu entry selects it, a left click chooses it (A), and a click on a dialog's
  Accept or Cancel presses that button. In the game, holding the left button walks
  toward the pointer (it tilts the left stick) and holding the right button holds A,
  the primary skill, which also talks, opens and picks up. Other skills stay on the
  keyboard or controller. `src/mods/mouse.cpp`; turn it off with `-DD3_MOD_MOUSE=`.
- `-DD3_MOD_CONTROLLER_ICONS=<Auto|Xbox|PlayStation|Switch>` (Auto by default): which
  controller the button prompts show and which button confirms. Xbox shows A, B, X, Y,
  LB, RB, LT, RT, View and Menu; PlayStation shows cross, circle, square, triangle, L1,
  R1, L2, R2, the touch pad and Options. On both the bottom button confirms and the right
  one goes back; the Switch layout confirms with the right button. Auto picks by the
  first controller attached when the game starts, and the Switch's with none.
  `D3_CONTROLLER_SCHEME=xbox|playstation|switch|auto`, or `controller.txt` in the save
  folder holding one of those words, overrides the build's choice. The Switch's data has
  only Switch button pictures, so `src/mods/controller_icons.cpp` draws the others and
  paints them over the Switch's as the game loads them; the world prompts over people and
  things change too. The Options screen's drawing of the whole controller stays the
  Switch's. Empty (`-DD3_MOD_CONTROLLER_ICONS=`) keeps the Switch's buttons and layout.
  From PS4 data alone ([docs/PS4-ONLY.md](docs/PS4-ONLY.md)) nothing is drawn: the prompts
  use Blizzard's own pictures from the PS4's archives, the PS4's for PlayStation and the
  Xbox One's (unused on the PS4, named in the pack's `index.txt`) for Xbox.
- `-DD3_MOD_VENDOR=1`: Deckard Cain stands in New Tristram again, just up and to the
  left of the waypoint, in the story and in adventure mode, and trades. He sells custom
  legendary gems at their highest rank for 1,000,000 gold each. Each one is a copy of a
  real gem, keeping its look and power, with a new name and one more power: every so
  many kills while it is socketed in something you wear, you get a pylon's buff
  (Conduit Shard: Conduit every 10 kills; Shard of Power: Power every 25; Quickening
  Shard: Speed every 10). The gems are added to the game's item table as it loads, so
  they are saved with the hero; a hero holding one needs this mod on to load. Add gems
  in the table at the top of `src/mods/vendor.cpp`. Turn it off with `-DD3_MOD_VENDOR=`.
- `-DD3_MOD_PVP=1`: what 1.0's PvP arena script did, which 2.7.7 still has the data for but
  no longer ships (`GLOBALSNO_SCRIPT_PVPARENA` is empty). In a team deathmatch
  (`D3_GAME_TYPE=tdm`, below) the announcer's callout conversations play for the match's
  start, the countdown, "go", one minute left, first kill, kill streaks of 3, 5, 7 and 10
  and the result. At the end each hero is paid from the experience table's PvP rows: a
  level-1 win is 300 gold, 270 experience, 400 Renown (PvP experience) and 27 arena tokens.
  The pregame rules and the result show as the game's centre text, since the console
  client has none of the PC's PvP screens, and the round's "new round" banner gets the text
  2.7.7 lost. Griffyth the Warmaster, 1.0.7's PvP merchant, stands outside the Slaughtered
  Calf Inn in New Tristram (beside the barkeep when the town has its people, otherwise
  under the inn's sign). Talking to him with 100 tokens (the price 2.7.7's global
  definitions still hold) trades them for a roll of his own treasure class,
  `PvPVendor_TokenRedemption`, dropped at his feet. The tokens are taken only if the roll
  made something. Tokens are saved with the account and Renown with the hero, in the
  game's own save lists. `D3_PVP_TRACE=1` logs what the mod does. For tests,
  `D3_PVP_TOKENS=<n>` gives the hero n tokens, `D3_PVP_WARP=1` takes the hero to Griffyth
  and `D3_PVP_TRADE=<n>` talks to him n times. `src/mods/pvp.cpp`; turn it off with
  `-DD3_MOD_PVP=`.
- `D3_MOD_LAN` (on by default): LAN play. The game's Local Communication, made for
  Switch consoles near each other, works between copies of the game on one network or a
  VPN: every player picks Network Settings > Local Communication, and the others find the
  host under View Players Nearby (R in the pause menu) and join their party, up to four
  players. Switch builds and PS4-only builds cannot play together; each lists only games
  of its own kind. Allow the game through the firewall on private networks; when broadcasts
  do not reach the host, `D3_LDN_PEERS=<address>` names it. For trusted networks only: the
  game's traffic is encrypted, finding and joining games is not. How to play, the settings,
  how it works and how its messages are checked are in [docs/LAN-COOP.md](docs/LAN-COOP.md).
  `src/nn/ldn/ldn.cpp`, tested by `tools/test_ldn.cpp`; the Picture page's LAN co-op row
  turns it off at the next start, as does `-DD3_MOD_LAN=` (or `0`) when configuring, and
  Local Communication then reports that it is unavailable.
- `-DD3_MOD_EXCLUSIVES=1`: the two Reaper of Souls extras that were PlayStation's alone,
  which the Switch's files still hold. The Last of Us rift: the Nephalem Rift tables list
  a population of the infected (Stalkers, Clickers and Bloaters, with their spore clouds
  and weather) on many tilesets, marked PlayStation only, and the game skips it; with the
  mod it is rolled at its own weight, as on PlayStation (4 of 151 floors in a test).
  Greater Rifts never had it. Guise of the Colossi: the transmog plan
  `X1_PromoTransmogPlan_03` (Shadow of the Colossus's six pieces) is in the item table but
  no Switch reward gives it; the mod unlocks its appearances when a hero joins a game.
  `src/mods/exclusives.cpp`; turn it off with `-DD3_MOD_EXCLUSIVES=`.
- `-DD3_MOD_CORRUPT=1`: Kanai's Cube gains a last page, Corrupt Legendary: 1 legendary
  item, 25 Death's Breath, 5 Forgotten Souls and 1 Corrupted Angel Flesh. The item gains
  a hidden affix holding one boss skill, picked at random from 27 (Diablo, Belial,
  Azmodan, Zoltun Kulle, Izual, Maghda, the Skeleton King, Siegebreaker, Malthael,
  Urzael, the Spider Queen and Adria), and the tooltip names it. While it is worn, each
  hit has a chance (15%, scaled by the skill's proc coefficient; at most once every 1.5
  seconds per item) to cast that skill from the hero. Corrupting the item again rerolls
  the skill. A hero holding a corrupted item needs this mod on to load. The skills are
  listed at the top of `src/mods/corrupt.cpp`. Turn it off with `-DD3_MOD_CORRUPT=`.
- `-DD3_MOD_LOAD_WORLD=X1_TEST_ChallengeTestWorld`: skip the menus and start in a
  developer test world that ships with the game but can't be reached in normal play
  (`X1_TEST_ChallengeTestWorld`, or `Axe FlatWorld`, a flat test map; any world's SNO
  name works). The game's own developer loader makes a throwaway account and hero for it,
  so your heroes are not loaded or changed. `D3_LOAD_WORLD=<name>` overrides it when
  starting the game (empty for the menus). `PvP_Duel_Small` is the PvP dueling world, a
  foggy graveyard and ruined village the Switch never sends you to. `D3_SCENE_SWAP=245724:345754`
  with `X1_TEST_ChallengeTestWorld` replaces that world's one scene with an unused test
  scene: `345754` is `x1_westm_Monster_Affix_Test`, a Westmarch courtyard on a cliff, and
  `121112` is `Test_EventLeavingLevelArea`, a bare test floor. The game's file list leaves
  both scenes out, so the mod adds them when the list is read. `D3_SUBSCENE=<n>` is
  the `-subscenes` option of Blizzard's PC builds, which the release still honours but
  never sets: each scene cluster of a random dungeon takes its sub-scene variant `<n>`
  (the rooms and set pieces placed in it) instead of a random one. Clusters with fewer
  variants pick at random as usual; the release would leave them empty.
  Local PvP: `D3_GAME_TYPE=tdm` starts the world as 1.0's team deathmatch, a game type
  2.7.7 still has but never offers: heroes are split into two teams, a pregame countdown
  leads to a ten-minute round, each kill scores for the killer's team, and the first to
  300 or the higher score at time wins. `D3_PLAYERS=<2-4>` starts that many local heroes,
  one per controller, and `D3_CLASS=monk` (or `dh`, `barb`, `wiz`, `wd`, `crusader`,
  `necro`) makes them all that class; they start with nothing equipped, so a Monk, who
  needs no weapon, can fight at once. For example
  `D3_LOAD_WORLD=PvP_Duel_Small D3_GAME_TYPE=tdm D3_PLAYERS=2 D3_CLASS=monk` with two
  controllers. `D3_EXTRA_PADS=1` shows a second controller that presses nothing, to try it
  with one, and `D3_PVP_LOG=1` prints the match's state every five seconds. 2.7.7 lacks
  some of 1.0's PvP data, so the mod builds health bars from the normal template, and the
  countdown's freeze and the round end's buffs are skipped (their powers are gone). The
  players share one screen and camera. `src/mods/dev.cpp`; turn it off with
  `-DD3_MOD_LOAD_WORLD=`.
- `-DD3_MOD_BLIZZCON=1`: the BlizzCon show-floor demo, as `-blizzcon` starts it: an
  offline party of level-70 demo heroes, and Continue goes straight into a Greater Rift.
  Your own heroes are not changed (the game's settings file may be). The demo's title
  screen loaded fewer UI files than 2.7.7's game screens need, so the mod loads the usual
  set. Turn it off with `-DD3_MOD_BLIZZCON=`.
- `-DD3_MOD_DEV_TOOLS=1`: hotkeys for views Blizzard's developers used, which the game
  still draws once switched on. F5 cuts to a fixed camera looking at the hero from the
  front, for screenshots (the game's own, unsent, screenshot view); F5 again goes back.
  F6 shows the name of what the primary skill would hit at the top of the screen (the
  release build has no names, so it shows a code). F7 shows the left stick's position,
  magnitude and dead zone. The Mods menu (F8 or L3 + R3, with or without this mod) is the designer
  menu, a developer menu whose layout, screen and button code the release still has: Character, Quest, Game, Console, Quick
  Options and Music pages. Its entry lists and every command they ran were dropped, so
  the entries are new: with `D3_MOD_CHEATS` they run cheats-page commands (level 70,
  +100 paragon, gold, the cube, caches, spawning Rime), and the quick options switch the
  F5-F7 views. The Quest page (locations, bosses, quest steps) and the Music page fill
  themselves from game data as the original did, but what they ran was a developer
  console command, which this build does not have, so choosing one only logs it.
  F9 is a free camera: it starts where the game's camera is, and the controller then
  flies it instead of moving the hero. The left stick (WASD) moves along the view and
  sideways, the right stick (IJKL) turns, R or ZR (2, 4) rises, L or ZL (1, 3) sinks, and
  holding A (Space) goes four times as fast. F9 again gives the controller back and
  returns to the normal camera. The hero stays where they are, and only what the game
  has loaded around them is drawn, so far away there is nothing to see, unless the Cheats
  tab's "Keep the whole map running" game rule (`KEEP_ALL_SCENES_ACTIVE`) is on: then
  every scene of the world is loaded (a big world takes up to a minute) and the camera
  can see all of it. It is the game's static camera view, moved every frame.
  `D3_FREECAM_CENTER=<distance>,<degrees down>[,<yaw>[,<degrees a second>]]` starts it
  looking at the middle of the world (a negative distance is times the world's width),
  circling it with a speed, for flybys; `D3_FREECAM_NOFOG=1` turns the fog off, and
  `D3_FULLBRIGHT=1` lights the whole world from above, as dungeons draw black away from
  the hero.
  The free camera is also a photo mode. X (E) hides the HUD, Plus (Tab) pauses the game,
  up and down on the d-pad (arrow keys) zoom by narrowing or widening the field of view,
  left or right switches a grayscale filter, and holding B (Escape) slows the camera for
  small moves. Y (Q) takes a photo three times the window's size each way (4800x2700 at
  the usual 1600x900): the game's own tiled-screenshot setting, left from Blizzard's PC
  tools, draws one ninth of the view per frame and the tiles are stitched together.
  Minus (Backspace) takes a map: the area around where the camera looks, straight down
  with no perspective, square to the world, one tile per frame, brightened so the layout
  reads. The game pauses and the HUD hides while either is taken (a few seconds), and the
  edge-darkening colour pass is left out so the tiles meet cleanly. Pictures go to
  `~/Pictures/Diablo III` (`D3_PHOTO_DIR` to change it). `D3_PHOTO_TILES` (3) sets the
  photo's size, `D3_MAP_SIZE` (360) and `D3_MAP_TILE` (60) the map's width and the width of
  one tile in world units (the hero is about 2 tall), `D3_MAP_HEIGHT` (120) how far above
  the hero the map camera sits, and `D3_MAP_GAMMA` (55, in percent; 100 for none) how much
  the map is brightened. A whole town fits in about `D3_MAP_SIZE=700`, and
  `D3_MAP_SIZE=world` maps every scene of the world (`<width>x<height>` gives another
  shape). Only what the game has loaded is in a map, which in towns is all of it; with the
  whole map running it is the whole world. `D3_PHOTO_MAX` (16384) caps the picture's
  longer side.
  `src/mods/dev.cpp`, `src/mods/designer_menu.inc`; turn it off with `-DD3_MOD_DEV_TOOLS=`.
- Test items: with the cheats on, the Cheats tab's item picker also lists the items
  Blizzard marked test-only or art-test (`ThorTest_Mojo`, `Sword_1H_PvP_70`,
  `Art_Test_Bow_1`, the 4v4 PvP amulets and about 400 more; choose "All items", as
  they have no rarity). Most have no in-game name.
- `-DD3_MOD_LOOSE_FILES=1`: game data files are read from `loose/` in the save folder
  (or the folder `D3_SNO_DIR` names) before the game's archives. A file there is found by
  its group's folder and SNO number (`Worlds/102100.wrl`, `Scene/100826.scn`) and replaces
  the game's copy; a copy in a folder named for the game's language
  (`Font/enUS/72350.fnt`) is taken first, for files whose localized copies share a number; one with a new number is added to the game's file list when the
  folder's `index.txt` names it (`<group> <SNO> <name>` per line). With the mod on,
  `D3_LOAD_WORLD=<world name>` starts the game in a world, and `D3_DUMP_TYPES=<file>`
  writes the game's type descriptors as JSON and quits (for `tools/port10`);
  `D3_LOOSE_LOG=1` prints each file the game opens from the folder. Cutscenes are found
  by their path in the archives (`Data_D3/Locale/enUS/Cutscenes/<name>.ogv`), as the PS4
  pack writes them.
  `src/mods/loose_files.cpp`; turn it off with `-DD3_MOD_LOOSE_FILES=`.

### 1.0 arenas

Diablo III's 1.0 PC release (2012) had PvP arenas the later game dropped. Their scenes,
models, collision, marker sets, textures, materials, lights, particles, weather and some
scenery actors are still on the 1.0 discs, and `tools/port10` converts
them to 2.7.7's layouts so the Loose Files mod can load them. Nothing of either game is in
this repository: the conversion reads your own copies, and its results stay in `build/`
and your save folder. Never commit them.

Four other 1.0 worlds that 2.7.7 lacks are ported the same way:

- `PVP_TrainingInn`: 1.0's PvP practice room, the Tristram inn with its barkeep, an
  artisan, a stash, six team starts and three level-60 training dummies.
- `PVP_TrainingGround`: a flat test field with a stash, three artisans and dummies of
  levels 5, 10 and 40.
- `a4dun_Spire_Diablo_TauntRealm`: Diablo's Taunt Realm, a four-tile Shadow Realm space
  in the Spire with Bile Crawler spawners and a Mallet Lord. 1.0 times it to a step of
  the Heaven_CorruptedArch quest, but nothing in its data sends heroes there.
- `Tod_LoadScreen`: the ruined cathedral room 1.0's title screen showed
  (`trDun_StartScreen`): a sarcophagus on a dais, stairs and a columned hall, lit and
  textured. 2.7.7 has neither the scene nor its model and collision. The 1.0 world of that
  name is the load screen's and does not place this scene; pairing the two is the porter's.
  It was only ever a backdrop: its navmesh is one flat floor, so the walls do not stop a
  hero, and there is nothing to do in it but look.

The training rooms keep the dueling world's rules and are left out of Nek's rotation (start
them with `D3_LOAD_WORLD` or the arenas tab's Play). The Taunt Realm and the title-screen
cathedral are built without the dueling flag and world script, with 2.7.7's Shadow Realm
and cathedral level areas. 2.7.7 has no
dummies of levels 5, 10 or 60, so those are its level-40 dummy, and the Taunt Realm's unique
Mallet Lord (gone from 2.7.7) is a normal one (`STANDINS` in `port10.py`).

The 1.0.x patches (to 1.0.7, build 14633) revised some arenas and added three. With the
patch archives in `build/D3C1.0/d3-update107us` (`base/`, `enUS/`, `Win/`, `Updates/`),
`port10.py update` applies them to the disc's files (`mpq.py`: the archives' encrypted
tables, zlib, bzip2 and LZMA sectors, and the bsdiff deltas, checked against their MD5s)
and keeps the 2,647 files whose contents change in `build/port10/update/`. From then on
`port` uses those versions; delete that folder to port the disc's again.

- Revised: `PvP_Keep_Arena` gets a fully textured forge model (the disc's is a grey box,
  so with the update it joins Nek's rotation), a new navmesh and collision, and 132
  markers with eight team starts. `PvP_Cald_Swr_Ver2`, `PvP_Neph_Arena` and
  `PvP_caOut_Arena_01` get new lighting, team starts and dressing.
- Added: `PvP_LeoricsGarden_Arena` (Leoric's manor gardens, 20 starts),
  `PvP_Zolt_Small_Arena` (Zoltun Kulle's halls, sand walls and torches, 20 starts), both
  in Nek's rotation, and `PvP_Duel_Box`, an untextured developer room with twelve duel
  destinations (left out). 1.0.7's `PvP_Duel_Small` and `PvP_Duel_Small_Multi` are not
  ported: 2.7.7 ships a world and tiles with those names.
- The patches' collision files are a later format (version 21: vertices as four floats
  around the mesh's centre, triangles as seven shorts); `convert.py` reads both. Zolt
  Small names a collision file (236090) the patches do not contain, so it has none. The
  new arena ambiences (241771 to 241773) are not in 2.7.7, so those arenas keep the
  template's, and the steam vents (`Pvp_SteamVents_Base`) and duel portal are dropped.
  The original Zoltun Kulle Arena, which 1.0.7 deleted, still comes from the disc.

You need: the 1.0 discs' contents in `build/D3C1.0` (`Tome-1`, `Tome-2`, `Tome-3`, each
with `Diablo III/Data_D3/PC/MPQs/<archive>.MPQ/<group>/<file>` extracted, and the Mac
client `Diablo III.app` on the first), your 2.7.7 dump in `game/2.7.7`, a build with
`-DD3_MOD_LOOSE_FILES=1`, and the Unicorn emulator for Python. Homebrew's Python refuses
`pip install` outside a virtual environment, so put Unicorn in one where setup looks for
it:

```bash
python3 -m venv build/port10/venv
```

```bash
build/port10/venv/bin/python3 -m pip install unicorn
```

Then, or with the mods page's "1.0 arenas" tab:

```bash
python3 tools/port10/port10.py setup --d3 build/macos/d3
```

```bash
python3 tools/port10/port10.py port PvP_Neph_Arena
```

```bash
D3_LOAD_WORLD=PvP_Neph_Arena build/macos/d3
```

In a game, Nek the Brawler in New Tristram (2.7.7's brawling) sends heroes to the ported
arenas instead of his own dueling world, each in turn from a random one. `port` writes
`arenas.txt` in the loose folder: the arenas that look finished are in his rotation, the
unfinished ones (below) are not; `D3_DUEL_ARENA=<world name>` picks any arena and
`D3_DUEL_ARENA=off` keeps his world. Each arena's area is called by its own name rather
than the dueling world's "Scorched Chapel": 1.0's name, read from your disc's
`LevelAreaNames` at port time, for the four that had one (Maze, Octagon, Pillar, Stairs),
and a plain one (`ARENA_NAMES` in `port10.py`) for the rest. The arenas are built from that world, so they
keep its rules: dueling turns on as a hero arrives, heroes start at the arena's start
markers, and they leave by teleporting to town. With the Cheats mod, the `brawl` command
(`<save>/cheats/commands.txt`) warps the hero as Nek does.

`setup` reads both versions' type tables (1.0's by running the 1.0 Mac client's start-up
code under Unicorn; 2.7.7's from the build), 2.7.7's file list and a few 2.7.7 files used
as templates into `build/port10/`. `port` converts an arena and every scene, model,
collision mesh, marker set, texture, material, light, particle effect, weather and
scenery actor it uses that 2.7.7 lacks, field by field from the two type tables, and builds a world for it from
2.7.7's dueling arena. `list` shows the 19 arenas (16 from the discs, 3 from the patches)
and the four other worlds;
`selftest` converts a marker set both versions ship and compares it with 2.7.7's copy.

What carries over and what does not:

- Models: 2.7.7 keeps vertices and indices outside the model's main block; 1.0's are
  moved there, unpacked. Collision trees are rebuilt from 1.0's triangles. Navmeshes are
  recompressed to 2.7.7's 16-bit form.
- Tiled arenas are laid out from their tiles' names, as 2.7.7's own Azmodan arena is
  (`E01_S02` style), or for PvP_Map2 by its grid (`x06_y04`, checked against where the
  tiles' walkable edges meet).
- The world keeps the 1.0 arena's environment: sky colour, post-processing, weather (its
  fog, colour correction and the lights that follow the player), ambient sound and
  reverb. Music 2.7.7 no longer has is converted with its sound bank, whose Ogg Vorbis
  samples are copied beside it (`SoundBank/<bank>/0000.ogg`), as 2.7.7 keeps its own:
  PvP_Neph_Arena plays 1.0's BlizzCon PvP track (`Music_A0_Blizzcon_PVP`). Only Ogg banks
  convert; 2.7.7 reads its other kinds from FMOD sample banks. The game opens sound files
  by path, through a callback that reads only its archives, so the mod's FMOD stand-in
  reads the folder's copies itself. An arena whose weather is
  1.0's `NoWeather` placeholder (PvP_Crypt_Arena_02, PvP_Garden_Arena) keeps the
  template's instead: NoWeather has no sun, and 2.7.7 lights a scene from its weather's
  sun, using the baked lightmap only as its shadow.
- Actors 2.7.7 no longer has are converted when they are scenery or an effect with only a
  model (`ACTORS` in `port10.py`): PvP_Map2's grey-box walls and buildings, the caOut
  arena's coals and the waypoint pieces in caOut and the sewer. Markers naming the others
  are dropped, and `port` lists them: the health-globe spawner (2.7.7 has no PvP one; its
  `PVP_HealingWell` is a placeholder with a Demon Hunter sentry's model), Keep's steam vents (they need animation sets), a
  barricade in each crypt and PVP_Pillar_01's test pressure plates (gizmos).
- Every ported world's start markers are given start-location numbers 2.7.7 names, as the
  game records only those as entrances and otherwise starts a hero at an arbitrary spot
  (the title-screen cathedral's start was numbered 170, which put heroes outside the room).
- Start markers become entrances 2.7.7's brawling can use: each gets a start-location
  number 2.7.7 knows, once per arena. Several 1.0 arenas number theirs 0 (the town's),
  repeat one or leave it out; those get free `PVP_Neutral_SpawnLocation` numbers. The mod
  also keeps the game from reading past an empty list when no entrance qualifies
  (PvP_Map2 has one start).
- Textures the arenas have that 2.7.7 lacks (PvP_Map2's and PvP_Octagon_Arena_01's main
  textures, the tiles' masks and baked lightmaps) are converted: DXT1, DXT3 and DXT5 with
  one face, including those whose first level is above 0 (they still store every level).
  1.0 stores each level's blocks split into planes (DXT1: all the colour
  endpoints, then all the selectors), which are put back together, as the 1.0 client does
  when it loads them; the levels are then tiled for the Switch's GPU and packaged as the
  NVN texture packages 2.7.7 loads. 1.0's colour lookup tables (uncompressed 512x512, 8x8
  tiles of 64x64) become 2.7.7's 64x64x64 volumes; `a2dun_zolt_color_A`, which both
  versions ship, converts to a byte-identical copy of 2.7.7's. Each scene's minimap
  texture (`mmap_<scene>`, found by name) is converted too. Other formats are listed by
  `port` as not converted.
- Seen in the game: all 16 load, draw and are lit by their own weather. Butcher, the
  sewer, caOut, Neph, both Zolt arenas, both crypts and the Maze look finished. Some were
  unfinished in 1.0 and look it: PvP_CraterST_Arena's ground, PvP_Garden_Arena,
  PvP_Keep_Arena, PVP_Pillar_01, PvP_Stairs_Arena_01 and PvP_Octagon_Arena_01 are grey boxes (untextured or
  placeholder materials in the 1.0 files), and Keep's own weather (a3Dun_Keep_A_Forge_PVP)
  has no sun, so it is very dark (1.0.7's Keep, above, is textured and uses the forge's
  weather). The seven arenas from the update load and draw as well. Map2, Maze, Octagon, Pillar and Stairs have no minimap:
  1.0 ships none for them. Players start where the 1.0 start markers put them, near the
  arena's corners. Nek sends heroes into each of the 16 without trouble. The converted
  actors load (caOut's waypoint bases load their model near the start), but none has
  been seen on screen yet; Map2's walls stand in one far tile (x05_y07).

### PS4 pack

The PS4 release (Reaper of Souls - Ultimate Evil Edition, CUSA00242) ships larger copies of
many textures, sharper cutscenes and fonts with glyph sets for 1080 and 2160 lines. `tools/ps4/ps4pack.py` takes them from your own copy of
it and writes them where the Loose Files mod reads them, so a build with
`-DD3_MOD_LOOSE_FILES=1` uses them in place of the Switch's. Choose any of the four parts:

| Part | What | Size |
|---|---|---|
| `--textures` | The 17,517 textures the PS4 has larger, most at twice the width and height (1024x1024 where the Switch has 512x512) | 3.4 GB |
| `--video` | The cutscenes' picture at 1920x1080, in the 82 films where the Switch's is 1280x720 or 1280x544 | 5.6 GB (one language) |
| `--sound` | The cutscenes' 5.1 sound, in the 24 films where the Switch's is stereo | the films' sound |
| `--fonts` | The PS4's glyph sets for 1080 and 2160 lines, added to the game's five fonts (English, Spanish and French) | 154 MB |

```bash
python3 tools/ps4/ps4pack.py --ps4 /path/to/PS4 --textures --video --sound --fonts
```

`--ps4` is your PS4 copy: a folder holding the base game's and the update's folders side by
side (`/path/to/PS4/base_game` and `/path/to/PS4/update`, each with its `CPKs/`), or one game
folder. The base game's archives are read first, then the update's replacements in its
`CPKs/` and its patches in `Update/CPKs/` (`Patch2_6_0` to `Patch2_7_7`, and the language's)
in version order, so with update 1.47 the pack is made from game 2.7.7, the Switch's version.
For two folders in different places, give `--ps4` twice, base game first. The counts here are
from the base game with update 1.47; the base game alone has fewer. The pack goes to `save/2.7.7/loose`, the Loose Files mod's folder;
`--out` names another (the one in `D3_SNO_DIR`, if you set it). `--locale` picks the
cutscenes' language (`enUS`, `esMX` or `frFR`). Run it again with other parts to change
your choice: the files of parts left out are deleted. `--remove` deletes everything the
pack wrote. It lists its files in `ps4pack.txt` in that folder and never touches the
others (the 1.0 arenas', say). Taking one part of a film without the other needs
`ffmpeg`; nothing else does. Nothing from either game goes into this repository.

The mods page has it under Display as "PS4 pack": tick the parts, give the PS4 folder
(or put your copy in `game/ps4`) and build. The same as CMake options:
`-DD3_PS4_PACK=Textures,Video,Sound,Fonts` (any of the four) and `-DD3_PS4_DIR=/path/to/PS4`.
The build then runs the tool into its save folder's `loose/` whenever the choice changes,
turns the Loose Files mod on, and removes the pack when `D3_PS4_PACK` is set back to empty.
The tool needs Python's numpy (`python3 -m pip install -r requirements.txt`).

What the PS4 data holds, and what the pack leaves out:

- Textures: the PS4's have the same definitions as the Switch's, with a bare mip chain in
  place of the Switch's NVN package, each level in 8x8-block tiles (Morton order inside).
  The pack keeps the Switch's definition and writes the PS4's levels as an NVN package. The
  Switch's usually have one level fewer and match the PS4's below it (a mean colour
  difference of about 1/255). Each texture's 64-pixel level is compared with the Switch's
  first, and the 144 that differ are left out (baked lighting masks, mostly). Uncompressed
  textures (B,G,R,A on the PS4, in 8x8-pixel tiles) are converted too. Cube maps are left
  out (19 small lighting maps: only the first face of a PS4 cube map is a plain image), and
  one 8-bit texture whose picture differs (178 in all).
- Fonts: each font holds sets of ready-made glyphs, one per display height. The Switch's
  are for 720 and 900 lines, so the render-size mod (`D3_MOD_RENDER_SIZE`) makes the game
  use the 900-line set at any height. The PS4's are for 1080 and 2160 lines. The pack keeps
  the Switch's sets and adds the PS4's (their atlases untiled as the textures are, their
  point sizes merged in size order), and with the Fonts part chosen the build lets the game
  pick the set for its height. The fonts' localized copies share one SNO number, so the
  pack writes one per language as `Font/<locale>/<sno>.fnt`, which the Loose Files mod
  takes before `Font/<sno>.fnt`; other languages keep the Switch's fonts. The PS4's sets
  lack the Polish, Cyrillic and Japanese characters the Switch's base fonts carry, so a
  name in those letters shows them only at 900 lines and below.
- Cutscenes: both use Theora video with Vorbis sound. The PS4 has none for the
  Necromancer or the Diablo 1 event in the base game; update 1.47 adds them, so every
  Switch film has a PS4 copy. 15 are no better (the same size on both). Acts II to IV's
  first interstitials have two more sound tracks on the Switch, which no hero hears; the
  pack keeps them.
- Not in the pack: models (the same polygon counts in a sample of 146), sound effects (the
  PS4's are ATRAC9 at about half the Switch's bit rate), music (the same files), and the
  PS4's Spanish and French text and voices.

Seen in the game (macOS, 2560x1440): the larger textures load and draw (wood, plants and
ground are sharper; the difference is clearest close up with the free camera), the HUD and
the controller-button pictures are unchanged, and the Act I cinematic plays at 1080p from
the pack. With the Fonts part at 2560x1440 the title screen's text is drawn from the PS4's
1080-line set (cleanly; about as sharp as the 900-line set at that size). Not checked: text at
2160 lines, the uncompressed textures in the game, frame rate and memory with the larger textures, the Windows build,
and the sound of the remuxed films (they decode cleanly and one plays in the game).

## Measuring progress

```sh
python3 tools/compile_probe.py
```

reports how many of the decomp's source files the host compiler accepts, and the
most common reasons for the rest. To compile everything and count what is still
missing at link time:

```sh
cmake --build build/macos --target d3_decomp -- -k 0
python3 tools/link_probe.py
```

## Licence

The code in this repository is under the [GNU General Public License](LICENSE), version 3
or (at your option) any later version (GPL-3.0-or-later). Anyone who shares a build, or
code made from this repository, must share its source under the same terms. Versions up
to commit 806f856 were released under the MIT licence, and copies taken from those stay
under it.

The licence covers only what is written here. It grants nothing for the game, its data,
the decompiled source in NSDiablo3Decomp, or anything from Nintendo's SDK. The Switch GPU
instruction table in `src/shader/` comes from envytools and keeps its own MIT licence
(`src/shader/LICENSE-envytools`). NSDiablo3Decomp's own tooling stays under MIT, which the
GPL allows this repository to build with.

# Running from a PS4 copy alone

This guide builds and runs the game from your own copy of the PS4 release (Reaper of Souls -
Ultimate Evil Edition, `CUSA00242`, base game plus its update to game version 2.7.7, or 2.7.6 with update 1.46), with
no Switch files at all: no Switch executable, RomFS or debug file. The code is still the
decomp of the Switch's 2.7.7 program. The PS4's data is converted on your machine so that
program can read it.

This route is **experimental** (the "desktop v1" profile, `D3_NO_SWITCH`). Use it with a new,
empty save folder. It never imports Switch, PS4 or earlier NSD3Recomp saves.

With the 2.7.7 update, the build uses the game's own save and message formats, read from your
copy's `eboot.bin` (below): its saves are laid out as the console's, and its LAN games are the
Switch builds' kind, so the two can play together. Saves made by an earlier PS4-only build
(the renumbered "desktop v1" format) are upgraded once when the game starts; the old files are
kept in `desktop-v1-backup` in the save folder. Without the update (a base 1.0x copy), the
build keeps the desktop v1 format.

If you also have the Switch dump, the main [README](../README.md) setup is the better-tested
route. Its optional [PS4 pack](MODS.md#ps4-pack) adds the PS4's larger textures,
films and fonts on top of the Switch data.

## Ground rules

- Nothing from the game goes into either repository. Everything below writes into folders
  you choose; keep them outside the checkouts (or in their ignored `build/`, `game/` and
  `save/` folders), and never commit, upload or share them.
- Only the game's archives (`.cpk`) are read, plus a few tables the staging tool finds by
  their SHA-256 in the update's `eboot.bin` as it is stored (no decryption): text colours,
  error voice lines, actor effects, and the game's save and message formats (its protobuf
  descriptors and saved-attribute tables). Only the hashes are in the repositories. Never
  decrypt the PS4's executable or open its modules (`sce_module`). Some archive chunks
  are coded with the game's own XOR scheme, which the game undoes itself when it runs; the
  tools read those the same way.
- This project does not explain how to copy a game off a PS4, and gives out no keys. Use
  your own copy.

## What you need

- **Your PS4 copy's game folders**: the base game and the update, each holding a `CPKs/`
  folder (the update also has `Update/CPKs/`). Side by side in one folder works:

  ```
  /path/to/PS4/
    base_game/CPKs/...
    update/CPKs/...   update/Update/CPKs/...
  ```

  About 34 GB.
- **Space**: about 16 GB for the converted pack, plus build folders. The sound and voices are
  read from your copy, so keep it where it is.
- **A Mac** (the Metal renderer): install CMake 3.24+, Ninja, the Xcode command line tools,
  SDL2 and LLVM (`brew install cmake ninja sdl2 llvm`). Windows, with the Vulkan renderer, is
  [below](#on-windows-vulkan); Linux and the Steam Deck are in [LINUX.md](LINUX.md).
- **Python 3** with numpy: `python3 -m pip install -r requirements.txt` in this repository
  (`python -m pip ...` on Windows; if pip refuses, `requirements.txt` says how to use a private
  environment). The mods page checks for it before building.
- **protoc 2.6.0** for the game's protobuf bindings. Either use
  `bootstrap_game_data.py --build-protoc` (needs a C++ compiler and Make), or build it
  yourself and pass `--protoc`.
- **Both checkouts on their `dev` branches**: this repository, with
  [NSDiablo3Decomp](https://github.com/loremipsum1077/NSDiablo3Decomp) next to it
  (`../NSDiablo3Decomp`), or pointed at with `-DD3_DECOMP_DIR`.

## The easy way: the mods page

`python3 tools/mods.py` opens the mods page. Pick **Diablo III 2.7.7 from PS4 files only**,
set **Your PS4 copy** to the folder holding your base game and update (or put them in
`game/ps4`), choose mods, and press Build. It runs steps 1 to 7 below for you, skipping any
already done:

- the game folder in `game/ps4only/game`, and the decomp's generated inputs in a worktree of
  your decomp checkout at `build/ps4only-decomp` (so your Switch setup is left alone);
- a first build in `build/ps4only`, which writes the data layouts;
- the shader translator (it downloads shadPS4 and SPIRV-Cross into `extern/reference/ps4/`
  once);
- the pack in `game/ps4only/pack`, or the folder named in **Converted files**;
- the shader translations in `game/ps4only/shaders`, and the final build, with saves in
  `save/ps4only`.

The first build takes an hour or more and about 16 GB. On Windows
see [below](#on-windows-vulkan) for links and glslangValidator. Play starts the game from
the same page. The steps below are what it does, for doing them by hand.

The paths below are placeholders. Run each command from the repository named before it.

## 1. A game folder from the PS4's archives

```sh
# in NSD3Recomp
python3 tools/ps4/ps4game.py --ps4 /path/to/PS4 --out /path/to/ps4game
```

This makes `/path/to/ps4game/romfs/CPKs` and `romfs/Update/CPKs` as symbolic links to your
archives (nothing is copied), with each base archive replaced by the update's copy where
there is one. The folder is named `romfs` only because that is where the game looks; it holds
nothing of the Switch's. This is the build's `D3_GAME_DIR`.

## 2. The decomp's generated inputs, from PS4 metadata

The decomp needs some tables, SNO lists and protobuf bindings that are normally generated
from the Switch executable. On this route they are generated from metadata in the PS4's
archives instead.

```sh
# in NSD3Recomp: copy the metadata the generator reads into an empty private folder
python3 tools/stage_desktop_metadata.py --ps4 /path/to/PS4/base_game --ps4 /path/to/PS4/update \
    --out /path/to/ps4metadata

# in NSDiablo3Decomp: generate everything from it
python3 tools/bootstrap_game_data.py --no-switch /path/to/ps4metadata --build-protoc
```

The generator stops with an error if anything it needs is missing; don't work around that
with files made from a Switch dump. It writes into the decomp's ignored generated folders.
See the decomp's AGENTS.md, **Experimental desktop v1 bootstrap**, for previewing one
component at a time.

## 3. A first build, to read the game's data layouts

The pack converter needs the layouts of 2.7.7's data files, which a build writes out and
then quits. Configure without a pack for now, in a build folder of its own, with a new save
folder:

```sh
# in NSD3Recomp
cmake -S . -B build/ps4only -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DD3_NO_SWITCH=ON -DD3_SIZE_HINTS= -DD3_MOD_LOOSE_FILES=1 \
    -DD3_GAME_DIR=/path/to/ps4game -DD3_SAVE_DIR=/path/to/new-save
cmake --build build/ps4only
D3_DUMP_TYPES=/path/to/types277.json ./build/ps4only/d3
```

The program writes `types277.json` and exits once the game's file list is read.

## 4. The shader translator

The PS4's shader programs (GCN code) are translated to Metal with shadPS4's shader
recompiler and SPIRV-Cross. Check both out into the ignored `extern/reference/ps4/` folder.
These are the versions that were tested:

```sh
# in NSD3Recomp
git clone https://github.com/shadps4-emu/shadPS4 extern/reference/ps4/shadPS4
git -C extern/reference/ps4/shadPS4 checkout 8317cf44e0ac0a8f2bcde36f369ede568a1bc5a1
git -C extern/reference/ps4/shadPS4 submodule update --init externals/sirit externals/fmt \
    externals/ext-boost externals/magic_enum externals/half externals/robin-map externals/xbyak
git clone https://github.com/KhronosGroup/SPIRV-Cross extern/reference/ps4/SPIRV-Cross
git -C extern/reference/ps4/SPIRV-Cross checkout 8c854b7768200b55b4e78899c316cde37f598e96

cmake -S tools/ps4shader -B build/ps4shader -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/ps4shader
```

This builds `build/ps4shader/ps4shader` (the translator) and, on macOS,
`build/ps4shader/mtlcheck` (compiles Metal translations to check them).

## 5. The pack

The pack converts the PS4's textures, fonts, string lists, UI layouts, materials, particles,
models and shader files into the forms the game reads. The sound banks are not converted: the
game reads them from the PS4's archives and decodes their ATRAC9 itself
(`src/audio/atrac9_bank.cpp`, with LibAtrac9), in every language the copy has. Give it a new,
empty folder:

```sh
# in NSD3Recomp
python3 tools/ps4/ps4pack.py --no-switch --ps4 /path/to/PS4 --out /path/to/ps4pack \
    --all-textures --fonts --strings --ui --materials --particles --models \
    --shaders /path/to/ps4programs --types /path/to/types277.json
```

This takes about 15 minutes and writes about 16 GB. The shaders part also writes each
PS4 shader program to `/path/to/ps4programs`: a `.gnm` and a `.plan` (its layout) per
program, plus the hand-written FXAA and gamma-correction shaders as `.metal` (and as `.frag`
with a `.vk` file for the Vulkan renderer, compiled to `.spv` when `glslangValidator` is on
`PATH` or in `D3_GLSLANG`).
The pack's `index.txt` names files the game's own file list leaves out (the Xbox One button
pictures), so the game can find them. A pack made before it existed gets it from a quick
`ps4pack.py --no-switch --ps4 /path/to/PS4 --out /path/to/ps4pack --index` (the mods page
runs that itself).
`ps4pack.txt` in the pack lists everything it wrote; the build checks it for the
`#pack<TAB>no-switch` line, which a complete `--no-switch` run writes. A later run with only
some parts rewrites just those parts. `--remove` deletes the pack's files, and `--drop PART`
one part's (the mods page and the setup run `--drop soundbanks` on a pack an older version
made, which had the sound decoded to PCM: about 16 GB, and 10 GB for each other language).

`--locale` picks the cutscene language (`enUS`, the default, `esMX` or `frFR`).
`--soundbanks` still decodes the sound banks to PCM with ffmpeg, which the game no longer
needs.

## 6. Translate the shaders

```sh
# in NSD3Recomp
mkdir -p /path/to/ps4metal
./build/ps4shader/ps4shader /path/to/ps4metal /path/to/ps4programs/*.gnm
cp /path/to/ps4programs/*.metal /path/to/ps4metal/
./build/ps4shader/mtlcheck /path/to/ps4metal/*.metal
```

Expect all 1,399 programs to translate ("1399 ok, 0 failed") and every `.metal` to compile.
The renderer loads each one by name on the first draw that needs it. The translator also
writes each program for the Vulkan renderer (`.spv` and `.vk`), which the Metal renderer
ignores.

## 7. Build and play

Configure the same build again, now with the pack and the translated shaders:

```sh
# in NSD3Recomp
cmake -S . -B build/ps4only -DD3_SNO_DIR=/path/to/ps4pack -DD3_PS4_SHADERS=/path/to/ps4metal
cmake --build build/ps4only
./build/ps4only/d3
```

Both can be overridden when running, with the `D3_SNO_DIR` and `D3_PS4_SHADERS` environment
variables. CMake refuses a pack whose `ps4pack.txt` lacks the `no-switch` line. This profile
renders at 1920x1080 by default, the size the PS4's font sets are made for. A build folder
configured before `D3_NO_SWITCH` was set keeps its old size: pass
`-DD3_MOD_RENDER_SIZE=1920x1080` there.

From PS4 data the controls are the PS4's: Options pauses, and the touch pad (or Share) opens
the inventory. With an Xbox controller (or the Controller buttons mod set to Xbox) the button
prompts are Blizzard's own Xbox One pictures, which the PS4's archives hold unused: A, B, X,
Y, the bumpers, triggers and sticks, Menu for Options and View for the touch pad and Share.
With a PlayStation controller they are the PS4's. The controls screen's picture of the whole
controller stays the PS4's.

## On Windows (Vulkan)

The Windows build draws with the Vulkan renderer, which reads the same translations: each
program's `.spv` (SPIR-V) and `.vk` (what to bind). Steps 1, 2, 3, 5 and 7 are the same, run
from a Windows shell with `python` in place of `python3`, and with:

- **The Windows build**: the `windows` CMake preset (llvm-mingw's clang), SDL2, the Vulkan
  headers, and a GPU driver with Vulkan 1.3. Add the options of steps 3 and 7 to its
  configure command.
- **Links**: `ps4game.py` makes symbolic links, which Windows allows only with Developer Mode
  on (Settings > System > For developers) or from an administrator's shell. Otherwise it makes
  hard links, which need the archives on the same drive as the game folder. Failing both, it
  lists each archive and where it goes in `ps4game-files.txt`, and the game reads them from where
  they are.
- **glslangValidator** (in the Vulkan SDK) on `PATH` when building the pack, for the two
  hand-written shaders. Without it the pack prints the command to compile each `.frag`.

The translator (step 4) can run on a Mac or Linux machine instead, and its output copied over:
the translations are the same files everywhere. To translate on Windows, build it with the
same llvm-mingw (it then translates the programs one at a time in one process). Then, in
step 6, copy the Vulkan files as well:

```sh
./build/ps4shader/ps4shader /path/to/ps4shaders /path/to/ps4programs/*.gnm
cp /path/to/ps4programs/*.spv /path/to/ps4programs/*.vk /path/to/ps4shaders/
```

`D3_PS4_SHADERS` names that folder, as on macOS. The GPU needs what the PS4 shaders use:
8-, 16- and 64-bit integers in shaders, 8- and 16-bit storage buffer access, draw parameters
and demote-to-helper-invocation. Current NVIDIA, AMD and Intel drivers have them all.

On a Mac, `-DD3_MAC_VULKAN=ON -DD3_VULKAN_INCLUDE=/opt/homebrew/include` builds the Vulkan
renderer instead of Metal, through MoltenVK (`brew install molten-vk vulkan-loader
vulkan-headers`; run with `SDL_VULKAN_LIBRARY=/opt/homebrew/lib/libvulkan.dylib`). This is
how the Vulkan path was tested.

## What has been checked

On macOS, from the PS4 data alone:

- The license prompt, title, menus and fonts.
- Starting a game from the title and reaching New Tristram with no shader stand-ins.
- Item tooltips, the inventory, Skills and Paragon pages, the quest tracker, lore messages
  and cutscene subtitles.
- FXAA.
- The Vulkan renderer through MoltenVK on macOS: the title screen and the game world (New
  Tristram's edge, with monsters, lighting and the HUD), every draw with a PS4 shader, and no
  errors from Khronos's validation layer.
- Leaving a game and starting another (shaders are reloaded after a game ends).

On Windows: the PS4-only route was built and run on a Windows machine, and it worked.

On Linux: ARM64 and x86-64 builds in an Ubuntu 24.04 container, drawing with Mesa's software Vulkan
driver, drew the first screens (the ARM64 one up to the title) with the PS4 shaders and Blizzard's Xbox One button pictures
([LINUX.md](LINUX.md)).

## Known gaps

- **Five rare effects**, now translated but never seen on screen: the Crusader's slash buff,
  three bloom particle shaders and the noisy-deform foliage.
- **186 textures stay out of the pack**, mostly small cube maps and sizes the converter does
  not expect.
- **Sound banks in FSB Vorbis stay silent**: their decoder setup comes from the executable.
  The pack's sound effects are PCM and play.
- **Not tested**:
  - Spanish and French.
  - The Quests page itself.
  - A real PS4 controller (only scripted input has been tested).
  - AMD and Intel drivers on Windows.
  - Seasons 20 and 22 beyond their Kanai's Cube settings.
  - The live Siegebreaker fight.

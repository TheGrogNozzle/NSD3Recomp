# Linux and the Steam Deck

The game builds for Linux (x86-64 or ARM64) with the `linux` CMake preset and draws with the
Vulkan renderer (`src/gfx/vulkan/`), the same one as on Windows. The Steam Deck is an
x86-64 Linux PC with an AMD GPU and Mesa's Vulkan driver (RADV), so it runs the Linux build;
nothing in the program is specific to the Deck.

Everything else is as on the other platforms: the game files come from your own copy
([INSTALL.md](INSTALL.md#getting-a-switch-copy), or [PS4-ONLY.md](PS4-ONLY.md) for a PS4
copy alone), and nothing from the game ever goes into git.

**To install and play from a PS4 copy, use the release instead:** its
`NSD3Recomp-<version>-linux-x64.tar.xz` carries every tool, asks for your folders and sets
up by itself, on desktop Linux and the Steam Deck alike. [INSTALL.md](INSTALL.md#linux) and
its [Steam Deck section](INSTALL.md#steam-deck) are the guide. The rest of this page is for
building from the source.

**Status: experimental.** See [What has been checked](#what-has-been-checked).

## What you need

- clang (with lld), CMake 3.24+, Ninja, Make, Python 3 with numpy
  (`requirements.txt`), SDL2's development files and the Vulkan headers.
- LLVM's static C++ library: the program links its own private copy (see `D3_LIBCXX_ROOT`
  in `CMakeLists.txt`). On Ubuntu and Debian it is `libc++-18-dev libc++abi-18-dev`.
- For the PS4 route: `glslangValidator` (glslang-tools).
- A GPU driver with Vulkan 1.3. For the PS4 shaders, also 8-, 16- and 64-bit integers,
  8- and 16-bit storage, draw parameters and demote-to-helper-invocation; Mesa's RADV
  (AMD, the Steam Deck included), ANV (Intel) and NVIDIA's driver have them.

On Ubuntu 24.04:

```sh
sudo apt install clang lld llvm libc++-18-dev libc++abi-18-dev cmake ninja-build make git \
    python3 python3-numpy libsdl2-dev libvulkan-dev glslang-tools spirv-tools
```

[tools/linux/Dockerfile](../tools/linux/Dockerfile) is the same list as a container image,
for building anywhere Docker or Podman runs (below).

## Building

The same steps as [BUILDING.md](BUILDING.md#the-easy-way) or PS4-ONLY.md, with the
`linux` preset:

```sh
cmake --preset linux
cmake --build build/linux
./build/linux/d3
```

`python3 tools/mods.py` (the mods page) works on Linux too and builds in `build/linux`.

### In a container

The image holds the tools only. Mount the two checkouts and your game folders at the same
paths inside as outside, so the paths CMake records stay right:

```sh
docker build --platform linux/amd64 -t nsd3recomp-linux tools/linux
docker run --rm -it --platform linux/amd64 \
    -v "$PWD/..:$PWD/.." -v /path/to/games:/path/to/games -w "$PWD" nsd3recomp-linux
```

and run the build commands inside. `--platform linux/amd64` makes an x86-64 program (the
Steam Deck's) on any machine, slowly on an ARM one; leave it out for the machine's own.

## The Steam Deck

SteamOS's system folders are read-only, so build either on another Linux machine (or in
the container above) and copy the result over, or on the Deck itself in **Desktop Mode**
with distrobox, which SteamOS includes:

```sh
distrobox create --name d3build --image ubuntu:24.04
distrobox enter d3build
# inside: the apt install line above, then build as usual (your home folder is shared)
```

### Gathering it into one folder

[tools/linux/bundle.py](../tools/linux/bundle.py) puts the program, a start script and,
if asked, copies of your game folders into one folder you can copy to the Deck (to its
internal storage or an ext4 card; not a FAT or exFAT card, which cannot hold the start
script's permissions or the game's symbolic links):

```sh
python3 tools/linux/bundle.py --build build/linux --out /path/to/d3-linux \
    --game /path/to/game --pack /path/to/pack --ps4-shaders /path/to/ps4shaders
```

`--game` is the folder the game reads (`D3_GAME_DIR`: `game/2.7.7` for the Switch route,
`game/ps4only/game` for the PS4 route); `--pack` and `--ps4-shaders` are the PS4 route's
converted files and translated shaders. Leave any of them out to point at them later. The
folder must be outside the repository.

`diablo3.sh` in that folder starts the game with those folders, a `save/` folder beside
them, and, when it has no terminal (started from Steam), what the game prints in
`save/log.txt`. A `D3_` setting already in the environment wins over the folder's.

The program needs only the system's C library (glibc 2.38 or newer when built on Ubuntu
24.04; `bundle.py` prints what it needs), SDL2 and a Vulkan driver, which SteamOS has.

### Gaming Mode

In Desktop Mode, open Steam, **Add a Game > Add a Non-Steam Game**, browse to
`diablo3.sh`, and add it. Its **Properties** can take launch options, for example:

```
D3_CONTROLLER_SCHEME=xbox %command%
```

- **Controls**: Steam Input shows the Deck's buttons to the game as an Xbox-style
  controller, so `auto` picks the Xbox scheme (and, with PS4 data, Blizzard's Xbox One
  button pictures). The right-hand face button is the Switch's A; see the README's
  [Controls](INSTALL.md#controls).
- **Screen**: the game opens full screen at its render size's shape: 1920x1080 leaves thin
  black bars on the Deck's 16:10 screen, 1920x1200 (16:10) fills it. The Switch's handheld text
  sizes suit the Deck's 7" screen.
- **Settings**: on a Deck (Steam's `SteamDeck=1`, or a Valve Jupiter/Galileo board) the game
  starts with MSAA and ambient occlusion off and FSR 1 and dynamic resolution on, unless chosen
  otherwise (src/host/mod_settings.cpp; `D3_STEAM_DECK=0` or `1` overrides the check).
- **Frame rate**: the game paces itself to 60 frames a second, or the Video page's frame cap
  (30, 40, 45 and up); the Deck's own frame-rate limiter (Steam's quick-access menu) can lower
  it further. Options > Video > Dynamic resolution draws the world smaller in busy fights to
  hold the cap ([INSTALL.md](INSTALL.md#smoother-busy-fights-on-the-deck)).

## What has been checked

- The Linux build compiles and links with Ubuntu 24.04's clang 18 and libc++ 18, for ARM64
  and x86-64, in the container above.
- The ARM64 build, run in the container with Mesa's software Vulkan driver (lavapipe) and
  a virtual display (Xvfb), from PS4 data alone: the autosave notice and the title screen
  are drawn with the PS4 shaders, Blizzard's Xbox One button pictures are picked, and it
  presents at 60 frames a second. With no sound device it runs silently, as it should.
- The x86-64 build (the Steam Deck's), run the same way under emulation: the same start-up,
  and the autosave notice drawn. It needs glibc 2.38, and every library it links (SDL2, the
  C library) is found.
- Earlier, an x86-64 build under WSL loaded the 2.7.7 data and played sound without a
  renderer.

Not yet checked: a real GPU on Linux, the Steam Deck itself, Gaming Mode, and the Deck's
controls.

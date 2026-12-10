# NSD3Recomp

<a href="https://recomplauncher.com/game/nsd3recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

**Diablo III: Eternal Collection, running natively on Windows, Linux, the Steam Deck and
Apple silicon Macs**, at its last update (2.7.7), with Android and iPhone/iPad builds in beta. It is rebuilt from the game's decompiled
source code ([NSDiablo3Decomp](https://github.com/loremipsum1077/NSDiablo3Decomp)), and you
play it from your own PS4 or Switch copy. Higher resolutions and frame rates, mouse and
keyboard, offline seasons and Challenge Rifts, LAN co-op, online servers you host yourself
and many more [mods](docs/MODS.md), all switched in the game's own Options menu.

> **Not affiliated with Blizzard Entertainment or Nintendo.** This is an unofficial
> fan project, not endorsed by either company. Diablo is a trademark of Blizzard
> Entertainment, Inc.; Nintendo Switch is a trademark of Nintendo. This repository
> contains no game data, game code or Nintendo SDK material. To use it you need
> your own legally obtained copy of Diablo III: Eternal Collection for Nintendo Switch,
> or of Reaper of Souls – Ultimate Evil Edition for PS4.

![PvP, a Challenge Rift, the chase camera and the Darkening of Tristram look](docs/images/showcase-headline.jpg)

## Play it

**You need your own copy of the game**, updated to 2.7.7. Either one works:

| Your copy | What to point the setup at |
|---|---|
| **PS4**: Reaper of Souls – Ultimate Evil Edition (`CUSA00242`, or the Brazilian `CUSA00243`, European `CUSA00433` or Polish and Russian `CUSA00434`) | Your dumped game folder and its update to 2.7.7 (PS4 update 1.47; 1.46, game 2.7.6, works too, without 2.7.7's last balance changes and fixes) |
| **Nintendo Switch**: Eternal Collection, updated to 2.7.7 | The folder you extracted it into (`exefs/` and `romfs/`), or a `.nup` ([how to get one](docs/INSTALL.md#getting-a-switch-copy)) |

Nothing from the game is downloaded or included: the setup builds the game on your computer
from your copy. This project never handles keys or decryption.

**The easy way: [RecompLauncher](https://recomplauncher.com/game/nsd3recomp).** Install
NSD3Recomp from it, pick your copy, press **Set Up**, then **Play**. It keeps the game up to
date too.

**Or download a [release](https://github.com/loremipsum1077/NSD3Recomp/releases)** for your
system, unpack it into a folder of its own and run its setup once (on Windows, double-click
`NSD3Recomp.exe` and a setup window asks for your copy):

| System | Download | Then |
|---|---|---|
| Windows 10 or 11 | `NSD3Recomp-<version>-windows-x64.zip` | double-click `NSD3Recomp.exe` and pick your copy in its setup window (or `NSD3Recomp.exe --prepare` with your folders) |
| Linux or the Steam Deck | `NSD3Recomp-<version>-linux-x64.tar.xz` (or the `.AppImage`) | start `NSD3Recomp.sh`; it asks for your copy |
| Mac with Apple silicon, macOS 14+ | `NSD3Recomp-<version>-macos-arm64.zip` | install Apple's Command Line Tools, then double-click `NSD3Recomp.command` |

**[docs/INSTALL.md](docs/INSTALL.md) has the step-by-step guide** for each system, the Steam
Deck, where your saves are, updating and troubleshooting. Windows players can follow
[INSTALL-WINDOWS.md](docs/INSTALL-WINDOWS.md), with pictures.

You'll need a graphics card with Vulkan 1.3 (Windows, Linux) or an Apple silicon Mac, and
free space: about 25 GB for a PS4 copy, 2 GB for a Switch folder, 18 GB for a `.nup`.

### Phones and tablets (beta)

Both need your own **Switch** copy, and your computer does the work: it builds the app from
your copy and copies your game files (about 17 GB) onto the device. No release contains an
app, and the app you build holds code made from your copy, so keep it to yourself.

- **Android (beta)**: the Windows release builds a personal APK and installs it over USB with
  `NSD3Recomp.exe --android`. It needs a device with Vulkan 1.3. Guide:
  [ANDROID.md](docs/ANDROID.md); testers report in
  [#41](https://github.com/loremipsum1077/NSD3Recomp/issues/41).
- **iPhone and iPad (beta, sideload only)**: on a Mac with Xcode, `tools/ios_setup.py` builds
  the app, signs it with your own Apple ID and installs it. It will never be on the App Store.
  With a free Apple ID the app stops opening after 7 days; run the setup again with
  `--no-build` to renew it (your saves stay). Guide: [IOS.md](docs/IOS.md); testers report in
  [#44](https://github.com/loremipsum1077/NSD3Recomp/issues/44).

Both play with a Bluetooth controller or on-screen touch controls, which you can move and
resize in a layout editor.

## Features

**The game**
- The whole of Diablo III: Eternal Collection at 2.7.7: the campaign, Adventure Mode with
  bounties, Nephalem and Greater Rifts, Reaper of Souls and Rise of the Necromancer.
- Saves on your computer, kept between releases.
- Fully offline: Battle.net and Blizzard's or Nintendo's servers are never contacted.

**Systems and play**
- Windows (Vulkan), Linux and the Steam Deck (Vulkan), and Apple silicon Macs (Metal).
- Android (Vulkan) and iPhone and iPad (Metal), both in beta: built on your own computer, and
  iOS by sideloading only.
- On-screen touch controls on phones and tablets, in the Switch's layout, with a layout editor
  (snapping, controls that move in groups, Undo, opacity, and each stick's sensitivity and
  dead zone). They hide when a controller connects.
- Full screen or a window of any size; `F11` switches.
- Any controller, with Xbox, PlayStation or Switch button prompts, and a stick dead zone and
  sensitivity of your choice.
- Keyboard, and mouse or trackpad.
- Hero names typed on the keyboard.
- Up to four players on one computer: local co-op and PvP.
- [LAN play](docs/LAN-COOP.md): play together on different computers on one network or VPN.
- [Online servers](docs/HOSTING.md) (beta): host a server that friends join over the internet
  with a passcode, picked in the game's Network Settings. Traffic is encrypted and goes through
  the server, so players never see each other's addresses. The release's **Host Server**
  builds and starts one, and opens its ports on your router where the router allows it (UPnP).
  Testing in [#42](https://github.com/loremipsum1077/NSD3Recomp/issues/42).
- Set up from a PS4 copy, an extracted Switch copy or a `.nup`, through RecompLauncher or
  a release (on Windows, with a setup window).

**Picture**
- Render at up to 4K instead of the Switch's 1600x900.
- Frame rates above 60, with smooth motion, a frame cap and vsync.
- Sharper textures (anisotropic filtering, texture detail) and sharper shadows.
- A frame-rate counter.
- Live filters while you play: colour looks, vignette, film grain, scanlines, pixel art,
  tilt-shift, ambient occlusion, distance fog, outlines, and Diablo 1's retro look anywhere.
- Upscaling and anti-aliasing: MetalFX on a Mac; FSR 1, RCAS sharpening and MSAA 2x/4x on
  Windows and Linux; the game's FXAA can be turned off.

**Camera**
- Pulled back further from the hero.
- A third-person chase camera (`F4`).
- A free camera and photo mode: high-resolution photos and top-down maps of whole areas.

**Seasons and events, offline**
- Any season's Season Journey and seasonal heroes, with that season's theme (switchable while
  you play).
- Seasons that rotate by themselves every 15, 30, 60 or 90 days, on one calendar for
  everyone, so friends' seasonal heroes stay in step online.
- Challenge Rifts, from challenge files you saved yourself.
- Events the servers used to run: the Darkening of Tristram, the cow level, double blood
  shards and rift keystones.
- Secret areas: Development Hell and the Quality Well.
- A world boss: every few minutes a rift guardian waits somewhere in your area.

**Gameplay and loot**
- Run speed, and experience at up to 100 times the rate, for faster paragon levels.
- Instant town portals, identifying and crafting.
- Free Kanai's Cube recipes.
- Always-successful and maxed legendary gem upgrades, and any gem in any socket.
- Items in any armour slot, and two of a unique-equipped legendary.
- Auto-pickup of legendaries.
- How ancients and primals roll, the level world drops roll at, and looser drop rules
  (Torment-only items everywhere, Kadala always legendary).

**New content**
- A [player hideout](docs/HIDEOUT.md) (beta): a place of your own with the town's services, and a
  builder that puts it together from the game's own dungeon tiles. Not on phones and tablets yet.
- [Your own zones and an Act VI](docs/ZONES.md) (beta): build places full of monsters from the
  game's own rooms, and put them on any act's map or on an Act VI of your own.
- Deckard Cain back in New Tristram, selling custom legendary gems.
- Kanai's Cube corrupting legendaries with a random boss skill.
- The Crusader's Steed Charge horse in Whimsyshire's rainbow colours.
- The PlayStation-only Last of Us rift and Guise of the Colossi transmog.
- 1.0's PvP: team deathmatch with the announcer, Griffyth's arena tokens and rewards, and
  1.0's arenas ported into 2.7.7 (from your own 1.0 discs).
- The PS4's larger textures, 1080p cutscenes, 5.1 cutscene sound and sharper fonts, on top
  of a Switch copy.

**Tools**
- Cheats: one-hit kills, unlimited resource, levels, paragon, gold, any item, Kanai's Cube,
  Horadric Caches, spawning monsters.
- Your Switch cheat codes: drop your cheat file in and the codes the game knows turn on
  ([how](docs/MODS.md#switch-cheat-codes)).
- Game rules: reveal the minimap, monster health bars, no durability loss, and more.
- Blizzard's developer views and designer menu, test worlds, and the BlizzCon demo.
- A safe start: settings that keep the game from starting are undone at the next start.

Every mod is off until you switch it on in the game's **Options > Mods** pages, and most
change at once. [docs/MODS.md](docs/MODS.md) describes each one. On a computer, `F10` (or Back +
Start on a controller) also opens an overlay menu with the same settings and pages you can write
yourself: [docs/OVERLAY.md](docs/OVERLAY.md).

## Status

**The whole game should be playable**, though not every part has been checked. The campaign
has been played into Act V, and Adventure Mode, rifts, saving and sound all work. Releases are
tested on Windows and macOS, and with RecompLauncher from both a PS4 and a Switch copy.

Android, iPhone and iPad, and online servers are **betas**: they work on the devices and
networks we have, and need players to try them on theirs. The [player hideout](docs/HIDEOUT.md)
and [your own zones](docs/ZONES.md) are new and betas too: please report any issues.

Known gaps:
- **Linux and the Steam Deck: the v0.4.2 and v0.4.3 releases stop while setting up**
  ([#27](https://github.com/loremipsum1077/NSD3Recomp/issues/27)); use v0.4.4 or newer.
  Linux hasn't been played on real hardware yet either (reports welcome in
  [#14](https://github.com/loremipsum1077/NSD3Recomp/issues/14)).
- Android has only run in the emulator, and iOS on one iPhone 18 Pro; sound and performance
  on phones haven't been checked.
- Joining an online server from another network hasn't been tested yet.
- Each act's ending and bosses, Greater Rifts and the DLC content haven't been checked one by
  one.

Found a problem? Open a [bug report](https://github.com/loremipsum1077/NSD3Recomp/issues/new/choose)
with your system and the log from `recompdata/logs/` (never game files). Ideas for a mod or a
cheat have a form of their own there. The
[roadmap](docs/ROADMAP.md) has the detail.

## Screenshots

| | |
|---|---|
| ![The Survivors' Enclave, the Act V town](docs/images/act5-survivors-enclave.jpg) | ![The Adventure Mode world map with bounties](docs/images/adventure-map.jpg) |
| Act V: the Survivors' Enclave | Adventure Mode: the world map and bounties |
| ![Fighting demons inside a Nephalem Rift](docs/images/nephalem-rift.jpg) | ![Season 22 offline: the Season Journey, seasonal hero creation and rewards](docs/images/showcase-offline-seasons.jpg) |
| Inside a Nephalem Rift | Seasons offline |
| ![Team deathmatch and free-for-all in a 1.0 PvP arena](docs/images/showcase-pvp.jpg) | ![The picture filters: colour looks, scanlines, pixel art and more](docs/images/showcase-picture-filters.jpg) |
| 1.0's PvP arenas, brought back | Picture filters, switched while you play |

More in [docs/MODS.md](docs/MODS.md#showcase). Captured on an Apple silicon Mac at 2560x1440.

## How it works

This is a **recompilation from source**, not a static recompilation. It compiles
NSDiablo3Decomp, the Switch game rewritten by hand as readable C++, for desktop systems. Only
the Switch-specific layers are replaced: Metal or Vulkan draws in place of NVN, a new sound
engine stands in for FMOD, and the Nintendo SDK calls get desktop versions. With a PS4 copy,
the setup converts its files to the layout the Switch code expects. Because the whole game is
source code, any system can be changed, and every mod is a small patch to it.

More for developers:
- [BUILDING.md](docs/BUILDING.md): building from a checkout, the repository's layout, and
  the settings for testing.
- [ARCHITECTURE.md](docs/ARCHITECTURE.md), [SHADERS.md](docs/SHADERS.md),
  [PS4-ONLY.md](docs/PS4-ONLY.md), [LINUX.md](docs/LINUX.md), [ANDROID.md](docs/ANDROID.md),
  [IOS.md](docs/IOS.md) and [HOSTING.md](docs/HOSTING.md).
- [ROADMAP.md](docs/ROADMAP.md): what's done and what's next.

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

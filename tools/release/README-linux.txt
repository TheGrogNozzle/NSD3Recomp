Diablo III (NSD3Recomp) for Linux and the Steam Deck
====================================================

This folder builds Diablo III on your computer from your own PS4 or Switch copy, then plays it. Nothing
from the game is in it: the game is compiled here from source, with the game data read from
your copy. https://github.com/loremipsum1077/NSD3Recomp has the details, and its
docs/INSTALL.md has this guide with pictures.

What you need
-------------
- Your PS4 copy of Diablo III: Reaper of Souls - Ultimate Evil Edition (CUSA00242, or the
  Brazilian CUSA00243 or European CUSA00433, not tested yet), dumped from your own console: the game folder and its
  update to game version 2.7.7 (update 1.47 for CUSA00242). Update 1.46 (game 2.7.6) works
  too, without 2.7.7's last balance changes and fixes.
- About 45 GB free on the drive this folder is on. It must be a Linux drive (ext4, btrfs,
  ...): not a FAT or exFAT one, which cannot hold the links the setup makes. A Steam Deck's
  internal storage, and a microSD card formatted by the Deck, are both fine.
- x86-64 Linux with glibc 2.35 or newer (SteamOS; Ubuntu 22.04, Debian 12, Fedora 36 or
  newer), SDL2, and a graphics driver with Vulkan 1.3 (Mesa for AMD and Intel, or NVIDIA's).

Nothing else: the compiler and every other tool the build needs are in toolchain/.

The same release also comes as one file, NSD3Recomp-<version>-linux-x64.AppImage, for
RecompLauncher and for anyone who would rather keep one file. Started as an AppImage, it keeps
everything it makes in ~/.local/share/NSD3Recomp instead of beside itself.

Setting it up
-------------
1. Unpack this folder where it will stay, for example in ~/Games.
2. Start NSD3Recomp.sh: double-click it in your file manager (choose "Execute" or "Run" if
   asked), or run ./NSD3Recomp.sh in a terminal.
3. It asks for your PS4 game folder (the one holding eboot.bin and CPKs), then its update
   folder (it doesn't ask when the update sits beside the game as CUSA00242-patch, or is
   already copied into the game folder), and builds the game. The first setup takes from a few minutes to an hour or more,
   depending on your computer; a window shows how far it has got.
4. When it is done the game starts. From then on, NSD3Recomp.sh plays it.

From a terminal you can also give the folders yourself:

    ./NSD3Recomp.sh --prepare --game=/path/to/CUSA00242 --update=/path/to/CUSA00242-patch

A PS4 game kept as one .zar file, as shadPS4 runs it, works too (--game=/path/to/CUSA00242.zar),
with its update as a folder or a .zar (CUSA00242-patch.zar beside it is found). Nothing is
unpacked: keep the .zar where it is after setup.

With RecompLauncher, install it there instead, pick the same two folders, and press Set Up.

On the Steam Deck
-----------------
Set it up in Desktop Mode (Steam button > Power > Switch to Desktop), as above. Then add it to
Steam, to play it in Gaming Mode:

1. Close Steam (its tray icon > Exit), then in a terminal in this folder run
   ./NSD3Recomp.sh --steam-shortcut
   It adds "Diablo III (NSD3Recomp)" to Steam with artwork made from your copy's own pictures.
   (Or by hand: in Dolphin, right-click NSD3Recomp.sh and choose "Add to Steam".)
2. Start Steam again. Back in Gaming Mode, it is in your library under Non-Steam.

The Deck's controls work as an Xbox-style controller: A (the bottom face button) confirms,
B goes back, as in the game's own button pictures.

A Switch copy
-------------
Instead of a PS4 copy you can use Diablo III: Eternal Collection for Nintendo Switch, updated
to 2.7.7: the folder you extracted your own dump into, holding exefs/ and romfs/ with the
update applied (docs/INSTALL.md's "Getting a Switch copy" at the address above says how). This
release can't open an NSP or XCI itself: extracting one needs your console's keys, which this
project never handles. Choose that folder as the game and leave the update out:

    ./NSD3Recomp.sh --prepare --game="/path/to/Diablo III 2.7.7"

The setup builds the game and needs about 2 GB free. The game draws with the Switch's own
shaders, translated as it meets them: the ones it met are translated before the next start.
Keep the folder where it is after setup.

A .nup (https://github.com/a55uka/nup) holding the game and its 2.7.7 update works in place of
the folder. It is plain files in one container, so no keys are needed: the setup unpacks it into
recompdata/switch-copy and needs about 18 GB free for that. Give the file as the game:

    ./NSD3Recomp.sh --prepare --game="/path/to/Diablo III.nup"

Where things go
---------------
Everything the setup and the game make is in recompdata/ here (or RecompLauncher's own data
folder):

    recompdata/saves/   your saves, and mods.txt (the Mods menu's choices)
    recompdata/logs/    the game's output (d3.log) and the setup's (setup.log), for bug reports
    recompdata/pack/    the files converted from your copy (about 30 GB)
    recompdata/build/   the built game
    recompdata/cache/   the game's translated shaders, made as it plays

Deleting recompdata/ resets the install: the next start sets it up from the beginning.

A new release: unpack it next to this one, move this folder's recompdata/ into it, and start
its NSD3Recomp.sh. It rebuilds the game with the same PS4 folders and keeps your saves and
converted files. Then delete the old folder (and point a Steam shortcut at the new one).

Keep your PS4 copy where it is: the game reads its archives from there.

Playing together on a network
-----------------------------
Up to four players on one home network (or a VPN between friends) can play together, each on
their own PC with their own release and saves. In the game, every player opens Network
Settings and picks Local Communication. To join someone, open the pause menu, press R (View
Players Nearby), move into the list with Right, pick the host and choose Join Party.

Linux usually has no firewall in the way. With one (ufw, firewalld), open UDP and TCP ports
41750 to 41757, and a UDP port for the game's traffic (start the game with D3_LDN_DATA_PORT
set to choose it), on your home network only. Play this way only on networks you trust:
the game's own traffic is encrypted, but finding and joining games is not. If a host is not listed, start the game from a terminal with the host's address:

    D3_LDN_PEERS=192.168.1.20 ./NSD3Recomp.sh

To turn it off, set the LAN play row at the end of Options > Multiplayer to off; it takes
effect at the next start, and Local Communication then reports that it is unavailable. The details are in
docs/LAN-COOP.md at https://github.com/loremipsum1077/NSD3Recomp.

Hosting an online server
------------------------
Friends can join a game you host over the internet, with a passcode, through a server that
runs on your computer with no window: start ./NSD3Recomp.sh --host (in a terminal). The first time it
builds the server (about as long as the game's build) and asks for its name and a passcode.
It opens its ports on your router by itself where the router allows it (UPnP), and shows the
address to give your friends. With a firewall (ufw, firewalld), open TCP 41750 and UDP 41758. Ctrl-C or closing its window
stops it. Your friends add the server in the game's Network Settings (Add online server).
The step-by-step guide is docs/HOSTING.md at https://github.com/loremipsum1077/NSD3Recomp.

Mods
----
In a game, the pause menu's Mods entry (or F8).

Licenses
--------
NSD3Recomp is GPL-3.0-or-later (LICENSE.txt). THIRD-PARTY.txt lists each tool in toolchain/,
its license and its source.

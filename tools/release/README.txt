Diablo III (NSD3Recomp) for Windows
===================================

This folder builds Diablo III on your PC from your own PS4 copy, then plays it. Nothing from
the game is in it: the game is compiled here from source, with the game data read from your
copy. https://github.com/loremipsum1077/NSD3Recomp has the details, and its
docs/INSTALL-WINDOWS.md has this guide with pictures.

What you need
-------------
- Your PS4 copy of Diablo III: Reaper of Souls - Ultimate Evil Edition (CUSA00242), dumped
  from your own console: the game folder and its update to game version 2.7.7 (update 1.47).
- About 45 GB free on the drive this folder is on.
- Windows 10 or 11 (x64), and a graphics card with Vulkan 1.3 (current NVIDIA, AMD and Intel
  drivers have it).

Nothing else: the compiler and every other tool the build needs are in toolchain/.

With RecompLauncher
-------------------
Install it from RecompLauncher, pick your PS4 game folder and its update folder, and press
Set Up. The first setup takes from a few minutes to an hour or more, depending on your PC.
Then press Play.

Without it
----------
Open a command prompt in this folder and run:

    start /wait NSD3Recomp.exe --prepare --game="D:\PS4\CUSA00242" --update="D:\PS4\CUSA00242-patch"

using your own folders. When it says "Ready to play", double-click NSD3Recomp.exe to play.

Where things go
---------------
Everything the setup and the game make is in recompdata\ here (or RecompLauncher's own data
folder):

    recompdata\saves\   your saves, and mods.txt (the Mods menu's choices)
    recompdata\logs\    the game's output, for bug reports
    recompdata\pack\    the files converted from your copy (about 30 GB)
    recompdata\build\   the built game
    recompdata\cache\   the game's translated shaders, made as it plays

Deleting recompdata\ resets the install: the next setup starts from the beginning.

Links
-----
The game reads your PS4 archives where they are. With Developer Mode on (Settings > System >
For developers), or your copy on the same drive as this folder, it links to them; otherwise it
keeps a list of where they are. Keep your copy where it is: the game needs it to play.

Mods
----
In a game, the pause menu's Mods entry (or F8).

Licenses
--------
NSD3Recomp is GPL-3.0-or-later (LICENSE.txt). THIRD-PARTY.txt lists each tool in toolchain/,
its license and its source.

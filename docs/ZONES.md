# Your own zones and Act VI (beta)

Build places full of monsters from the game's own rooms, put them on any act's map, or on an Act VI
of your own.

> **This is a beta.** Zones are new and have been tried on Windows only, with a PS4 copy and with a
> Switch copy. Please report anything odd with a
> [bug report](https://github.com/loremipsum1077/NSD3Recomp/issues/new/choose).
> [What to send](#reporting-a-problem) is at the end.

![A fight with champions in a zone made of Boneyard tiles](images/zones/fight.jpg)

No game data comes with it. A zone is a small text file of names and positions; the game builds the
zone from your own copy each time it starts, the same way it builds the [hideout](HIDEOUT.md).

- [Turning it on](#turning-it-on)
- [Making a zone](#making-a-zone)
- [Going to your zones](#going-to-your-zones)
- [Act VI](#act-vi)
- [Zone files and sharing](#zone-files-and-sharing)
- [Known limits](#known-limits)
- [Reporting a problem](#reporting-a-problem)

## Turning it on

Zones come with the hideout. Open **Options > Mods: World and events**, turn on **Player hideout**,
and choose **Restart now**. See [Turning it on](HIDEOUT.md#turning-it-on) in the hideout's guide for
what your build needs.

The first time, the game adds an example zone, **The Forsaken Nave**: twelve Cathedral rooms on Act
I's map. Go there to see what a zone is like.

## Making a zone

Open the **Zone builder**: `F8`, or **Mods** on the pause menu, then the cheats page. Its first page
lists your zones and **New zone**.

![The Zone builder's first page: New zone, five finished zones and one that is not finished](images/zones/builder-zones.jpg)

1. **New zone.** Pick the act whose map it goes on (Act I to V, or [Act VI](#act-vi)), then a
   tileset, such as Act I's Cathedral or Act II's Boneyard. The act's own tilesets come first.
2. **How big.** **One tile** gives you a single room to build on. Indoor tilesets can also start
   with a **random** layout of 8, 16 or 30 tiles: you arrive at a dead end, and a boss waits in the
   room furthest away. You can change all of it before you finish.

   | | |
   |---|---|
   | ![The list of tilesets for a new Act I zone, with Act II's after Act I's](images/zones/builder-tilesets.jpg) | ![A random Cathedral layout seen from above in the builder](images/zones/builder-random.jpg) |
   | Picking a tileset | A random Cathedral layout of 16 tiles |

3. **Build.** You are there now, with no monsters about. Add, swap and remove tiles as in the
   [hideout builder](HIDEOUT.md#the-builder); the controls are the same.
4. **Put things in**, from **Start, waypoint, boss, ways out**:
   - **Start**: where you arrive. A zone needs one.
   - **Waypoint**: if you want one.
   - **Boss**: one of the rift guardians. It waits until a hero comes near. When it dies, the
     zone's name and "cleared" show on the screen. **Y** in the list says which boss it is.
   - **Ways out**, up to four: to the hideout, to the act's town, or to another of your zones.
     **Y** in the list says where each leads.

   ![The list of things in the zone, and the circle where the boss will stand](images/zones/builder-things.jpg)

5. **Monsters of**: whose monsters live here, picked by act and place, such as Act I's Cathedral
   Level 2. Their elites, chests and shrines come with them.
6. **How many**: from **Hardly any** through **As usual** to **A horde**. It changes the ordinary
   monsters; elite packs stay as the place you picked has them. On **Hardly any**, a few still lie
   in wait in some rooms.
7. **Name**: pick one from the list, or **Other names** for more. Any other name can go in the
   zone's file (see [below](#zone-files-and-sharing)).

   ![The zone's rows in the builder: whose monsters, how many, and the name](images/zones/builder-settings.jpg)

8. **Place on the map**: move the pin to where the zone should be on the act's map. Without it,
   the zone goes wherever there is room.
9. **Finish**, then **Finish and go there** or **Finish and stay here**. The zone is ready at
   once, with no restart, and its pin is on the map.

| | |
|---|---|
| ![The pin of a new zone among the places on Act II's map](images/zones/builder-pin.jpg) | ![Act I's waypoint map with the zone The Shattered Cloister picked](images/zones/act-map.jpg) |
| Placing the pin, here on Act II's map | A finished zone on Act I's waypoint map |

A zone you leave before finishing is kept; it shows in the list as "not finished", with **Go on
with it**. To change a finished zone, pick it in the list and **Change it**.

Monsters in a zone are at the game's monster level, as everywhere else in that game, so loot and
experience are as usual for your difficulty.

| | |
|---|---|
| ![Serpent demons around the hero in a desert zone in daylight](images/zones/outdoor.jpg) | ![The words The Sunken Warren Cleared over the dead boss and its loot](images/zones/cleared.jpg) |
| An outdoor zone with Boneyard tiles | The boss is dead, and the zone is cleared |

## Going to your zones

- **The waypoint map**: each finished zone has a pin on its act's map.
- **The Zone builder**: pick a zone, then **Go there**.
- **Ways out** you placed in other zones.

To leave, use the zone's waypoint, a way out, or a town portal.

## Act VI

Pick **Act VI** as a new zone's act, and the zone goes on a map page of its own that holds only your
zones and the hideout. The page shows the game's map of Sanctuary, as the game has no picture for a
sixth act.

| | |
|---|---|
| ![Act VI's map page with four zones and The Nephalem's Archive](images/zones/act6-map.jpg) | ![The world map with Act VI at the bottom and a list of its zones](images/zones/act6-world.jpg) |
| Act VI's own page | Act VI on the world map |

- Act VI appears on the world map once its first zone is finished. Until then the world map is as
  it was.
- The world map is in adventure mode only, so Act VI is too. In the story, the Zone builder's **Go there**
  should take you to these zones (not tried yet).
- For everything except the map, an Act VI zone counts as part of the act its monsters come from. A
  zone with Act V's monsters has its way out to town, and quitting there, lead to Act V's town.

## Zone files and sharing

Each finished zone is a file in the `zones` folder of your save folder, beside the `hideout` folder
(`recompdata/saves/zones` inside the NSD3Recomp folder; RecompLauncher keeps the save folder in its
own data folder for the game).

- `<name>.txt` is a finished zone. Up to 40 are read when the game starts.
- `drafts/` holds the unfinished ones.
- `<name>.before` is a zone as it was before its last change, in case you want it back.

The files hold only the names of tiles, monster places and bosses, and their positions, so **you can
share them**. Put a friend's `.txt` file in your `zones` folder and start the game. A name your game
does not have is skipped, and the log says so. The PS4 and Switch copies we tried have the same names.

You can also edit a file by hand. The top lines are the zone's settings:

```
title The Forsaken Nave        the name on the map (any text)
act 1                          which act's map: 1 to 6
world a1trDun_Level04          whose sky, weather and music
spawnlike A1_trDun_Level04     whose monsters, elites, chests and shrines
density 1                      how many monsters, 0 to 10 (1 is as usual)
pin <x> <y>                    the spot on the map
monster <actor> <percent>      optional: that share of the ordinary monster groups is this
                               monster instead (up to 8 lines)
```

A `monster` line brings a monster of your own into a zone, such as one made with
[D3 Ultimate Eternal Asset Studio](https://github.com/loremipsum1077/D3UltimateEternal-AssetStudio):
`monster AssetStudio_CinderWisp 40` makes about 40 in 100 of the zone's ordinary groups that
monster, as many as the group had. Elites and bosses stay the place's own. The monster has to be in
the game's data, or in the folder `D3_SNO_DIR` names; if it is not, the zone keeps its own
monsters and the log says so once.

Then the tiles (`scene`), where you arrive (`start`), and the things in it (`place`, `boss`,
`exit`), as in the hideout's [layout file](HIDEOUT.md#the-layout-file). The comment at the top of the
zones part of [`src/mods/hideout.cpp`](../src/mods/hideout.cpp) explains every line. Changes are read
at the next start. A file that cannot be used is left out, and the log says why.

To remove a zone, close the game and delete its file. With no zones and no unfinished ones left,
the example zone comes back at the next start.

**Never share `hideout/files`.** That folder holds data from your own copy of the game.

## Known limits

- **Co-op is not supported yet.** Zones are meant for the host only, as the hideout is. Guests over
  the network cannot enter them.
- **Tried on Windows only.** The Linux and macOS builds have the same code but have not been played.
- **Random layouts are for indoor tilesets.** Outdoor ones start with one tile. Battlefields of
  Eternity and Greyhollow Island make no random layout; spider caves, Whimsyshire and the Plague
  Tunnels make only the small one. The builder says so.
- **A random Caves zone may come without a waypoint.** Add one in the builder.
- **Tiles keep their own doors.** A door that is part of a tile leads where it does in the game.
- **Outdoor tiles with a small random piece** (a camp, a ruin) get one picked by where the tile is
  put. The zone's file names it (`piece`), so it can be changed there. Nine Pandemonium Fortress
  tiles have no piece in the game and keep an empty spot.
- **Outdoor zones finished in a test build before the daylight change** keep a dark sky until their
  `world` line is changed.
- **Many large zones at once** use a lot of memory. Long test runs with every monster in every zone
  kept awake (a test cheat) crashed; normal play did not.

Not tried yet, so reports help most here:

- Zones in Acts III to V.
- Walking a whole random zone from start to end.
- Two or more players on one computer in a zone.
- Zones on Linux and macOS.

## Reporting a problem

Send:

- Your copy (PS4 or Switch) and your system.
- The zone's file from `zones/`, if one zone is the problem. It holds only names and positions.
- `d3.log`. Lines starting with `zone:` say what the game made of each zone.
- What you did just before, and a screenshot if you can.

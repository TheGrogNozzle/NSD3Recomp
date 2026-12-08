# The Player hideout (beta)

A place of your own with the town's services, and a builder to change it from inside the game.

> **This is a beta.** The hideout is new and has only been tried on a few set-ups. Please report
> anything odd with a [bug report](https://github.com/loremipsum1077/NSD3Recomp/issues/new/choose);
> ideas are welcome in [#67](https://github.com/loremipsum1077/NSD3Recomp/issues/67).
> [What to send](#reporting-a-problem) is at the end.

![The first layout from above: four wings around a court with a burning machine in the middle](images/hideout/overview.jpg)

No game data comes with it. The game builds the hideout from your own copy each time it starts; the
mod itself holds only names and positions.

- [Turning it on](#turning-it-on)
- [Getting there](#getting-there)
- [The stations](#the-stations)
- [The builder](#the-builder)
- [The layout file](#the-layout-file)
- [Playing with others](#playing-with-others)
- [Known limits](#known-limits)
- [Reporting a problem](#reporting-a-problem)

The same builder also makes zones full of monsters, on any act's map or an Act VI of your own:
see [Your own zones](ZONES.md).

## Turning it on

1. Open **Options > Mods: World and events** and turn on **Player hideout**. It starts off.
2. Choose **Restart now** at the end of the page. The hideout is made as the game starts.

It works with a PS4 copy and with a Switch copy.

**No such row?** The hideout needs the Loose Files mod, which the Windows, Linux and macOS releases
build in. The Android, iPhone and iPad builds do not have it yet. If you
[build from a checkout](BUILDING.md) with a Switch copy, add `-DD3_MOD_LOOSE_FILES=1`.

To get rid of the hideout, turn the row off and restart. Your layout is kept for next time.

## Getting there

- **The waypoint map**: "The Nephalem's Archive" is on every act's map. In the story it opens once
  you can use another waypoint.
- **Town portals**: turn on **Hideout is home**, the next row in Options. Town portals then lead to
  the hideout instead of the town, and the portal there takes you back to where you were. Opening a
  town portal inside the hideout takes you to the act's town.
- **The Mods menu**: `F8`, or **Mods** on the pause menu, then the cheats page: **Go to your
  hideout**. Close the menu, and you are on your way.

![The Act I waypoint map with The Nephalem's Archive below New Tristram](images/hideout/waypoint-map.jpg)

To leave, use the waypoint or a portal, as in a town.

## The stations

The first layout has all of these. Each can be moved or taken away in the builder.

| Station | What it does |
|---|---|
| Stash | Your shared stash |
| Waypoint | Travel to any waypoint you have |
| Rift obelisk and Orek | Opens Nephalem and Greater Rifts; talk to Orek when you are done |
| Urshi | Improves legendary gems, with the attempts you earn in Greater Rifts |
| Kanai's Cube | Once you have found it |
| Armory | Saved sets of equipment |
| Blacksmith, Jeweler, Mystic | The artisans, at the level you have trained them to |
| Merchant | Buys and sells |
| Kadala | Takes blood shards |
| Tyrael (bounties) | Gives the reward for any act's five bounties, so you need not go to that act's town |
| Followers | The Templar, the Scoundrel and the Enchantress, to hire |

| | |
|---|---|
| ![The blacksmith's forge and the mystic's carpets in the west wing](images/hideout/artisans.jpg) | ![Kanai's Cube on its stand, with the followers behind it](images/hideout/cube-and-followers.jpg) |
| The forge and the mystic | Kanai's Cube and the followers |

![Tyrael handing out a reward, with the bounties of all five acts done](images/hideout/bounties.jpg)

Tyrael was added after the first trial. If you made a layout before that, place him from the
builder's **Stations**.

## The builder

Use the burning machine in the middle of the court, labelled **Hideout Builder**. **Hideout
builder** on the Mods menu's cheats page opens it too, and takes you to the hideout first if you are
somewhere else.

![The machine in the middle of the court, labelled Hideout Builder](images/hideout/court.jpg)

The list is on the left. The view looks down on the hideout, with north at the top. The panel shows
which button does what, with your own controller's symbols:

| Controller (Switch letters) | In the list | Placing a station |
|---|---|---|
| D-pad | Up and down: move. Left: back. Right: open | Left and right: turn it |
| Left stick | The same as the d-pad | Move the circle |
| Right stick | Move the cursor from spot to spot | Move the circle |
| A | Open; on a tile, keep it | Put it there |
| B | Back, and out of the builder | Back |
| X | Remove the tile at the cursor | Take the station away |
| Y | Only tiles that fit, or all | |
| L, R | Zoom | Zoom |

With the Mouse mod, you can click a row or the ground, scroll with the wheel, and go back with the
right button.

### Adding or swapping a tile

1. **Move the cursor** (the dotted outline) to an empty spot beside a tile, or onto a tile you want
   to swap.
2. **Pick an act**, then a **tileset**, such as Act I's Cathedral. They are read from your own game.
3. **Pick a shape**: dead ends, corridors, corners, T-junctions, crossings, rooms and set pieces, or
   scenery with no way in. The number beside each says how many fit at the cursor.

   ![The shapes of a tileset, with how many of each fit here](images/hideout/builder-shapes.jpg)

4. **Pick a tile.** The icon shows its ways out, north up. The highlighted tile stands in the world
   at the cursor with a green outline, so you can look before you decide.

   ![A T-junction previewed in place of a wing](images/hideout/builder-preview.jpg)

5. **Keep it.** Until you do, moving on puts everything back. What you keep is saved at once.

**Only tiles that fit** are listed at first: the ones whose ways out meet the openings beside them,
which the panel names ("Openings to meet: south"). **Show all tiles** lists the rest too, in orange,
marked "does not fit". You can place those, but you may not be able to walk into them.

New tiles come without the dungeon's monsters, chests and lamps. Lanterns are hung over their floor
so you can see.

### How tiles join

Tilesets have doorways in different places and at different heights. A tile slides along the edge,
and up or down, until its way in meets its neighbour's. A line on the ground shows the result:

- **Green**: you can walk through here.
- **Orange**: one side's floor ends at the other's wall.

![A Halls of Agony corridor previewed beside the first layout, with a green line at the join](images/hideout/builder-join.jpg)

### Removing a tile

Move the cursor to it and use **Remove this tile**. Some tiles stay:

- The one you are standing on. Step off it first.
- The one you arrive on.
- Ones with a station on them. Move the station first, or swap the tile for another: the station
  then stays, on the new floor.

### Stations

1. Open **Stations**, the first row of the list.
2. Pick one. The list says which are placed.
3. Move the circle to where you want it. It is green where there is floor to stand on.
4. Turn it with the d-pad, then put it down. If you place it far away, your hero is brought along.

Use **Take it away** to remove a station. It stays in the list, so you can place it again later.

![The list of stations, and the circle where Kadala would stand](images/hideout/builder-stations.jpg)

Taken before Tyrael joined the list.

## The layout file

What you keep is saved in `hideout/layout.txt` in your save folder, the one that holds `mods.txt`
(`recompdata/saves` inside the NSD3Recomp folder; RecompLauncher keeps it in its own data folder for
the game). It is a text file with only the names of tiles and stations and their positions, so you
can back it up or give it to a friend.

- **Start over**: close the game and delete `layout.txt`. The first layout comes back.
- **Edit it by hand**: copy `layout-default.txt`, which is beside it, to `layout.txt` and change
  that. The top of [`src/mods/hideout.cpp`](../src/mods/hideout.cpp) explains each line. Changes are
  read at the next start, and names your game does not have are skipped.
- **Do not share `hideout/files`.** That folder holds data from your own copy of the game, and is
  made again at each start.

## Playing with others

The hideout is **the host's only** for now.

- Players on the host's own computer are meant to go there together.
- Guests over the network can join and play as usual, but not enter. If they try the host's banner,
  the game says "You cannot teleport to that area in this game."
- The hideout is not on guests' maps, and their town portals lead to the town. Their own hideouts
  are there again in their own games.

## Known limits

- **Joins show a change of style.** There are no doorway pieces between tilesets yet.
- **Tiles cannot be turned.** A corner to the north-west is another tile than one to the south-east;
  look for both in the list.
- **Big tiles only fit at the edges**, where nothing is in their way. Otherwise the builder says
  "Too big for this spot".
- **There is an end to it.** The builder says so when the hideout cannot reach further. After
  looking at a great many tiles in one go, it asks you to start the game again.

Not tried yet, so reports help most here:

- Two or more players on one computer in the hideout.
- A guest who has the hideout turned on too.
- The hideout's spot on the maps of Acts II to V.
- Placing tiles and stations with the mouse.
- The story beyond its first quest.

## Reporting a problem

Open a [bug report](https://github.com/loremipsum1077/NSD3Recomp/issues/new/choose) and add:

- What you did, and the tileset and tile if you were building.
- Whether your copy is from a PS4 or a Switch, and whether you were in the story, in Adventure Mode
  or playing with others.
- The log from `recompdata/logs/`, and your `hideout/layout.txt`.

Please do not attach anything from `hideout/files`, or other game files.

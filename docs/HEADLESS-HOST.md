# Headless LAN host

A build of the game that hosts [LAN play](LAN-COOP.md) with nobody at it: no window, no
sound. It signs in on its own, switches to **Local Communication** and continues into the
game with the hero in its save folder, then stays up until it is stopped. Players on the
network find it and join its party as they would any other host.

This is step 1 toward a dedicated server. The host still plays a hero, so it takes one of
the four places and leads the party. A server with no hero of its own is the next step (see
[DEDICATED-PROBE.md](DEDICATED-PROBE.md)).

## Building

Configure a separate build with `D3_HEADLESS_HOST=ON`, and give it the same kind of build and
the same mod settings as the players' copies (`D3_MOD_*`, and `season` in the save folder's
`mods.txt`). Copies whose item-changing mods differ refuse each other (LAN-COOP.md).

```sh
cmake -S . -B build/headless-host -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DD3_HEADLESS_HOST=ON -DD3_NO_SWITCH=ON -DD3_SIZE_HINTS= -DD3_MOD_LOOSE_FILES=1 \
  -DD3_DECOMP_DIR="$DECOMP" -DD3_GAME_DIR="$GAME" -DD3_SNO_DIR="$PACK"
cmake --build build/headless-host --target d3
```

## Running

Copy a save folder that has a hero (the host plays it), then:

```sh
tools/run_headless_host.sh build/headless-host/d3 /path/to/host-save MyServer
```

The log goes to `server.log` in the save folder. The host's own lines start with `server:`:

| Line | Meaning |
|---|---|
| `server: switching to Local Communication` | the main menu is up and the host turns on LAN play |
| `ldn: hosting 'MyServer' on port 41750` | players can find it |
| `server: entering the game` | it continues into the game with its hero |
| `ldn: 'Name' joined as node 1 from ...` | a player joined |

Ctrl-C or `kill` stops it (SDL's own signal handlers are turned off, as with no window
nothing would read the quit they post). The ports are those of LAN play: UDP and TCP 41750 to 41757,
and one UDP port for game traffic.

## How it works

The build draws with the do-nothing renderer (`src/gfx/headless/`) and the dummy audio
driver. `cmake/DecompSources.cmake` patches two screens of the game when
`D3_HEADLESS_HOST` is on: the start screen presses its button on every update until signing
in starts, and the main menu calls `PartySwitchOnlineState(PARTY_ADHOC)` once, then, 120 menu
updates after the network mode is ad hoc, `OnStartOrContinue`. Normal builds are
unchanged.

## What has been checked

A Mac host (PS4-only build, season 22) started, hosted and entered New Tristram with no
input. Two normal Mac copies and a Windows PC found it, joined its party and played in its
game together: four players, the host's hero standing in town. Ctrl-C and `kill` stop it.

As with any host, a player's hero must be of the same kind as the party's: a seasonal hero
could not enter a party whose heroes counted as non-seasonal (it shows a red X), while a
non-seasonal one could.

## Experimental: a server with no hero

Start the host with `D3_SERVER_NO_HERO=1` and, when it enters the game, it starts only the
game's server (`GAME_PARTS_BATTLENET_NETWORK`, as Blizzard's own game servers ran) instead of a
client and server for its hero. Players reach it through the host's party connections as
before. With no client running, the server's idle loop now drives `Prefetch::Update`, which
the client's frame normally does; without it the starting world never finished loading.

Once its game has started, the server's own hero leaves the party, so all four places are
free for players. Players' lists of nearby games skip a party with no players, so until the
first one joins the server lists a single entry under its name (`D3_PLAYER_NAME`); it holds
no place.

The host's main loop is held to 60 updates a second (there is no vsync to wait on with
nothing drawn); idle it uses a few percent of one core instead of all of it.

The server is a LAN node of its own but not a player, so it allows one node more than the
game asks for (`src/nn/ldn/ldn.cpp`); otherwise the fourth player was refused as "the game is
full".

Checked: the server listed as its name alone; three Mac guests and a Windows guest played
as P1 to P4 with no server hero, and the server ran 22 minutes without errors at a few
percent of a core. A Windows PC hosted it too (built with the same options; run it with
`D3_SAVE_DIR`, `D3_PLAYER_NAME` and `D3_SERVER_NO_HERO=1` set, and allow it through the
firewall on private networks): two Windows and two Mac players played as P1 to P4.

The party counts as seasonal or not from the hero selected in the server's save folder,
although that hero leaves: select a hero of the kind the players use.

To play it over the internet, with the server relaying all traffic so that players never see
each other's addresses, follow [HOSTING.md](HOSTING.md) (the reference is
[ONLINE.md](ONLINE.md)).

Not done yet: a run of hours; the `server:` trace lines
for joins are debugging output and will be removed.

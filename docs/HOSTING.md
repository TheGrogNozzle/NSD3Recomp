# Hosting an online server

This guide is for the person who runs a server that friends join over the internet. Players
only need [Joining a server](#what-players-do) at the end. How it works and what it protects
is in [ONLINE.md](ONLINE.md).

The server is a copy of the game with no window and no hero of its own. It hosts one game
of up to four players, asks each player for a passcode before letting them in, encrypts
everything, and passes all traffic between players so they never see each other's
addresses.

## What you need

- **Your own copy of the game**, the same kind as your players' (PS4 data or Switch data:
  the two cannot play together).
- **A computer that stays on** while people play: Mac, Linux or Windows. The server uses
  a few percent of one processor core and no graphics card.
- **The game already set up on that computer** (with the setup or RecompLauncher), so the
  build tools and your converted game files are there.
- **A router that lets the server in.** The server asks your router to open its ports by
  itself (UPnP, which most home routers have on). If yours does not, you forward two ports
  by hand. A connection behind carrier-grade NAT (some mobile and satellite providers)
  cannot be reached from outside either way; ask your provider for a public IPv4 address,
  or host on a rented server.

## 1. Build the server copy

The server is a separate build of the same source with `D3_HEADLESS_HOST=ON`, in its own
build folder, so your normal copy is not touched. Use the same game data and the same mod
build options as your players' copies.

On a Mac or Linux, in the NSD3Recomp folder, with `$DECOMP`, `$GAME` and `$PACK` set to the
decomp, game and pack folders your own build uses (its `CMakeCache.txt` lists them as
`D3_DECOMP_DIR`, `D3_GAME_DIR` and `D3_SNO_DIR`):

```sh
cmake -S . -B build/server -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DD3_HEADLESS_HOST=ON -DD3_NO_SWITCH=ON -DD3_SIZE_HINTS= -DD3_MOD_LOOSE_FILES=1 \
  -DD3_DECOMP_DIR="$DECOMP" -DD3_GAME_DIR="$GAME" -DD3_SNO_DIR="$PACK"
cmake --build build/server --target d3
```

For Switch data, leave out `-DD3_NO_SWITCH=ON -DD3_MOD_LOOSE_FILES=1 -DD3_SNO_DIR=...` and
point `-DD3_GAME_DIR` at your Switch folder. On Windows, run the same commands from a
command prompt with the build tools on the `PATH`, as [BUILDING.md](BUILDING.md) describes;
the program is `build\server\d3.exe`.

[HEADLESS-HOST.md](HEADLESS-HOST.md) has more on this build.

## 2. Give the server a save folder

The server needs a save folder of its own. Never use the one you play with.

1. Copy your save folder (where it is: [INSTALL.md](INSTALL.md#where-your-files-are)) to a
   new folder, for example `server-save`.
2. In the copy, the selected hero decides whether the game counts as **seasonal**. Pick a
   hero of the kind your players use (play the copy once with the normal game to change it,
   if needed). The hero leaves when the game starts, so all four places are free.
3. Match your players' Mods choices that change items: **Season** (Mods, World page),
   **Deckard Cain's gems** and **Kanai's Cube corruption**. They are in `mods.txt` in the
   save folder. A player whose choices differ cannot see or enter the game
   ([LAN-COOP.md](LAN-COOP.md#playing)).

## 3. Pick a passcode and start the server

Choose a passcode of at least a few words. Anyone who has it can join, so share it only with
the people you want.

On a Mac or Linux:

```sh
D3_SERVER_NO_HERO=1 D3_SERVER_CODE='three long words' D3_LDN_DATA_PORT=41758 \
  tools/run_headless_host.sh build/server/d3 /path/to/server-save "My Server"
```

On Windows, in a command prompt in the NSD3Recomp folder:

```bat
tools\run_headless_host.bat build\server\d3.exe C:\path\to\server-save "My Server"
```

after setting the same three settings first:

```bat
set D3_SERVER_NO_HERO=1
set D3_SERVER_CODE=three long words
set D3_LDN_DATA_PORT=41758
```

The last argument is the name players see. The server writes its log to `server.log` in its
save folder. After a minute or so it shows:

```
ldn: passcode required; traffic encrypted and relayed. Key fingerprint CWBN-FDEA-SAYT-FJ24
ldn: players join with D3_ONLINE_SERVER=<this server's address>:41750#5d1c...e9 and D3_ONLINE_CODE=<the passcode>
ldn: hosting 'My Server' on port 41750
```

Write down the **fingerprint** and the long **key** after `#`.

On first start the server makes its key, `server-key.txt` in its save folder. Keep that file
private and keep it: it is how players' games know they reached your server and not
someone pretending to be it. If you lose it, the server makes a new one and every player has
to remove the server and add it again.

To stop the server, press Ctrl-C in its window (or close the window). Start it the same way
next time.

## 4. Check the ports are open

Usually there is nothing to do: as it starts, the server asks your router to open its two
ports (UPnP), keeps them open while it runs and closes them when it stops. The log says how
that went:

| Line | Meaning |
|---|---|
| `router: opened TCP 41750 and UDP 41758 to 192.168.0.74` | done |
| `router: players add 203.0.113.7:41750#5d1c...e9` | the address to give players (step 5) |
| `router: no router with UPnP answered` | UPnP is off on your router (turn it on in its settings), or it has none: forward by hand |
| `router: it refused ...` | the router would not open that port, often because another computer already uses it: forward by hand, or stop the other one |
| `router: its own internet address ... is private` | another router, or your provider's NAT, is in front of yours. Forward the ports on the router in front too, or ask your provider for a public address |

The ports close when the server stops (Ctrl-C, `kill` or closing its window included; after
a crash they close by themselves within 20 minutes). `D3_SERVER_UPNP=0` stops the server
from asking the router.

### Forwarding by hand

On your router, forward these to the server computer's local address (for example
192.168.0.74):

| Port | Protocol | Used for |
|---|---|---|
| 41750 | TCP | joining: the passcode check and the encrypted game setup |
| 41758 | UDP | game traffic |

Each router names this differently: look for **Port forwarding**, **Virtual server** or
**NAT**. Give the server computer a fixed local address (often called a **DHCP
reservation**) so the forward keeps working after a restart.

Allow the server through the computer's firewall too:

- **Windows**: the first time it starts, Windows asks whether to allow `d3.exe`. Allow it on
  **Private** and **Public** networks (players come from the internet).
- **Mac**: if macOS asks whether `d3` may accept incoming connections, choose **Allow**.
- **Linux**: if a firewall is on, open the ports, for example
  `sudo ufw allow 41750/tcp && sudo ufw allow 41758/udp`.

## 5. Tell your players

Your players need two things:

- **The address**: the one in the log's `router: players add ...` line. Without that line,
  it is your public IP address (search "what is my IP" from the server's network) or a
  domain name that points to it, with the port and the key: `203.0.113.7:41750#5d1c...e9`. If your provider changes your IP address now and then, a
  free dynamic DNS name keeps the address the same.
- **The passcode**, sent privately (not in a public channel).

Also tell them the fingerprint from the log, so they can check it the first time.

## What players do

1. Start the game normally. On the main menu, open **Network Settings**.
2. Choose **Add online server** and type the address you were given (with the part after
   `#` if you have it; the game accepts it without, too).
3. If the game shows a fingerprint, check it matches the one the host gave you, then
   accept. A different fingerprint means you did not reach the host's server: stop.
4. Type the passcode. The game connects, then lists the server's game with the games
   nearby: open the pause menu, press **R** (View Players Nearby), pick the server and
   choose **Join Party**, then **Enter Game**.

The server stays in the list, with its passcode, for next time. Pick it in Network Settings
and join again; **Local Communication** goes back to playing on your own network.

## Checking it works

- In the log, a player who joins shows as `ldn: 'Name' joined as node 1 from ...`.
- Test from outside your network: a friend joining, or your phone's hotspot. Joining from a
  computer inside your own network through your public address does not work on many
  routers; inside your network, players can use the server's local address instead.

## When something is wrong

| What happens | Why, and what to do |
|---|---|
| "Cannot connect ... no answer" | The ports are not open (see the log's `router:` lines), the firewall blocks the server, the server is not running, or the address is wrong. Check each, from outside your network |
| "Wrong passcode" | The passcode differs from `D3_SERVER_CODE`. Passcodes are case-sensitive. After 5 wrong tries in a minute, the server ignores that address for the rest of the minute |
| "Server key changed" | The server made a new key (`server-key.txt` was lost or replaced), or the player reached another machine. If you know it is yours, the player removes the server and adds it again |
| The game connects but no game is listed | The server is still starting (wait a minute), or the player's build, season or item mods differ from the server's |
| Players join but cannot enter the game | Season or seasonal hero differs (see step 2) |
| The game is full | Four players are in it already |

## Changing things

- **New passcode**: stop the server and start it with the new `D3_SERVER_CODE`. Everyone in
  the game is disconnected; players type the new passcode when the game asks.
- **New key**: delete `server-key.txt` from the server's save folder and restart. Every
  player then has to remove the server and add it again with the new key.
- **Updating**: when you update the game, update the server's build too (run step 1's
  `cmake --build` again), and players must be on the same release.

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
- **The game already set up on that computer** from a [release](../README.md#play-it), and
  played once with a hero (the server copies your saves; see step 2).
- **A router that lets the server in.** The server asks your router to open its ports by
  itself (UPnP, which most home routers have on). If yours does not, you forward two ports
  by hand. A connection behind carrier-grade NAT (some mobile and satellite providers)
  cannot be reached from outside either way; ask your provider for a public IPv4 address,
  or host on a rented server.

## 1. Start Host Server

In the folder you unpacked the release into:

| System | Start |
|---|---|
| Windows | double-click **Host Server.bat** |
| macOS | double-click **Host Server.command** |
| Linux | `./NSD3Recomp.sh --host` in a terminal |

The first time, it builds the server copy, which takes about as long as the game's own
build did. It is a second build of the same game with no window and no sound, kept in
`recompdata/build-server` next to the game's. It reads the game files your setup already
converted, so it needs no extra copy of them: only its build folder, a few GB. (From a
command line: `NSD3Recomp.exe --prepare --server`, or `./NSD3Recomp.sh --prepare --server`.)

Then it asks for two things, once:

- **The server's name**, which players see in their list of games.
- **A passcode** of a few words. Anyone who has it can join, so share it only with the
  people you want.

Both are kept in `recompdata/server-save` (`server-name.txt` and `passcode.txt`). To change
one, edit or delete its file and start Host Server again.

The server then runs in that window. It shows its important lines (the rest go to
`recompdata/logs/server.log`), and after a minute or so:

```
ldn: passcode required; traffic encrypted and relayed. Key fingerprint CWBN-FDEA-SAYT-FJ24
ldn: hosting 'My Server' on port 41750
ldn: router: opened TCP 41750 and UDP 41758 to 192.168.1.20; closed again when the server stops
ldn: router: players add 203.0.113.7:41750#5d1c...e9
```

Write down the **fingerprint**, and the address in the last line.

On Windows, the first start asks whether `d3.exe` may use the network: allow it on
**Private** and **Public** networks (players come from the internet). On a Mac, if it asks
whether `d3` may accept incoming connections, choose **Allow**.

To stop the server, press **Ctrl-C** or close its window. It closes the ports it opened on
the router before it ends. Start it the same way next time.

The server makes its key the first time, `server-key.txt` in `recompdata/server-save`. Keep
that file private, and keep it: it is how players' games know they reached your server and
not someone pretending to be it. If you lose it, the server makes a new one and every player
has to remove the server and add it again.

If you play through RecompLauncher, the game is in RecompLauncher's own data folder, not in
`recompdata`. Start Host Server with `RECOMPLAUNCHER_DATA` set to that folder.

## 2. Match your players

The server's save folder, `recompdata/server-save`, is a copy of your saves made the first
time. Your own saves are never used by the server.

- The hero selected in it decides whether the game counts as **seasonal**. Select a hero of
  the kind your players use (in the normal game, before the first Host Server, or delete
  `server-save` and start Host Server again to copy your saves afresh). The hero leaves
  when the game starts, so all four places are free.
- Its Mods choices that change items must match your players': **Season** (Mods, World
  page), **Deckard Cain's gems** and **Kanai's Cube corruption**. They are copied from your
  own, in `mods.txt`. A player whose choices differ cannot see or enter the game
  ([LAN-COOP.md](LAN-COOP.md#playing)).
- Everyone must play the same release, and the same kind of copy (PS4 or Switch data).

## 3. From a source checkout

Without a release, configure a second build with `D3_HEADLESS_HOST=ON` and the same settings
as your game's build, then start it with the server settings:

```sh
cmake -S . -B build/server -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DD3_HEADLESS_HOST=ON \
  <the D3_ settings of your game's build>
cmake --build build/server --target d3
D3_SERVER_NO_HERO=1 D3_SERVER_CODE='three long words' D3_LDN_DATA_PORT=41758 \
  tools/run_headless_host.sh build/server/d3 /path/to/server-save "My Server"
```

On Windows, set the same variables with `set`, then run
`tools\run_headless_host.bat build\server\d3.exe C:\path\to\server-save "My Server"`.
[HEADLESS-HOST.md](HEADLESS-HOST.md) has more on this build.

## 4. Check the ports are open

Usually there is nothing to do: as it starts, the server asks your router to open its two
ports (UPnP), keeps them open while it runs and closes them when it stops. The log says how
that went:

| Line | Meaning |
|---|---|
| `router: opened TCP 41750 and UDP 41758 to 192.168.1.20` | done |
| `router: players add 203.0.113.7:41750#5d1c...e9` | the address to give players (step 5) |
| `router: no router with UPnP answered` | UPnP is off on your router (turn it on in its settings), or it has none: forward by hand |
| `router: it refused ...` | the router would not open that port, often because another computer already uses it: forward by hand, or stop the other one |
| `router: its own internet address ... is private` | another router, or your provider's NAT, is in front of yours. Forward the ports on the router in front too, or ask your provider for a public address |

The ports close when the server stops (Ctrl-C, `kill` or closing its window included; after
a crash they close by themselves within 20 minutes). `D3_SERVER_UPNP=0` stops the server
from asking the router.

### Forwarding by hand

On your router, forward these to the server computer's local address (for example
192.168.1.20):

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

- **The address**: the one in the `router: players add ...` line. Without that line,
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
- **Updating**: after you update the game, start Host Server: it builds the server again for
  the new release. Players must be on the same release.

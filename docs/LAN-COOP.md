# LAN play

The Switch version of the game can play with nearby consoles over their own wireless link
("Local Communication"). Here the same menus work between copies of the game on one home
network, or on a VPN: one player hosts, the others find the game and join their party, up
to four players. It is on in every build and release; picking **Local Communication** is
all it takes.

Nothing here talks to Nintendo's, Blizzard's or anyone else's servers, and the game is not
put online. Only the game's own local-wireless play is carried over the network, and
nothing listens on the network until a player picks Local Communication.

See [What has been checked](#what-has-been-checked) for how far it has been tested.

### Turning it off

The **LAN play** row at the end of Options > Multiplayer turns it off (or on again); it takes
effect at the next start. A build configured with `-DD3_MOD_LAN=` (or `0`) starts with it
off. Off, Local Communication reports that local wireless is unavailable, as the game did
before, and nothing listens on the network.

## Playing

Every player needs:

- a build of the same game version (2.7.7) and release, with LAN play on (the default);
- the same kind of build. Switch builds and PS4-only builds set up from a copy with the
  2.7.7 update play together: the PS4-only build then uses the game's own message and save
  formats, read from the update's `eboot.bin` (see [PS4-ONLY.md](PS4-ONLY.md)), so it counts
  as the Switch kind. A PS4-only build set up without the update (desktop v1 formats)
  numbers the game's data differently and plays only with builds like it. Each lists only
  games of its own kind;
- the same choice for the mods that add items: **Deckard Cain's gems** and **Kanai's Cube
  corruption** (the Mods rows whose items are saved with heroes) must be on for every
  player or off for every player. A copy with one of them on counts as another kind of
  build, so it lists only games with the same ones on;
- the same season (Season on the Mods menu's World page): the game itself refuses a
  player whose season differs when they choose **Enter Game**;
- their own hero and save folder. Saves are never shared or sent.

Then:

1. On every machine, open **Network Settings** (on the main menu, or the pause menu in a
   game) and pick **Local Communication**. From then on each player hosts their own game
   that the others can see.
2. To join someone, open the pause menu in a game and press **R** (View Players Nearby).
   The list shows the hosts on the network. Move into it with **Right**, pick the host and
   choose **Join Party**. The game leaves your own game and goes to the main menu with the
   party; **Enter Game** takes you to the host.
3. While the host is paused, the others are told they cannot enter until the host
   un-pauses.
4. A guest's **Quit** in the pause menu leaves the party's game; the host and the others
   play on.

### Firewalls

The host listens on the network while in Local Communication, so the system's firewall
may ask:

- **Windows** asks the first time; allow the game on **Private** networks, and check that
  your home network is set to Private (not Public).
- **macOS** asks only when its firewall is switched on (System Settings > Network >
  Firewall).
- **Linux** usually has no firewall in the way; with one (ufw, firewalld), open the ports
  below.

The ports: UDP and TCP 41750 to 41757 for finding and joining games, and one UDP port
per player for the game's traffic (any free port unless `D3_LDN_DATA_PORT` names one).

### When a game is not listed

Finding games sends a message to every computer on the network (a broadcast), to each
network adapter's own broadcast address, and to the computer itself. Some networks
do not pass broadcasts, for example guest Wi-Fi, a VPN, or a computer with several
adapters. Give the joining player's game the host's address. The easiest way is in the game:
**Options > Network Settings > LAN addresses**, then type the host's address (several are
separated by commas; `host:port` asks one port only). They are kept in `lan_peers.txt` in
the save folder, and Local Communication asks them from then on. This also works on phones,
which have no environment to set. With a VPN such as Tailscale, give each player's game the
others' VPN addresses, so whoever hosts is found.

Or start the game with `D3_LDN_PEERS` set (it adds to the addresses typed in the game):

```sh
D3_LDN_PEERS=192.168.1.20 ./build/macos-277/d3
```

On Windows, in a Command Prompt: `set D3_LDN_PEERS=192.168.1.20` and then start the game
from the same window. Several addresses are separated by commas; `host:port` asks one
port only.

The game prints what it does in lines starting with `ldn:` (on the terminal; a release keeps them in
`recompdata/logs/d3.log`):

| Line | Meaning |
|---|---|
| `hosting 'Name' on port 41750` | this copy is in Local Communication and can be joined |
| `scan found 1 game` | how many games the last look found |
| `not listing 'Name' at ...: it is a PS4-only build, and this is a Switch build` | a game of the other kind of build was found and left out: a PS4-only build set up without the 2.7.7 update. Run its setup again from a copy with the update |
| `not listing 'Name' at ...: it is a PS4-only build with Deckard Cain's gems on, and this is a PS4-only build` | the host has a mod that adds items on and this copy has it off (or the other way round); turn it the same way on both |
| `not listing a game at ...: it runs an older build of this game` | a copy of another release was found and left out |
| `joined 'Name' at ... as node 1` | the join worked |
| `the host at ... refused to let us join (...)` | the host said no, and why |
| `cannot reach the host at ...` | a firewall, or the host left |

### Settings

| Variable | Default | |
|---|---|---|
| `D3_LDN_PEERS` | none | hosts to ask directly, `host[:port],...`, as well as Network Settings' LAN addresses |
| `D3_LDN_PORT` | 41750 | the first of the 8 ports for finding and joining |
| `D3_LDN_DATA_PORT` | any free port | the UDP port for this player's game traffic |
| `D3_PLAYER_NAME` | the account's | the name others see in the list |

Several copies on one computer work too, each with its own save folder
(`D3_SAVE_DIR`): each host takes the next free port of the 8.

## How it works

On the Switch the game uses `nn::ldn`: one console creates a network and advertises its
party; the others scan, connect, and each get an address on that network. The game's
network library (DemonWare's ad hoc socket router) then sends its game traffic between
those addresses over UDP, encrypted with a key in the advertised party data.

[`src/nn/ldn/ldn.cpp`](../src/nn/ldn/ldn.cpp) does the same over the real network:

- Hosting listens on the control port: UDP to answer scans, TCP for players joining. Each
  scan reply carries the host's network information (with the game's advertised party
  data) and the kind of build: Switch (Switch builds, and PS4-only builds with the console's
  formats) or PS4-only (desktop v1 formats), and which of the mods that add items
  are on ("PS4-only+V" for a PS4-only build with Cain's gems).
- Joining connects over TCP. The host checks the kind of build, the passphrase, the
  local-wireless version and room in the party, then gives the player a node number and
  keeps every player told who is in the network. When the TCP connection closes, the
  player has left.
- Each player has an address on the session's own network (169.254.x.n), which stands for
  one UDP socket on their computer. [`src/nn/socket/socket.cpp`](../src/nn/socket/socket.cpp)
  joins the game's socket bound to its own session address to that real socket
  ([`ldn_lan.h`](../src/nn/ldn/ldn_lan.h)), so the game's own encrypted traffic goes to the
  other players and comes only from them. Every other socket stays as before: it reaches
  nothing.

With LAN play off, local wireless reports that the device is unavailable, as it did before.

## Safe use

Use it on networks you trust: your own, or a VPN between friends. Do not forward its ports
on your router, and allow it through the firewall on private networks only.

- The game's traffic is encrypted by the game itself. The finding and joining messages are
  not, and the passphrase the host checks is the game's own fixed one: anyone on the network
  who runs the game can see a host and join it.
- Every finding and joining message is checked for its exact size and form before it is
  used: its length must match what arrived, a network's counts, sizes, names and flags must
  be in range (the names and flags the game reads are put into a form it can trust), a
  player's network must stay the one it joined, and messages that are cut short, too long
  or of another version are dropped. [`tools/test_ldn.cpp`](../tools/test_ldn.cpp) feeds
  these checks valid, random, cut-short, lengthened and damaged messages under the address
  and undefined-behaviour sanitizers (millions of messages, no faults found).
- A scan request is as large as the host's answer, so a forged request cannot make a host
  send more than it received (no amplification).
- When the host is on a home network or a VPN, the players it lists must be too: a host
  cannot send the other players' game traffic to an address on the internet.
- A host closes a connection that has not asked to join within 5 seconds, so idle
  connections cannot take its places.
- The game's own receiving code (DemonWare's, for the encrypted game traffic and the
  advertised party data) has not been tested against deliberately malformed traffic.
- Saves stay on each computer; nothing reads or writes another player's files.

## LAN play with a PS4

**Experimental.** The PS4 version plays over a home network with its own LAN Play. **LAN Play
(PS4)** in Network Settings makes this copy speak it, so the two can play together. It is off
at every start until you pick it; picking Local Communication or an online server turns it
off again.

You need a build with Switch data, or a PS4-only build set up from a copy with the 2.7.7
update (it then keeps heroes in the console's own format; one set up without the update keeps
them in a format of its own and does not have the row), and the PS4 game at 2.7.7 with
**LAN Play** chosen in its Network Settings, on the same network.

- **To join the PS4**: pick **LAN Play (PS4)**, then **Find Game** on the main menu, then the
  PS4's game, then **Enter Game**.
- **To host**: pick **LAN Play (PS4)**; the PS4 finds your game under its own **Find Game**.

It uses UDP ports 1200 (finding games) and 3074 (playing), and only ever reaches addresses
on a home network, a VPN or this computer. `D3_PS4_LAN=1` chooses it from the start,
`D3_PS4_LAN_IP=<address>` names this computer's address when the wrong one is found, and
`D3_PS4_LAN_LOG=1` logs every datagram. The log's lines start with `ps4lan:`.

It was tested with the PS4 game's own code running on a PC, in both directions: finding,
joining, walking, killing an enemy and leaving, and, as a guest, dropping and picking up an
item. It has not been tested with a real PS4, nor with later acts, seasons or the Altar of
Rites. `src/nn/socket/ps4_lan.cpp`; build without it with `-DD3_MOD_PS4_LAN=OFF`.

## What has been checked

- Two copies on one Mac (Switch builds): finding the host, joining the party, playing in
  one game, the host's pause reaching the guest, and the guest leaving while the host
  plays on.
- A Mac and a Windows PC on one home network (PS4-only builds): finding each other,
  joining, and clearing a Nephalem Rift together.
- A Switch build and a PS4-only build leave each other's games out, and a host refuses the
  other kind (tested against a stand-in peer; desktop v1 PS4-only builds).
- A PS4-only build with the console's formats and a Switch build on one Windows PC, each
  hosting in turn: finding the game, joining, moving, killing monsters, picking up gold and
  items, and leaving.

- Two copies of a default PS4-only build on one Mac (no LAN option given when configuring),
  with the checks above: each hosting, finding the other, joining the party, playing in one
  game and the guest quitting while the host plays on. The host dropped short, old-version
  and random scans, answered a full-size one, and closed an idle connection after 5 seconds
  and one that announced an oversized message. With the LAN co-op row off, Local
  Communication opened nothing on the network.
- A Mac host with Deckard Cain's gems on and a Windows guest with them off (PS4-only
  builds): before the mods that add items counted as part of the kind of build, the guest
  was sent Cain's stock and crashed entering the host's game. With the mod on for both, the
  Windows guest entered the Mac's game. With this change, two copies on one Windows PC, one
  with the mod on and one with it off, left each other's game out (`not listing ... with
  Deckard Cain's gems on`); with it on for both, one joined the other and entered its game.

Not yet checked: a VPN, Linux, Switch builds on two computers, four players, and long
sessions.

### Builds of different versions

Copies whose finding and joining messages differ (version 3 since the checks above; LAN
co-op builds before them used version 2) do not list each other; the game logs
`not listing a game at ...: it runs an older build of this game` (or newer). Every player
needs the same release. Releases from before the mods that add items counted as part of
the kind of build always report a plain kind, so a newer copy with one of those mods on
leaves them out.

# Online play through a server

A [server with no hero](HEADLESS-HOST.md#experimental-a-server-with-no-hero) can be played
over the internet. Players type the server's address and its passcode:

- Nobody reaches the server's game or party without the passcode. Before a player has
  proved it, the server answers nothing but the handshake: no party, no names, no game
  traffic.
- Everything is encrypted: the messages that find and join the game, and every game
  packet.
- Everything goes through the server, so players never learn each other's addresses, and
  only the server needs open ports.
- A player can read only its own traffic. Each player's keys come from its own key exchange
  with the server, not from the passcode, so knowing the passcode does not let anyone read
  another player's traffic, live or recorded.

This is steps 1 to 3 of the plan for issue #17: players pick the server in the game's
Network Settings, or with settings. **To host a server, follow [HOSTING.md](HOSTING.md)**;
this page is the reference and the design.

## Running the server

Start the server as in [HEADLESS-HOST.md](HEADLESS-HOST.md), with these settings:

| Setting | Meaning |
|---|---|
| `D3_SERVER_CODE=<passcode>` | the passcode players must give. Setting it turns on encryption and relaying |
| `D3_LDN_DATA_PORT=41758` | a fixed port for the game's traffic, so it can be forwarded |

```sh
D3_SERVER_NO_HERO=1 D3_SERVER_CODE='a long passcode' D3_LDN_DATA_PORT=41758 \
  tools/run_headless_host.sh build/headless-host/d3 /path/to/server-save MyServer
```

On first start the server makes its key, `server-key.txt` in its save folder. Keep that file
private and keep it: it is how players know they reached your server. The log shows the key
and what players should set:

```
ldn: passcode required; traffic encrypted and relayed. Key fingerprint CWBN-FDEA-SAYT-FJ24
ldn: players join with D3_ONLINE_SERVER=<this server's address>:41750#5d1c... and D3_ONLINE_CODE=<the passcode>
```

The server asks the router in front of it to open **TCP 41750** and its UDP game port
(UPnP: `src/nn/ldn/upnp.cpp`, logged as `router:` lines). The mappings last 20 minutes,
are renewed every 5 while it runs, and are removed when it stops, Ctrl-C and `kill`
included; a server that crashes leaves them for 20 minutes at most. `D3_SERVER_UPNP=0` turns
it off; `D3_UPNP_ROUTER=http://...` names the router's description for a router that does
not answer the search. Where the router will not, forward those two ports
to the server's computer by hand. Allow the same in its firewall. (UDP 41750 is not needed: a server
with a passcode does not answer LAN scans.)

After 5 wrong passcodes in a minute from one address, the server refuses that address for
the rest of the minute. To change the passcode, restart the server with the new one: every
player is disconnected and must give the new one.

## Joining from the game's menu

Open **Network Settings** (the main menu's network button). In place of Blizzard's Online,
which a computer cannot reach, it lists:

- each server you added, by name and address;
- **Add online server**: type the server's address (`host`, `host:port`, or the
  `host:port#key` the owner gave you), then its passcode. The passcode shows as stars;
- **Remove an online server** (once you have one): asks about each server in turn;
- **LAN addresses**: other players' addresses that LAN play asks directly, for a VPN such as
  Tailscale ([LAN-COOP.md](LAN-COOP.md#when-a-game-is-not-listed));
- **LAN Play (PS4)** (builds with Switch data, and PS4-only builds set up with the 2.7.7 update): play with a PS4 on your network, see
  [LAN play with a PS4](LAN-COOP.md#lan-play-with-a-ps4);
- **Local Communication**: LAN play, as before.

While "Connecting" shows, the game checks the passcode with the server. Then it switches to
Local Communication, which now lists only that server's game: join it as usual. Picking
Local Communication goes back to the LAN.

On a first visit without a `#key`, the game shows the server's key fingerprint before it
sends the passcode. Check it with the server's owner (the server's log shows it), then
accept: the key is kept with the address, and the game refuses the server if its key ever
changes. A wrong passcode asks you to type it again.

The list is `servers.txt` in the save folder, a line for each server: its name, its
address with the key, and the passcode, separated by tabs. Passcodes are remembered so you
are not asked again; the file stays on your computer, so keep the save folder private. A
saved server whose passcode stopped working asks for it again.

The mod is `D3_MOD_ONLINE_MENU` (on unless built with `-DD3_MOD_ONLINE_MENU=OFF`; it needs
`D3_MOD_NAME_ENTRY`).

## Joining with settings

Or start the game with the server's address and the passcode:

```sh
D3_ONLINE_SERVER='play.example.net:41750#5d1c...' D3_ONLINE_CODE='a long passcode' ./build/macos-277/d3
```

On Windows, in a Command Prompt: `set D3_ONLINE_SERVER=...` and `set D3_ONLINE_CODE=...`,
then start the game from that window.

Then pick **Local Communication** as for LAN play: the game asks only that server what it
hosts, and lists its party if the passcode is right. Join it as usual. Players need nothing
forwarded.

The part after `#` is the server's key. With it, the game refuses any other server at that
address before it uses the passcode. Without it, the game trusts the key it finds on the
first visit and remembers it in `online-servers.txt` in the save folder. Check the
fingerprint the log shows (`first visit to ...: its key's fingerprint is ...`) with the
server's owner. If the key ever changes, the game refuses the server and says so. If the
owner really made a new key, delete that server's line from `online-servers.txt`.

Each copy also makes a key of its own, `player-key.txt` in the save folder.

What the log says when joining fails:

| Line | Meaning |
|---|---|
| `wrong passcode (D3_ONLINE_CODE)` | the server refused the passcode. The game waits 30 seconds before asking again |
| `its key is not the one in D3_ONLINE_SERVER` | another server answered at that address |
| `its key changed since the last visit` | see above |
| `no answer (too many wrong passcodes ...)` | the server is refusing this address for a minute, or it has no passcode set |
| `names a server with a passcode (it has a #key): set D3_ONLINE_CODE` | `D3_ONLINE_SERVER` has a key but `D3_ONLINE_CODE` is not set |

## Without a passcode

`D3_SERVER_RELAY=1` on the server relays traffic without a passcode or encryption, and
players then join with `D3_ONLINE_SERVER` alone (no `#key`, no `D3_ONLINE_CODE`). Anyone
who knows the address can join that way, so use it only on networks you trust.

## How it works

`src/nn/ldn/secure.cpp` and `src/nn/ldn/ldn.cpp`.

**The handshake.** The player opens the TCP connection and runs a Noise handshake,
`Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b` ([noiseprotocol.org](https://noiseprotocol.org/)):
the player sends a fresh key, the server answers with its own fresh key and its long-term
key, and the player checks that key against the pin before it sends its own key and the
proof of the passcode. The passcode goes in as the pre-shared key, after Argon2id
(64 MiB, 3 passes) with the server's public key as the salt, so each guess costs time. A
server that is not the pinned one learns nothing it could guess the passcode from. The
server only learns a wrong passcode from the player's last message, says so in the clear
(it has no key for that player), and closes the connection.

**Control messages.** After the handshake, every finding and joining message from LAN play
travels encrypted in frames (`[u32 length][ciphertext]`). The scan a LAN does by broadcast is
a message on this connection. The server's party details, which include the game's own
DemonWare key, are only sent this way.

**Game packets.** From the same handshake, each player and the server get a pair of keys for
game packets: `[0xd4][from][to][u64 counter][the game's packet, encrypted][tag]`, the first 11
bytes authenticated too. The counter is the nonce, and the receiver drops any counter it has
taken already or that is more than 64 behind the newest, so packets cannot be replayed. The
server opens each player's packet with that player's keys, and seals what it passes on with
the recipient's. It learns a player's port (home routers change it) only from packets that
open. A packet in the clear is dropped.

**Relaying.** The server tells players no one's address (every player's address is sent as
0), and each player sends everything to the server, which passes on what is for someone
else. The server checks that a packet comes from the address its player joined from and
opens with its keys. Players send a keep-alive every 5 seconds so their routers keep letting
the server's packets in. Packets between two players take one extra hop. They are passed on
as the server's game reads its network, 60 times a second.

**Cryptography.** The primitives (X25519, ChaCha20, Poly1305, BLAKE2b, Argon2id) come from
[Monocypher](https://monocypher.org/) 4.0, in `src/nn/ldn/monocypher/` (BSD-2-Clause or
CC0). `tools/test_secure.py` checks the handshake's messages and keys, the encryption and the
passcode's key against an independent Python implementation built on the `cryptography`
package.

**Tests.** `tools/test_secure.cpp` covers the handshake (a wrong passcode, a wrong key, every
damaged byte of every message), the encryption and the packet counters.
`tools/test_ldn.cpp` runs a server with a passcode in a child process against a player
through the game's own calls: scans without the passcode find nothing, a join in the clear is
not answered, a wrong pin and a wrong passcode are refused, the right one finds, joins and
exchanges sealed packets, and a packet in the clear is dropped. It also feeds random
handshakes to the server and random packets to both sides.

## Not done yet

- New keys during long sessions (rekeying), banning players by key, and invite codes
  (step 4).

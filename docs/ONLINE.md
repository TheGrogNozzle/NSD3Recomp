# Online play through a server

A [server with no hero](HEADLESS-HOST.md#experimental-a-server-with-no-hero) can be played
over the internet: players type the server's address, and everything they send goes through
the server. Players never learn each other's addresses, and only the server needs an open
port.

This is step 1 of the plan for issue #17. Not done yet: a passcode, and encryption of the
traffic (step 2); typing the address in the game's own menus instead of a setting (step 3).
Until step 2, anyone who knows the address can join, as on a LAN, so share it only with
people you trust.

## Running the server

Start the server as in [HEADLESS-HOST.md](HEADLESS-HOST.md), with two more settings:

| Setting | Meaning |
|---|---|
| `D3_SERVER_RELAY=1` | relay the game's traffic: players send only to the server, which passes on what is for someone else, and tells no player anyone's address |
| `D3_LDN_DATA_PORT=41758` | a fixed port for the game's traffic, so it can be forwarded |

```sh
D3_SERVER_NO_HERO=1 D3_SERVER_RELAY=1 D3_LDN_DATA_PORT=41758 \
  tools/run_headless_host.sh build/headless-host/d3 /path/to/server-save MyServer
```

On the router in front of the server, forward **TCP 41750**, **UDP 41750** and **UDP 41758**
to the server's computer, and allow the same in its firewall. The log says
`relaying the game's traffic` when the relay is on.

## Joining

Start the game with the server's address in `D3_ONLINE_SERVER` (a name or an address, and
`:port` if the server's control port is not 41750):

```sh
D3_ONLINE_SERVER=play.example.net ./build/macos-277/d3
```

On Windows, in a Command Prompt: `set D3_ONLINE_SERVER=play.example.net` and then start the
game from that window.

Then pick **Local Communication** as for LAN play. With `D3_ONLINE_SERVER` set, the game looks
for games only at that server, not on the local network. Join its party as usual. Players
need nothing forwarded: a home router lets the server's answers back in.

## How it works

`src/nn/ldn/ldn.cpp`. A relaying host sends every player's address and port as 0 in its join
answers and updates; a player that sees that knows the network is relayed. Each of the game's
datagrams then carries three bytes in front: a mark, the node it is from and the node it is for
(or every node). A player sends everything to the server. The server checks that the sender's
node is a player who joined from that address, passes on what is for other players with the
sender's node in front, and gives the rest to its own game. A player takes datagrams only from
the server, and only those for itself or for everyone.

Home routers often change the port a player's datagrams come from, so the server takes a
player's port from its datagrams, not from the join. Each player sends a small keep-alive to
the server every 5 seconds, so its router keeps letting the server's datagrams in.

Packets between two players take one extra hop through the server. Datagrams are passed on as
the server's game reads its network, 60 times a second.

`tools/test_ldn.cpp` covers relaying with real sockets (passing on, refusing other senders,
learning a port) and feeds random relayed datagrams to both sides.

// The local-wireless session's game traffic, for nn::socket (src/nn/socket/socket.cpp).
//
// The game's local-wireless code (DemonWare's ad hoc router) gives every player an address
// on the session's own little network and sends UDP between those addresses, all on one
// port. On the Switch that network is the consoles' wireless link; here (src/nn/ldn/ldn.cpp)
// it exists only inside the program: each player's address stands for one UDP socket on a
// real computer. The game's socket bound to its own session address is joined to that real
// socket, and what it sends can only reach the other players in the session.
//
// Addresses are IPv4 in network byte order, as in the game's sockaddr_in.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Whether the address is this player's own address in the current session.
int d3_ldn_is_own_address(uint32_t address);

// Sends one datagram to the player at the session address (or to every other player for
// the session's broadcast address). Datagrams for no player in the session are dropped.
void d3_ldn_send(const void * data, size_t size, uint32_t address);

// Receives one datagram from a player in the session, giving the sender's session
// address; anything from elsewhere is dropped. -1 when nothing is waiting.
long d3_ldn_receive(void * buffer, size_t size, uint32_t * from);

#ifdef __cplusplus
}
#endif

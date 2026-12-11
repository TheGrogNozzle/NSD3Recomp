// LAN play with a PS4 (D3_MOD_PS4_LAN): the network as the game sees it while
// "LAN Play (PS4)" is chosen in Network Settings. Off, nothing here is used and the port
// reports no network, as before (src/nn/nifm/nifm.cpp, src/nn/socket/socket.cpp).
//
// The game's own LAN code, which the Switch version switches off, then runs over real UDP
// sockets (src/nn/socket/ps4_lan.cpp), which only ever reach addresses on a home network, a
// VPN or this computer.
//
// Addresses and ports are in network byte order.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Whether the mode is on: picked in the menu, or D3_PS4_LAN=1 at the start.
int d3_ps4_lan_active(void);
void d3_ps4_lan_set(int on);

// This computer's LAN address (D3_PS4_LAN_IP, or the adapter's). 0 when there is none.
int d3_ps4_lan_config(uint32_t * address, uint32_t * mask, uint32_t * gateway);

// Real UDP sockets: a slot number, or -1. The calls return 0 or a byte count, or a negative
// error number as the game's network library tests them (-11 is "nothing yet").
int d3_ps4_lan_open(void);
void d3_ps4_lan_close(int slot);
int d3_ps4_lan_bind(int slot, uint32_t address, uint16_t port);
long d3_ps4_lan_send(int slot, const void * data, size_t size, uint32_t address, uint16_t port);
long d3_ps4_lan_receive(int slot, void * buffer, size_t size, uint32_t * address, uint16_t * port);

#ifdef __cplusplus
}
#endif

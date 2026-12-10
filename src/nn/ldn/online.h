// Online play's server, chosen in the game's Network Settings (src/mods/online_menu.cpp)
// instead of D3_ONLINE_SERVER and D3_ONLINE_CODE. See docs/ONLINE.md.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// The server Local Communication then asks ("host[:port][#key]") and its passcode; a null
// server goes back to D3_ONLINE_SERVER and D3_ONLINE_CODE (none: the LAN, as before).
void d3_online_select(const char * server, const char * passcode);

// The LAN addresses typed in Network Settings (lan_peers.txt in the save folder): asked
// directly by Local Communication's scans as well as D3_LDN_PEERS, "host[:port]" separated by
// commas. Get answers 0 when none were ever typed; set keeps the text (empty: none).
int d3_lan_peers_get(char * out, int size);
int d3_lan_peers_set(const char * text);

enum {
    D3_ONLINE_OK = 0,
    D3_ONLINE_NEW_KEY,        // first visit, no key given: the key, to show the player
    D3_ONLINE_WRONG_CODE,
    D3_ONLINE_KEY_CHANGED,    // not the key given (or remembered)
    D3_ONLINE_NO_ANSWER,      // cannot reach it, or it refuses this address for a while
    D3_ONLINE_BAD_ADDRESS,
    D3_ONLINE_OTHER,          // see message
};

struct d3_online_result {
    int status;
    char message[256];        // for people, when not D3_ONLINE_OK
    char key[65];             // the server's key as 64 hex digits, once known
    char fingerprint[24];     // its fingerprint, once known
    char name[33];            // the server's name (its party's host), with D3_ONLINE_OK
};

// Asks the server ("host[:port][#key]") whether the passcode is right. A server without
// #key whose key is not yet known is not sent the passcode: the answer is D3_ONLINE_NEW_KEY
// with its key, for the player to accept (and add as #key). Blocks for a few seconds at
// most; may be called from any thread.
void d3_online_check(const char * server, const char * passcode, struct d3_online_result * out);

// The same check on a thread of its own, for the game's menu: start it, then poll each
// frame until it answers 1 with the result. Starting again while one runs answers 0.
int d3_online_check_start(const char * server, const char * passcode);
int d3_online_check_poll(struct d3_online_result * out);

#ifdef __cplusplus
}
#endif

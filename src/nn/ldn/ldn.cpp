// nn::ldn: local wireless play, carried over the computers' own network.
//
// On the Switch, local wireless links nearby consoles directly: one console creates a
// network (the access point) and advertises its party, the others scan for it and join
// (stations), and every console gets an address on that network. The game's ad hoc code
// (DemonWare's bdSocketRouterAdHoc, the party in X/Client/Console/Online.cpp) then sends
// its encrypted game traffic between those addresses over UDP.
//
// Here the same calls work between copies of the game on a LAN (or a VPN):
//
//  - Hosting listens on the control port (D3_LDN_PORT, default 41750, or the first free
//    one of the 8 from there): UDP for scans, TCP for players joining. It listens only
//    while a local-wireless game is hosted. (As on the Switch, every player in Local
//    Communication hosts their own network until they join someone else's.)
//  - Scanning sends a scan request to those 8 ports at the LAN's broadcast address, at
//    this computer, and at every address in D3_LDN_PEERS ("host[:port],..."; for a VPN),
//    and lists the networks that answer.
//  - Joining connects to the host over TCP. The host gives the new player a node number;
//    while it stays connected the host tells every player who is in the network.
//  - Each player's session address (169.254.x.<node + 1>) stands for one UDP socket on its
//    computer (D3_LDN_DATA_PORT, default any free port). src/nn/socket/socket.cpp joins
//    the game's socket bound to its own session address to that socket (ldn_lan.h); game
//    traffic goes only to and from the players in the network.
//
// Nothing here talks to Nintendo's or Blizzard's services, and nothing listens unless the
// player picks Local Communication and so hosts. The game's own traffic is encrypted by
// DemonWare (DTLS with a key in the advertised party data); the control messages here are
// not, so this is for networks the players trust. Every message is checked for size and
// form before it is used (tools/test_ldn.cpp feeds the checks random and damaged messages).
#include "compat/d3_mod_settings.h"
#include "nn/nn_types.h"
#include "ldn_lan.h"
#include "online.h"
#include "secure.h"
#include "upnp.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <mstcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
typedef SOCKET RawSocket;
static const RawSocket kNoSocket = INVALID_SOCKET;
#define d3_close_socket closesocket
#define d3_poll WSAPoll
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int RawSocket;
static const RawSocket kNoSocket = -1;
#define d3_close_socket close
#define d3_poll poll
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <random>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

// ---- The game's structures (their layouts; only the fields used here are named) ----

namespace nn { namespace ldn {

struct Ipv4Address { uint32_t raw; };   // host byte order: 169.254.1.2 is 0xa9fe0102
struct SubnetMask { uint32_t raw; };

enum State {
    State_None = 0,
    State_Initialized = 1,
    State_AccessPoint = 2,
    State_AccessPointCreated = 3,
    State_Station = 4,
    State_StationConnected = 5,
    State_Error = 6,
};

struct NetworkConfig {
    uint64_t localCommunicationId;
    uint8_t reserved1[2];
    uint16_t sceneId;
    uint8_t reserved2[4];
    int16_t channel;
    int8_t nodeCountMax;
    uint8_t reserved3;
    int16_t localCommunicationVersion;
    uint8_t reserved4[10];
};
static_assert(sizeof(NetworkConfig) == 0x20, "NetworkConfig");

struct SecurityConfig {
    uint16_t securityMode;
    uint16_t passphraseSize;
    uint8_t passphrase[64];
};
static_assert(sizeof(SecurityConfig) == 0x44, "SecurityConfig");

struct UserConfig {
    char userName[33];
    uint8_t reserved[15];
};
static_assert(sizeof(UserConfig) == 0x30, "UserConfig");

struct ScanFilter {
    uint64_t localCommunicationId;   // the network id's intent: communication id first
    uint8_t restOfNetworkId[0x18];
    uint8_t other[0x3c];
    uint32_t flag;                   // bit 0: match the communication id
};
static_assert(sizeof(ScanFilter) == 0x60, "ScanFilter");

struct NodeLatestUpdate {
    int8_t stateChange;              // 1: connected, 2: disconnected, 3: both
    uint8_t reserved[7];
};

struct NodeInfo {
    uint32_t ipv4Address;
    uint8_t macAddress[6];
    int8_t nodeId;
    bool isConnected;
    char userName[33];
    uint8_t reserved1;
    int16_t localCommunicationVersion;
    uint8_t reserved2[16];
};
static_assert(sizeof(NodeInfo) == 0x40, "NodeInfo");

struct NetworkInfo {
    // Network id: the intent (communication and scene ids), then the session's random id.
    uint64_t localCommunicationId;
    uint8_t reserved1[2];
    uint16_t sceneId;
    uint8_t reserved2[4];
    uint8_t sessionId[16];
    // Common information: the access point's MAC address and SSID, the channel.
    uint8_t bssid[6];
    uint8_t ssidLength;
    char ssid[33];
    int16_t channel;
    int8_t linkLevel;
    uint8_t networkType;
    uint8_t reserved3[4];
    // The local-wireless part.
    uint8_t serverRandom[16];
    uint16_t securityMode;
    uint8_t stationAcceptPolicy;
    uint8_t reserved4[3];
    int8_t nodeCountMax;
    int8_t nodeCount;
    NodeInfo nodes[8];
    uint8_t reserved5[2];
    uint16_t advertiseDataSize;
    uint8_t advertiseData[384];
    uint8_t reserved6[148];
};
static_assert(sizeof(NetworkInfo) == 0x480, "NetworkInfo");
static_assert(offsetof(NetworkInfo, bssid) == 0x20 && offsetof(NetworkInfo, channel) == 0x48 &&
              offsetof(NetworkInfo, serverRandom) == 0x50 && offsetof(NetworkInfo, nodes) == 0x68 &&
              offsetof(NetworkInfo, advertiseDataSize) == 0x26a && offsetof(NetworkInfo, advertiseData) == 0x26c,
              "NetworkInfo layout");

enum ConnectOption { ConnectOption_None };

}}  // namespace nn::ldn

using namespace nn::ldn;

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp

namespace {

const int kNodes = 8;
const int kControlPorts = 8;       // hosts on one computer take the next free port
const uint32_t kMagic = 0x4e4c3344;   // "D3LN"
// 2: scan replies and joins carry the kind of build (BuildKind). 3: a scan request is as large
// as its reply, so a host's answer to a forged request is no larger than the request (no
// amplification).
const uint8_t kVersion = 3;
// Which game data this copy runs. A Switch build and a PS4-only build number the game's
// data differently (generated from different files), so one cannot play in the other's
// game: scans leave out games of the other kind, and hosts refuse their players.
// A PS4-only build made with the console's own message formats (read from the copy's
// eboot.bin, cmake/Decomp.cmake) numbers its messages and saved heroes as the Switch builds do,
// so it plays with them; one made with the desktop v1 formats plays only with its own kind.
#if defined(D3_NO_SWITCH) && !defined(D3_CONSOLE_FORMATS)
const char kBuildBase[] = "PS4-only";
#else
const char kBuildBase[] = "Switch";
#endif
// The mods whose items are saved with heroes (the Mods rows marked "!", src/mods/mod_rows.h).
// Each adds things of its own to the game: Cain's gems put a vendor in New Tristram and new
// items in the item table. Copies that differ in them cannot share a game (a player without
// the vendor mod is sent Cain's stock but has no shop for it), so they count as part of the
// kind of build: "PS4-only+V" is a PS4-only build with Cain's gems on.
struct ItemMod {
    const char * setting;
    char letter;
    const char * label;
};
const ItemMod kItemMods[] = {
    {"vendor", 'V', "Deckard Cain's gems"},
    {"corrupt", 'C', "Kanai's Cube corruption"},
};
const size_t kBuildSize = 16;
// This copy's kind of build, as scan replies and joins carry it (kBuildSize bytes, ending in
// zeros). The mods are read as the game started, as they stay until the next start.
const char * BuildKind()
{
    static const std::string kind = [] {
        std::string s = kBuildBase;
        std::string letters;
        for (const ItemMod & m : kItemMods)
        {
            if (d3_mod_start_on(m.setting))
            {
                letters += m.letter;
            }
        }
        if (!letters.empty())
        {
            s += "+" + letters;
        }
        s.resize(kBuildSize, '\0');
        return s;
    }();
    return kind.c_str();
}
// A kind of build for people: "PS4-only build with Deckard Cain's gems on".
std::string KindText(const char * kind)
{
    std::string text(kind, strnlen(kind, kBuildSize));
    size_t plus = text.find('+');
    if (plus == std::string::npos)
    {
        return text + " build";
    }
    std::string mods;
    for (size_t i = plus + 1; i < text.size(); i++)
    {
        const char * label = nullptr;
        for (const ItemMod & m : kItemMods)
        {
            label = m.letter == text[i] ? m.label : label;
        }
        mods += (mods.empty() ? "" : " and ") + std::string(label ? label : "an unknown mod");
    }
    return text.substr(0, plus) + " build with " + mods + " on";
}
const size_t kMaxMessage = 8192;
// A relayed network's game datagrams (D3_SERVER_RELAY): [kRelayMark][from node][to node][the
// game's datagram]. Players send only to the host, which passes on what is for someone else;
// "to" is a node, kRelayAll (every other player) or kRelayKeepAlive (nothing for the game:
// keeps a home router's mapping open, and tells the host where the player's datagrams come
// from).
const uint8_t kRelayMark = 0xd3;
const size_t kRelayHeader = 3;
const uint8_t kRelayAll = 0xff;
const uint8_t kRelayKeepAlive = 0xfe;
const int kKeepAliveMs = 5000;
// A server with a passcode (D3_SERVER_CODE, docs/ONLINE.md) speaks only after a Noise
// handshake (secure.h) on its TCP connection: frames [u32 length][bytes], first the three
// handshake messages, then each message above encrypted. Its game datagrams are sealed:
// [kSealedMark][from][to][u64 counter][the game's datagram, encrypted][tag]; the first 11
// bytes are authenticated too.
const uint8_t kSealedMark = 0xd4;
const size_t kSealedHeader = kRelayHeader + 8;
const size_t kMaxFrame = kMaxMessage + d3secure::kTagSize;
const char kPrologue[] = "D3LN online 1";
// A server refuses an address for a minute after this many wrong passcodes in one, and
// keeps at most this many connections per address that have not joined.
const int kMaxFailures = 5;
const int kFailureWindowMs = 60000;
const int kMaxPendingPerAddress = 4;
enum : uint8_t { MSG_SCAN = 1, MSG_SCAN_REPLY = 2, MSG_JOIN = 3, MSG_ACCEPT = 4, MSG_UPDATE = 5, MSG_REJECT = 6 };
// The exact sizes of the UDP messages, length field included: a scan reply is the header,
// the control port, the network and the kind of build; a scan request is padded to the same
// size.
const size_t kHeaderSize = 4 + 4 + 1 + 1;
const size_t kScanReplySize = kHeaderSize + 2 + sizeof(NetworkInfo) + kBuildSize;
const size_t kScanSize = kScanReplySize;
// A player's join message: data port, version, passphrase size and passphrase, name, kind of
// build.
const size_t kJoinBody = 2 + 2 + 2 + 64 + 33 + kBuildSize;
// How long a connection may stay open on the host without asking to join.
const int kJoinTimeoutMs = 5000;

// Module 203 (ldn) results.
nn::Result LdnResult(uint32_t description) { return nn::Result{203u | description << 9}; }
nn::Result Unavailable() { return LdnResult(16); }      // the device is not available
nn::Result InvalidState() { return LdnResult(32); }
nn::Result ConnectionFailed() { return LdnResult(64); }
nn::Result NotFound() { return LdnResult(96); }

struct Peer {                         // where a node's session address really is
    bool used = false;
    uint32_t address = 0;             // network byte order
    uint16_t port = 0;                // network byte order
};

// A connection's stage, with a server that has a passcode.
enum Stage { STAGE_PLAIN, STAGE_WAIT_1, STAGE_WAIT_3, STAGE_SECURE };

struct Connection {                   // a TCP control connection
    RawSocket socket = kNoSocket;
    std::vector<uint8_t> input;       // as it arrived
    int node = -1;                    // the host's: which node it is, once joined
    uint32_t address = 0;
    std::chrono::steady_clock::time_point opened = std::chrono::steady_clock::now();
    Stage stage = STAGE_PLAIN;
    std::shared_ptr<d3secure::Handshake> handshake;
    d3secure::Cipher send, receive;   // once STAGE_SECURE
    d3secure::DatagramKeys datagrams;
    std::vector<uint8_t> clear;       // decrypted messages, once STAGE_SECURE
    int plainReject = -1;             // player: a server's reason given in the clear (a wrong passcode)
    bool closing = false;             // host: refused; open a moment longer, so the refusal is read
};

struct Found {                        // a network a scan found
    NetworkInfo info;
    uint32_t address;                 // where its host answered from (network order)
    uint16_t port;                    // its control port (network order)
    bool secure = false;              // a server with a passcode (D3_ONLINE_CODE)
};

std::recursive_mutex g_lock;
State g_state = State_None;
bool g_host = false;
int g_ownNode = -1;
NetworkInfo g_info;
Peer g_peers[kNodes];
// The keys of each player's game datagrams (host: per player; station: [0], with the host).
d3secure::DatagramKeys g_seals[kNodes];
// Host with a passcode: its key pair and the passcode's key.
bool g_secureHost = false;
uint8_t g_serverSecret[32];
uint8_t g_serverPublic[32];
uint8_t g_serverPsk[32];
struct Failures {
    uint32_t address;
    int count;
    std::chrono::steady_clock::time_point since;
};
std::vector<Failures> g_wrongPasscodes;
int8_t g_changes[kNodes];
uint8_t g_advertise[384];
uint16_t g_advertiseSize = 0;
SecurityConfig g_security;
// Host: relays the game's traffic, and tells players no one's address (D3_SERVER_RELAY).
// Station: the host it joined does that, so everything goes to the host.
bool g_relay = false;
std::chrono::steady_clock::time_point g_keptAlive;   // station: when it last sent a keep-alive
RawSocket g_data = kNoSocket;         // this player's game traffic
uint16_t g_dataPort = 0;              // its real port (network order)
RawSocket g_discovery = kNoSocket;    // host: answers scans
RawSocket g_listen = kNoSocket;       // host: accepts players
uint16_t g_controlPort = 0;           // host: the port both listen on (network order)
std::vector<Connection> g_connections;   // host: players (and players still joining); station: the host
std::vector<Found> g_found;
std::thread g_thread;
std::atomic<bool> g_running{false};

void Log(const char * format, ...) __attribute__((format(printf, 1, 2)));
void Log(const char * format, ...)
{
    va_list args;
    va_start(args, format);
    fputs("ldn: ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
}

std::string AddressText(uint32_t address, uint16_t port)
{
    const uint8_t * b = reinterpret_cast<const uint8_t *>(&address);
    char text[32];
    snprintf(text, sizeof(text), "%u.%u.%u.%u:%u", b[0], b[1], b[2], b[3], ntohs(port));
    return text;
}

uint16_t EnvPort(const char * name, uint16_t fallback)
{
    const char * text = getenv(name);
    long value = text && *text ? strtol(text, nullptr, 10) : fallback;
    return static_cast<uint16_t>(value > 0 && value < 65536 ? value : fallback);
}

bool StartSockets()
{
#ifdef _WIN32
    static bool started = false;
    if (!started)
    {
        WSADATA data;
        started = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    return started;
#else
    return true;
#endif
}

void NonBlocking(RawSocket s)
{
#ifdef _WIN32
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
#endif
}

// The heartbeat of a control connection. A player and the host send nothing to each other
// while the network is unchanged, so a host whose machine lost power or left the network
// went unnoticed for many minutes. With TCP keepalive the system checks the other end after
// kKeepIdleS quiet seconds, every kKeepIntervalS, and closes the connection after kKeepCount
// unanswered checks (about 15 s in all): a player then sees "the host left" and the game
// returns to the menu, and the host frees the player's place. It adds nothing to the
// protocol, so copies with and without it still play together.
const int kKeepIdleS = 5;
const int kKeepIntervalS = 2;
const int kKeepCount = 5;

void KeepAlive(RawSocket s)
{
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char *>(&on), sizeof(on));
#ifdef _WIN32
    // Windows sends 10 checks; an interval of a second gives about the same 15 s.
    tcp_keepalive values = {1, kKeepIdleS * 1000u, 1000u};
    DWORD returned = 0;
    WSAIoctl(s, SIO_KEEPALIVE_VALS, &values, sizeof(values), nullptr, 0, &returned, nullptr, nullptr);
#else
    int idle = kKeepIdleS, interval = kKeepIntervalS, count = kKeepCount;
#ifdef __APPLE__
    setsockopt(s, IPPROTO_TCP, TCP_KEEPALIVE, &idle, sizeof(idle));
#else
    setsockopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
#endif
    setsockopt(s, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
    setsockopt(s, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
#endif
}

void CloseSocket(RawSocket & s)
{
    if (s != kNoSocket)
    {
        d3_close_socket(s);
        s = kNoSocket;
    }
}

// A UDP socket on every interface at the port (0: any), non-blocking. Its port in *bound.
RawSocket OpenUdp(uint16_t port, uint16_t * bound, bool broadcast)
{
    RawSocket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kNoSocket)
    {
        return kNoSocket;
    }
    int on = 1;
    if (broadcast)
    {
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&on), sizeof(on));
    }
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    socklen_t length = sizeof(a);
    if (bind(s, reinterpret_cast<sockaddr *>(&a), sizeof(a)) != 0 || getsockname(s, reinterpret_cast<sockaddr *>(&a), &length) != 0)
    {
        CloseSocket(s);
        return kNoSocket;
    }
    NonBlocking(s);
#ifdef _WIN32
    // Windows reports a datagram that found no listener (a player who just left) as an
    // error on the next receive; it is not one here.
    BOOL off = FALSE;
    DWORD bytes = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &bytes, nullptr, nullptr);
#endif
    if (bound)
    {
        *bound = a.sin_port;
    }
    return s;
}

RawSocket OpenListener(uint16_t port)
{
    RawSocket s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == kNoSocket)
    {
        return kNoSocket;
    }
#ifndef _WIN32
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#endif
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, reinterpret_cast<sockaddr *>(&a), sizeof(a)) != 0 || listen(s, kNodes) != 0)
    {
        CloseSocket(s);
        return kNoSocket;
    }
    NonBlocking(s);
    return s;
}

// ---- Messages: [u32 length][u32 magic][u8 version][u8 type][body], little-endian ----

struct Writer {
    std::vector<uint8_t> bytes;
    explicit Writer(uint8_t type)
    {
        Put32(0);
        Put32(kMagic);
        bytes.push_back(kVersion);
        bytes.push_back(type);
    }
    void Put(const void * data, size_t size)
    {
        const uint8_t * p = static_cast<const uint8_t *>(data);
        bytes.insert(bytes.end(), p, p + size);
    }
    void Put32(uint32_t v) { Put(&v, 4); }
    void Put16(uint16_t v) { Put(&v, 2); }
    void Put8(uint8_t v) { bytes.push_back(v); }
    const std::vector<uint8_t> & Done()
    {
        uint32_t length = static_cast<uint32_t>(bytes.size() - 4);
        memcpy(bytes.data(), &length, 4);
        return bytes;
    }
};

struct Reader {
    const uint8_t * p;
    size_t left;
    bool ok = true;
    Reader(const uint8_t * data, size_t size) : p(data), left(size) {}
    void Get(void * out, size_t size)
    {
        if (!ok || left < size)
        {
            ok = false;
            memset(out, 0, size);
            return;
        }
        memcpy(out, p, size);
        p += size;
        left -= size;
    }
    uint32_t Get32() { uint32_t v; Get(&v, 4); return v; }
    uint16_t Get16() { uint16_t v; Get(&v, 2); return v; }
    uint8_t Get8() { uint8_t v; Get(&v, 1); return v; }
};

// Checks a message's header (after its length); its type in *type.
bool Header(Reader & r, uint8_t * type)
{
    bool ok = r.Get32() == kMagic;
    ok = r.Get8() == kVersion && ok;
    *type = r.Get8();
    return ok && r.ok;
}

// A whole datagram: its length field must say what arrived, and its header must be ours.
// Leaves r after the header.
bool Datagram(const uint8_t * data, size_t size, Reader & r, uint8_t * type)
{
    uint32_t length;
    if (size < kHeaderSize)
    {
        return false;
    }
    memcpy(&length, data, 4);
    if (length != size - 4)
    {
        return false;
    }
    r = Reader(data + 4, size - 4);
    return Header(r, type);
}

// ---- Checking what the other copies send ----

// Whether the address may be a player's: not unset, broadcast or multicast.
bool UsableAddress(uint32_t address)   // network order
{
    const uint32_t a = ntohl(address);
    return a != 0 && a != 0xffffffffu && (a >> 24) != 0 && (a >> 28) != 0xe;
}

// Whether the address is on a home network, a VPN or this computer: 10/8, 172.16/12,
// 192.168/16, 100.64/10 (carrier-grade NAT, used by VPNs such as Tailscale), 169.254/16
// and 127/8.
bool PrivateAddress(uint32_t address)   // network order
{
    const uint32_t a = ntohl(address);
    return (a >> 24) == 10 || (a >> 20) == 0xac1 || (a >> 16) == 0xc0a8 || (a >> 22) == (0x6440 >> 6) ||
           (a >> 16) == 0xa9fe || (a >> 24) == 127;
}

// A player's session address in a network (host byte order, as the game's Ipv4Address).
uint32_t SessionAddressIn(const NetworkInfo & info, int node)
{
    uint8_t subnet = static_cast<uint8_t>(info.sessionId[0] | 1);
    return 0xa9fe0000u | static_cast<uint32_t>(subnet) << 8 | static_cast<uint32_t>(node + 1);
}

// Checks a network sent by another copy, and puts what the game reads into a form it can
// trust: the SSID and names end within their fields, each node's flag is 0 or 1 (it is a
// bool), only nodes below the maximum are connected, each connected node has its own number
// and session address, the count matches, and nothing is left past the advertised data.
// False when the network cannot be right.
bool CleanNetworkInfo(NetworkInfo & info)
{
    if (info.nodeCountMax < 1 || info.nodeCountMax > kNodes || info.advertiseDataSize > sizeof(info.advertiseData) ||
        info.ssidLength > sizeof(info.ssid) - 1)
    {
        return false;
    }
    memset(info.ssid + info.ssidLength, 0, sizeof(info.ssid) - info.ssidLength);
    memset(info.advertiseData + info.advertiseDataSize, 0, sizeof(info.advertiseData) - info.advertiseDataSize);
    int count = 0;
    for (int i = 0; i < kNodes; i++)
    {
        NodeInfo & n = info.nodes[i];
        uint8_t connected;
        memcpy(&connected, reinterpret_cast<const uint8_t *>(&n) + offsetof(NodeInfo, isConnected), 1);
        if (connected > 1 || (connected && i >= info.nodeCountMax))
        {
            return false;
        }
        if (!connected)
        {
            memset(&n, 0, sizeof(n));
            continue;
        }
        n.isConnected = true;
        n.nodeId = static_cast<int8_t>(i);
        n.ipv4Address = SessionAddressIn(info, i);
        n.userName[32] = '\0';
        count++;
    }
    if (!info.nodes[0].isConnected)
    {
        return false;     // the host is always node 0
    }
    info.nodeCount = static_cast<int8_t>(count);
    return true;
}

// Host: a scan request. Its whole size is kScanSize; the communication id it wants (0 for
// any) in *wanted.
bool ParseScan(const uint8_t * data, size_t size, uint64_t * wanted)
{
    Reader r(nullptr, 0);
    uint8_t type;
    if (size != kScanSize || !Datagram(data, size, r, &type) || type != MSG_SCAN)
    {
        return false;
    }
    r.Get(wanted, sizeof(*wanted));
    return r.ok;
}

// Station: a scan reply, with the host's control port (network order), its network
// (checked) and its kind of build.
bool ParseScanReply(const uint8_t * data, size_t size, uint16_t * port, NetworkInfo * info, char build[16])
{
    Reader r(nullptr, 0);
    uint8_t type;
    if (size != kScanReplySize || !Datagram(data, size, r, &type) || type != MSG_SCAN_REPLY)
    {
        return false;
    }
    *port = r.Get16();     // sent as it is held: network order
    r.Get(info, sizeof(*info));
    r.Get(build, 16);
    build[15] = '\0';
    return r.ok && r.left == 0 && *port != 0 && CleanNetworkInfo(*info);
}

bool SendAll(RawSocket s, const std::vector<uint8_t> & bytes)
{
    size_t sent = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (sent < bytes.size())
    {
        long n = send(s, reinterpret_cast<const char *>(bytes.data() + sent), static_cast<int>(bytes.size() - sent), 0);
        if (n > 0)
        {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (std::chrono::steady_clock::now() > deadline)
        {
            return false;
        }
        pollfd p = {s, POLLOUT, 0};
        d3_poll(&p, 1, 50);
    }
    return true;
}

// Passes the complete messages in c.input to handle, and keeps what is left of an
// incomplete one. False when something is malformed or handle refuses a message.
template <typename Handle>
bool DrainBuffer(std::vector<uint8_t> & input, Handle handle)
{
    while (input.size() >= 4)
    {
        uint32_t length;
        memcpy(&length, input.data(), 4);
        if (length < kHeaderSize - 4 || length > kMaxMessage)
        {
            return false;
        }
        if (input.size() < 4 + static_cast<size_t>(length))
        {
            break;
        }
        Reader r(input.data() + 4, length);
        uint8_t type;
        if (!Header(r, &type) || !handle(type, r))
        {
            return false;
        }
        input.erase(input.begin(), input.begin() + 4 + length);
    }
    return true;
}

// Takes one whole frame ([u32 length][bytes]) from the front of input. False when none is
// complete yet; *bad when the length cannot be right.
bool TakeFrame(std::vector<uint8_t> & input, std::vector<uint8_t> * frame, bool * bad)
{
    *bad = false;
    if (input.size() < 4)
    {
        return false;
    }
    uint32_t length;
    memcpy(&length, input.data(), 4);
    if (length == 0 || length > kMaxFrame)
    {
        *bad = true;
        return false;
    }
    if (input.size() < 4 + static_cast<size_t>(length))
    {
        return false;
    }
    frame->assign(input.begin() + 4, input.begin() + 4 + length);
    input.erase(input.begin(), input.begin() + 4 + length);
    return true;
}

bool SendFrame(RawSocket s, const std::vector<uint8_t> & bytes)
{
    std::vector<uint8_t> frame(4 + bytes.size());
    uint32_t length = static_cast<uint32_t>(bytes.size());
    memcpy(frame.data(), &length, 4);
    if (!bytes.empty())
    {
        memcpy(frame.data() + 4, bytes.data(), bytes.size());
    }
    return SendAll(s, frame);
}

// A message (as Writer makes it) to the other side of the connection: encrypted once the
// connection is secure.
bool SendMessage(Connection & c, const std::vector<uint8_t> & message)
{
    if (c.stage == STAGE_SECURE)
    {
        return SendFrame(c.socket, c.send.Encrypt(message.data(), message.size()));
    }
    return SendAll(c.socket, message);
}

// A secure connection: the frames that arrived, decrypted into c.clear. False when one does
// not decrypt. (A server that refused a passcode cannot encrypt its answer: it says so in the
// clear, which c.plainReject records.)
bool DecryptFrames(Connection & c)
{
    std::vector<uint8_t> frame, clear;
    bool bad = false;
    while (TakeFrame(c.input, &frame, &bad))
    {
        if (!c.receive.Decrypt(frame.data(), frame.size(), &clear))
        {
            Reader r(frame.data(), frame.size());
            uint8_t type;
            if (frame.size() == kHeaderSize - 4 + 1 && Header(r, &type) && type == MSG_REJECT)
            {
                c.plainReject = r.Get8();
            }
            return false;
        }
        c.clear.insert(c.clear.end(), clear.begin(), clear.end());
        if (c.clear.size() > 4 * kMaxMessage)
        {
            return false;
        }
    }
    return !bad;
}

bool HostHandshake(Connection & c);

// The connection's messages: those that arrived in the clear, or (secure) decrypted.
template <typename Handle>
bool Drain(Connection & c, Handle handle)
{
    if (c.stage == STAGE_WAIT_1 || c.stage == STAGE_WAIT_3)
    {
        if (!HostHandshake(c))
        {
            return false;
        }
    }
    if (c.stage == STAGE_PLAIN)
    {
        return DrainBuffer(c.input, handle);
    }
    if (c.stage == STAGE_SECURE)
    {
        return DecryptFrames(c) && DrainBuffer(c.clear, handle);
    }
    return true;     // still in the handshake
}

// Reads what has arrived; complete messages are passed to handle. False when the
// connection is closed or sent something malformed.
template <typename Handle>
bool Pump(Connection & c, Handle handle)
{
    uint8_t chunk[4096];
    for (;;)
    {
        long n = recv(c.socket, reinterpret_cast<char *>(chunk), sizeof(chunk), 0);
        if (n == 0)
        {
            if (c.stage == STAGE_SECURE)
            {
                DecryptFrames(c);     // a server's last word before it closed: c.plainReject
            }
            return false;
        }
        if (n < 0)
        {
#ifdef _WIN32
            if (WSAGetLastError() == WSAEWOULDBLOCK)
#else
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
#endif
            {
                break;
            }
            if (c.stage == STAGE_SECURE)
            {
                DecryptFrames(c);
            }
            return false;
        }
        c.input.insert(c.input.end(), chunk, chunk + n);
        if (c.input.size() > 4 * kMaxFrame)
        {
            return false;
        }
    }
    return Drain(c, handle);
}

// ---- The network's state ----

uint32_t SessionAddress(int node)    // host byte order, as the game's Ipv4Address
{
    return SessionAddressIn(g_info, node);
}

uint32_t NetworkOrder(uint32_t hostOrder) { return htonl(hostOrder); }

// A relaying host gives every player's address and port as 0: players reach each other only
// through it, so none learns where another is.
void PutPeers(Writer & w)
{
    w.Put(&g_info, sizeof(g_info));
    for (int i = 0; i < kNodes; i++)
    {
        const Peer & p = g_peers[i];
        const bool hidden = g_relay && i > 0;
        w.Put8(p.used);
        w.Put32(hidden ? 0 : p.address);
        w.Put16(hidden ? 0 : p.port);
    }
}

// Host: tells every joined player the network's state.
void SendUpdate()
{
    Writer w(MSG_UPDATE);
    PutPeers(w);
    const std::vector<uint8_t> & bytes = w.Done();
    for (Connection & c : g_connections)
    {
        if (c.node > 0)
        {
            SendMessage(c, bytes);
        }
    }
}

void RecountNodes()
{
    int count = 0;
    for (const NodeInfo & n : g_info.nodes)
    {
        count += n.isConnected;
    }
    g_info.nodeCount = static_cast<int8_t>(count);
}

void RemoveNode(int node)
{
    if (node <= 0 || node >= kNodes || !g_info.nodes[node].isConnected)
    {
        return;
    }
    Log("'%s' left (node %d)", g_info.nodes[node].userName, node);
    memset(&g_info.nodes[node], 0, sizeof(NodeInfo));
    g_peers[node] = Peer();
    g_seals[node].Wipe();
    g_changes[node] |= 2;
    RecountNodes();
}

// Why a host refused a player (MSG_REJECT's reason). `build` is the other copy's kind.
std::string RejectText(uint8_t reason, const char * build)
{
    switch (reason)
    {
    case 1: return "wrong passphrase";
    case 2: return "different game version";
    case 3: return "the game is full";
    case 4: return "a " + KindText(build) + "; this is a " + KindText(BuildKind());
    default: return "reason " + std::to_string(reason);
    }
}

// Host: a player asks to join.
bool HandleJoin(Connection & c, Reader & r)
{
    uint16_t dataPort = r.Get16();
    int16_t version = static_cast<int16_t>(r.Get16());
    uint16_t passphraseSize = r.Get16();
    uint8_t passphrase[64];
    r.Get(passphrase, sizeof(passphrase));
    char name[33];
    r.Get(name, sizeof(name));
    name[32] = '\0';
    char build[16];
    r.Get(build, sizeof(build));
    build[15] = '\0';
    if (!r.ok || r.left != 0 || c.node >= 0 || dataPort == 0 || (g_secureHost && c.stage != STAGE_SECURE))
    {
        return false;
    }
    uint8_t reason = 0;
    int node = -1;
    if (strcmp(build, BuildKind()) != 0)
    {
        reason = 4;
    }
    else if (passphraseSize != g_security.passphraseSize || passphraseSize > 64 ||
             memcmp(passphrase, g_security.passphrase, passphraseSize) != 0)
    {
        reason = 1;
    }
    else if (version != g_info.nodes[0].localCommunicationVersion)
    {
        reason = 2;
    }
    else
    {
        for (int i = 1; i < g_info.nodeCountMax && i < kNodes; i++)
        {
            if (!g_info.nodes[i].isConnected)
            {
                node = i;
                break;
            }
        }
        reason = node < 0 ? 3 : 0;
    }
    if (reason)
    {
        Writer w(MSG_REJECT);
        w.Put8(reason);
        SendMessage(c, w.Done());
        Log("refused '%s' from %s (%s)", name, AddressText(c.address, 0).c_str(), RejectText(reason, build).c_str());
        return false;
    }
    NodeInfo & n = g_info.nodes[node];
    memset(&n, 0, sizeof(n));
    n.ipv4Address = SessionAddress(node);
    n.macAddress[0] = 0x02;
    n.macAddress[5] = static_cast<uint8_t>(node);
    n.nodeId = static_cast<int8_t>(node);
    n.isConnected = true;
    memcpy(n.userName, name, sizeof(n.userName));
    n.localCommunicationVersion = version;
    g_peers[node].used = true;
    g_peers[node].address = c.address;
    g_peers[node].port = dataPort;
    g_changes[node] |= 1;
    c.node = node;
    RecountNodes();
    if (c.stage == STAGE_SECURE)
    {
        g_seals[node] = c.datagrams;
    }
    Writer w(MSG_ACCEPT);
    w.Put8(static_cast<uint8_t>(node));
    PutPeers(w);
    SendMessage(c, w.Done());
    SendUpdate();
    Log("'%s' joined as node %d from %s", name, node, AddressText(c.address, dataPort).c_str());
    return true;
}

// Station: the host's view of the network (MSG_ACCEPT's and MSG_UPDATE's body after the
// node number). The host's own address is where we reached it. The network must stay the
// one we joined (its session id), and every other player must be at an address the game's
// traffic may go to: when the host is on a home network or a VPN, so are its players, so a
// host cannot point this computer's game traffic at somewhere on the internet. A relaying
// host gives every player (this one too) as address and port 0, and then all of them; the
// network is then relayed, and the game's traffic goes only to the host.
bool ReadPeers(Reader & r, uint32_t hostAddress, const uint8_t sessionId[16])
{
    NetworkInfo info;
    r.Get(&info, sizeof(info));
    Peer peers[kNodes];
    for (Peer & p : peers)
    {
        p.used = r.Get8() != 0;
        p.address = r.Get32();
        p.port = r.Get16();
    }
    if (!r.ok || r.left != 0 || !CleanNetworkInfo(info) || memcmp(info.sessionId, sessionId, sizeof(info.sessionId)) != 0)
    {
        return false;
    }
    peers[0].address = hostAddress;
    int hidden = 0, shown = 0;
    for (int i = 0; i < kNodes; i++)
    {
        Peer & p = peers[i];
        if (p.used != info.nodes[i].isConnected)
        {
            return false;
        }
        if (!p.used)
        {
            p = Peer();
            continue;
        }
        if (i > 0 && p.address == 0 && p.port == 0)
        {
            hidden++;
            continue;
        }
        if (p.port == 0 || !UsableAddress(p.address) || (PrivateAddress(hostAddress) && !PrivateAddress(p.address)))
        {
            return false;
        }
        shown += i > 0;
    }
    if (hidden && shown)
    {
        return false;     // a host relays everyone or no one
    }
    for (int i = 0; i < kNodes; i++)
    {
        bool was = g_info.nodes[i].isConnected, now = info.nodes[i].isConnected;
        if (was && !now)
        {
            g_changes[i] |= 2;
        }
        else if (!was && now)
        {
            g_changes[i] |= 1;
        }
    }
    g_info = info;
    memcpy(g_peers, peers, sizeof(g_peers));
    g_relay = hidden > 0;
    return true;
}

// ---- A server with a passcode ----

// Whether the address gave too many wrong passcodes in the last minute.
bool Blocked(uint32_t address)
{
    const auto now = std::chrono::steady_clock::now();
    for (const Failures & f : g_wrongPasscodes)
    {
        if (f.address == address && f.count >= kMaxFailures && now - f.since < std::chrono::milliseconds(kFailureWindowMs))
        {
            return true;
        }
    }
    return false;
}

void WrongPasscode(uint32_t address)
{
    const auto now = std::chrono::steady_clock::now();
    for (Failures & f : g_wrongPasscodes)
    {
        if (f.address != address)
        {
            continue;
        }
        if (now - f.since >= std::chrono::milliseconds(kFailureWindowMs))
        {
            f.count = 0;
            f.since = now;
        }
        if (++f.count == kMaxFailures)
        {
            Log("%d wrong passcodes from %s: refusing it for a minute", kMaxFailures, AddressText(address, 0).c_str());
        }
        return;
    }
    if (g_wrongPasscodes.size() > 1024)
    {
        g_wrongPasscodes.erase(g_wrongPasscodes.begin());
    }
    g_wrongPasscodes.push_back({address, 1, now});
}

// Host: the handshake's messages as they arrive. Nothing about the game is sent before it
// is done; with the wrong passcode the player is told so (in the clear: there is no key for
// it) and the connection closes. False to close it.
bool HostHandshake(Connection & c)
{
    std::vector<uint8_t> frame, payload, reply;
    bool bad = false;
    if (c.closing)
    {
        c.input.clear();
        return true;
    }
    while ((c.stage == STAGE_WAIT_1 || c.stage == STAGE_WAIT_3) && TakeFrame(c.input, &frame, &bad))
    {
        if (c.stage == STAGE_WAIT_1)
        {
            if (frame.size() != d3secure::Handshake::kMessage1)
            {
                return false;
            }
            c.handshake = std::make_shared<d3secure::Handshake>(false, g_serverSecret, kPrologue, sizeof(kPrologue) - 1);
            c.handshake->SetPsk(g_serverPsk);
            if (!c.handshake->Read(frame.data(), frame.size(), &payload) || !c.handshake->Write(nullptr, 0, &reply) ||
                !SendFrame(c.socket, reply))
            {
                return false;
            }
            c.stage = STAGE_WAIT_3;
            continue;
        }
        if (frame.size() != d3secure::Handshake::kMessage3 || !c.handshake->Read(frame.data(), frame.size(), &payload))
        {
            WrongPasscode(c.address);
            Log("refused a player at %s: wrong passcode", AddressText(c.address, 0).c_str());
            Writer w(MSG_REJECT);
            w.Put8(1);
            SendAll(c.socket, w.Done());
            // Closing now, with what the player sent since still unread, would reset the
            // connection and could lose the refusal: the host stops sending and waits for the
            // player to close (kJoinTimeoutMs at most).
#ifdef _WIN32
            shutdown(c.socket, SD_SEND);
#else
            shutdown(c.socket, SHUT_WR);
#endif
            c.closing = true;
            c.handshake.reset();
            c.input.clear();
            return true;
        }
        c.handshake->Split(&c.send, &c.receive, &c.datagrams);
        c.handshake.reset();
        c.stage = STAGE_SECURE;
    }
    return !bad;
}

// Host with a passcode: a player that passed the handshake asks what is hosted here (the
// scan the LAN does by broadcast). The answer is the scan reply, encrypted.
bool AnswerSecureScan(Connection & c, Reader & r)
{
    uint64_t wanted;
    r.Get(&wanted, sizeof(wanted));
    if (!r.ok || c.node >= 0 || c.stage != STAGE_SECURE || (wanted && wanted != g_info.localCommunicationId))
    {
        return false;
    }
    Writer w(MSG_SCAN_REPLY);
    w.Put16(g_controlPort);
    w.Put(&g_info, sizeof(g_info));
    w.Put(BuildKind(), kBuildSize);
    return SendMessage(c, w.Done());
}

// ---- The background thread: answers scans, takes in players, follows the host ----

void AnswerScans()
{
    uint8_t buffer[kScanSize + 1];     // one byte more, so that a larger datagram shows
    for (;;)
    {
        sockaddr_in from = {};
        socklen_t length = sizeof(from);
        long n = recvfrom(g_discovery, reinterpret_cast<char *>(buffer), sizeof(buffer), 0, reinterpret_cast<sockaddr *>(&from), &length);
        if (n < 0)
        {
#ifdef _WIN32
            if (WSAGetLastError() == WSAEMSGSIZE)
            {
                continue;     // too large to be a scan: dropped
            }
#endif
            return;
        }
        uint64_t wanted;
        if (g_secureHost)
        {
            continue;     // a server with a passcode answers only players that passed the handshake
        }
        if (!ParseScan(buffer, static_cast<size_t>(n), &wanted) || from.sin_port == 0 ||
            (wanted && wanted != g_info.localCommunicationId))
        {
            continue;
        }
        Writer w(MSG_SCAN_REPLY);
        w.Put16(g_controlPort);
        w.Put(&g_info, sizeof(g_info));
        w.Put(BuildKind(), kBuildSize);
        const std::vector<uint8_t> & bytes = w.Done();
        sendto(g_discovery, reinterpret_cast<const char *>(bytes.data()), static_cast<int>(bytes.size()), 0,
               reinterpret_cast<sockaddr *>(&from), length);
    }
}

void HostStep()
{
    for (;;)
    {
        sockaddr_in from = {};
        socklen_t length = sizeof(from);
        RawSocket s = accept(g_listen, reinterpret_cast<sockaddr *>(&from), &length);
        if (s == kNoSocket)
        {
            break;
        }
        if (g_connections.size() >= 2 * kNodes)
        {
            d3_close_socket(s);
            continue;
        }
        if (g_secureHost)
        {
            int pending = 0;
            for (const Connection & other : g_connections)
            {
                pending += other.node < 0 && other.address == from.sin_addr.s_addr;
            }
            if (pending >= kMaxPendingPerAddress || Blocked(from.sin_addr.s_addr))
            {
                d3_close_socket(s);
                continue;
            }
        }
        NonBlocking(s);
        int on = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&on), sizeof(on));
        KeepAlive(s);
        Connection c;
        c.socket = s;
        c.address = from.sin_addr.s_addr;
        c.stage = g_secureHost ? STAGE_WAIT_1 : STAGE_PLAIN;
        g_connections.push_back(c);
    }
    bool changed = false;
    const auto now = std::chrono::steady_clock::now();
    for (size_t i = 0; i < g_connections.size();)
    {
        Connection & c = g_connections[i];
        // A connection that has not asked to join in time is closed, so that idle ones
        // cannot fill the host's places.
        bool keep = Pump(c, [&](uint8_t type, Reader & r) {
                        return (type == MSG_JOIN && HandleJoin(c, r)) || (type == MSG_SCAN && g_secureHost && AnswerSecureScan(c, r));
                    }) &&
                    (c.node >= 0 || now - c.opened < std::chrono::milliseconds(kJoinTimeoutMs));
        if (keep)
        {
            i++;
            continue;
        }
        if (c.node > 0)
        {
            RemoveNode(c.node);
            changed = true;
        }
        CloseSocket(c.socket);
        g_connections.erase(g_connections.begin() + static_cast<long>(i));
    }
    if (changed)
    {
        SendUpdate();
    }
}

void SendKeepAlive();

void StationStep()
{
    if (g_connections.empty())
    {
        return;
    }
    if (g_relay && std::chrono::steady_clock::now() - g_keptAlive > std::chrono::milliseconds(kKeepAliveMs))
    {
        SendKeepAlive();
    }
    Connection & c = g_connections[0];
    uint32_t hostAddress = g_peers[0].address;
    uint8_t sessionId[16];
    memcpy(sessionId, g_info.sessionId, sizeof(sessionId));
    bool keep = Pump(c, [&](uint8_t type, Reader & r) { return type == MSG_UPDATE && ReadPeers(r, hostAddress, sessionId); });
    if (!keep)
    {
        Log("the host left");
        CloseSocket(c.socket);
        g_connections.clear();
        for (int i = 0; i < kNodes; i++)
        {
            if (g_info.nodes[i].isConnected)
            {
                g_changes[i] |= 2;
            }
        }
        g_state = State_Station;     // disconnected: GetNetworkInfo fails, so the game leaves
    }
}

void Loop()
{
    while (g_running)
    {
        std::vector<pollfd> wait;
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            if (g_host)
            {
                AnswerScans();
                HostStep();
                wait.push_back({g_discovery, POLLIN, 0});
                wait.push_back({g_listen, POLLIN, 0});
            }
            else
            {
                StationStep();
            }
            for (const Connection & c : g_connections)
            {
                wait.push_back({c.socket, POLLIN, 0});
            }
        }
        if (wait.empty())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        else
        {
            d3_poll(wait.data(), static_cast<unsigned>(wait.size()), 20);
        }
    }
}

void StartThread()
{
    if (!g_running)
    {
        g_running = true;
        g_thread = std::thread(Loop);
    }
}

// Stops the thread and closes the network's sockets. Called without g_lock held.
void CloseNetwork()
{
    if (g_running)
    {
        g_running = false;
        g_thread.join();
    }
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (Connection & c : g_connections)
    {
        CloseSocket(c.socket);
    }
    g_connections.clear();
    CloseSocket(g_discovery);
    CloseSocket(g_listen);
    CloseSocket(g_data);
    memset(&g_info, 0, sizeof(g_info));
    for (Peer & p : g_peers)
    {
        p = Peer();
    }
    memset(g_changes, 0, sizeof(g_changes));
    g_ownNode = -1;
    g_host = false;
    g_relay = false;
    g_secureHost = false;
    for (d3secure::DatagramKeys & seal : g_seals)
    {
        seal.Wipe();
    }
}

bool OpenData()
{
    CloseSocket(g_data);
    g_data = OpenUdp(EnvPort("D3_LDN_DATA_PORT", 0), &g_dataPort, false);
    return g_data != kNoSocket;
}

void FillRandom(uint8_t * out, size_t size)
{
    static std::random_device device;
    for (size_t i = 0; i < size; i++)
    {
        out[i] = static_cast<uint8_t>(device());
    }
}

// The broadcast address of each network this computer is on (network order). The
// all-ones address alone may leave by one adapter only (on Windows, the first; a
// computer with a VPN or a virtual machine's adapter has several).
std::vector<uint32_t> InterfaceBroadcasts()
{
    std::vector<uint32_t> result;
    auto add = [&](uint32_t address, uint32_t mask) {
        const uint32_t b = address | ~mask;
        if (mask != 0 && b != address && std::find(result.begin(), result.end(), b) == result.end())
        {
            result.push_back(b);
        }
    };
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s != INVALID_SOCKET)
    {
        INTERFACE_INFO list[32];
        DWORD bytes = 0;
        if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, nullptr, 0, list, sizeof(list), &bytes, nullptr, nullptr) == 0)
        {
            for (DWORD i = 0; i < bytes / sizeof(INTERFACE_INFO); i++)
            {
                const INTERFACE_INFO & f = list[i];
                if ((f.iiFlags & IFF_UP) && !(f.iiFlags & IFF_LOOPBACK) && f.iiAddress.Address.sa_family == AF_INET)
                {
                    add(f.iiAddress.AddressIn.sin_addr.s_addr, f.iiNetmask.AddressIn.sin_addr.s_addr);
                }
            }
        }
        closesocket(s);
    }
#else
    ifaddrs * all = nullptr;
    if (getifaddrs(&all) == 0)
    {
        for (ifaddrs * f = all; f; f = f->ifa_next)
        {
            if (f->ifa_addr && f->ifa_netmask && f->ifa_addr->sa_family == AF_INET && (f->ifa_flags & IFF_UP) &&
                !(f->ifa_flags & IFF_LOOPBACK))
            {
                add(reinterpret_cast<sockaddr_in *>(f->ifa_addr)->sin_addr.s_addr,
                    reinterpret_cast<sockaddr_in *>(f->ifa_netmask)->sin_addr.s_addr);
            }
        }
        freeifaddrs(all);
    }
#endif
    return result;
}

// The addresses typed in Network Settings' "LAN addresses" (src/mods/online_menu.cpp):
// lan_peers.txt in the save folder, "host[:port]" separated by commas, spaces or lines, the
// same as D3_LDN_PEERS. For a VPN such as Tailscale, which carries no LAN broadcasts, and for
// a phone, which has no environment to set. Read at every scan, so a change counts at once.
std::string LanPeersPath()
{
    const char * dir = d3_save_dir();
    return dir ? std::string(dir) + "/lan_peers.txt" : std::string();
}

std::string LanPeers()
{
    std::string all;
    const std::string path = LanPeersPath();
    FILE * f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
    if (!f)
    {
        return all;
    }
    char buffer[512];
    size_t n;
    while (all.size() < 4096 && (n = fread(buffer, 1, sizeof(buffer), f)) > 0)
    {
        all.append(buffer, n);
    }
    fclose(f);
    for (char & c : all)
    {
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ' || c == ';')
        {
            c = ',';
        }
    }
    return all;
}

// Where scans go: the LAN's broadcast addresses, this computer, D3_LDN_PEERS and the
// Network Settings' LAN addresses (LanPeers); or, with
// D3_ONLINE_SERVER ("host[:port]"), that server alone.
std::vector<sockaddr_in> ScanTargets()
{
    std::vector<sockaddr_in> targets;
    const uint16_t first = EnvPort("D3_LDN_PORT", 41750);
    const char * server = getenv("D3_ONLINE_SERVER");
    const bool online = server && *server;
    // Every port a host might have taken, at an address.
    auto addAll = [&](uint32_t address) {
        for (int i = 0; i < kControlPorts; i++)
        {
            sockaddr_in a = {};
            a.sin_family = AF_INET;
            a.sin_port = htons(static_cast<uint16_t>(first + i));
            a.sin_addr.s_addr = address;
            targets.push_back(a);
        }
    };
    if (!online)
    {
        addAll(htonl(INADDR_BROADCAST));
        for (uint32_t b : InterfaceBroadcasts())
        {
            addAll(b);
        }
        addAll(htonl(INADDR_LOOPBACK));
    }
    const char * list = online ? server : getenv("D3_LDN_PEERS");
    const char * listName = online ? "D3_ONLINE_SERVER" : "D3_LDN_PEERS";
    std::string all = list ? list : "";
    if (!online)
    {
        all += "," + LanPeers();     // and the addresses typed in Network Settings
    }
    size_t start = 0;
    while (start < all.size())
    {
        size_t end = all.find(',', start);
        std::string item = all.substr(start, end == std::string::npos ? std::string::npos : end - start);
        start = end == std::string::npos ? all.size() : end + 1;
        while (!item.empty() && item[0] == ' ')
        {
            item.erase(0, 1);
        }
        if (item.empty())
        {
            continue;
        }
        if (online && item.find('#') != std::string::npos)
        {
            // A server's key: a server with a passcode, which answers no scan without it.
            static bool told = false;
            if (!told)
            {
                Log("D3_ONLINE_SERVER names a server with a passcode (it has a #key): set D3_ONLINE_CODE to its passcode");
                told = true;
            }
            continue;
        }
        std::string host = item, service = std::to_string(first);
        size_t colon = item.rfind(':');
        bool allPorts = colon == std::string::npos;
        if (!allPorts)
        {
            host = item.substr(0, colon);
            service = item.substr(colon + 1);
        }
        addrinfo hints = {};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo * found = nullptr;
        if (getaddrinfo(host.c_str(), service.c_str(), &hints, &found) == 0 && found)
        {
            const sockaddr_in a = *reinterpret_cast<sockaddr_in *>(found->ai_addr);
            if (allPorts)
            {
                addAll(a.sin_addr.s_addr);
            }
            else
            {
                targets.push_back(a);
            }
            freeaddrinfo(found);
        }
        else
        {
            Log("%s: cannot find '%s'", listName, item.c_str());
        }
    }
    return targets;
}

// ---- Online play with a passcode: the player's side ----

std::string SavePath(const char * name)
{
    return std::string(d3_save_dir()) + "/" + name;
}

// A TCP connection to the address, made within the time; non-blocking, without delay.
RawSocket ConnectTcp(uint32_t address, uint16_t port, int timeoutMs)
{
    RawSocket s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == kNoSocket)
    {
        return kNoSocket;
    }
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = port;
    to.sin_addr.s_addr = address;
    NonBlocking(s);
    connect(s, reinterpret_cast<sockaddr *>(&to), sizeof(to));
    pollfd p = {s, POLLOUT, 0};
    int error = 0;
    socklen_t length = sizeof(error);
    if (d3_poll(&p, 1, timeoutMs) != 1 ||
        getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&error), &length) != 0 || error != 0)
    {
        CloseSocket(s);
        return kNoSocket;
    }
    int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&on), sizeof(on));
    KeepAlive(s);
    return s;
}

// Waits for one frame, until the deadline. False when it did not come, or the connection
// closed or sent something malformed.
bool ReadFrame(RawSocket s, std::vector<uint8_t> & input, std::vector<uint8_t> * frame,
               std::chrono::steady_clock::time_point deadline)
{
    for (;;)
    {
        bool bad = false;
        if (TakeFrame(input, frame, &bad))
        {
            return true;
        }
        if (bad || std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        pollfd p = {s, POLLIN, 0};
        d3_poll(&p, 1, 50);
        uint8_t chunk[4096];
        long n = recv(s, reinterpret_cast<char *>(chunk), sizeof(chunk), 0);
        if (n == 0)
        {
            return false;
        }
        if (n > 0)
        {
            input.insert(input.end(), chunk, chunk + n);
            if (input.size() > 4 * kMaxFrame)
            {
                return false;
            }
        }
    }
}

// D3_ONLINE_SERVER: "host[:port][#key]", the key as 64 hex digits (the server prints it).
struct OnlineServer {
    std::string name;                 // host:port, as online-servers.txt keeps it
    std::string host;
    uint16_t port = 0;                // host byte order
    bool pinned = false;
    uint8_t pin[32];
};

bool ParseOnlineServer(const std::string & text, OnlineServer * out)
{
    std::string rest = text;
    size_t hash = rest.find('#');
    out->pinned = false;
    if (hash != std::string::npos)
    {
        if (!d3secure::FromHex(rest.substr(hash + 1), out->pin, 32))
        {
            return false;
        }
        out->pinned = true;
        rest = rest.substr(0, hash);
    }
    while (!rest.empty() && rest[0] == ' ')
    {
        rest.erase(0, 1);
    }
    out->port = EnvPort("D3_LDN_PORT", 41750);
    size_t colon = rest.rfind(':');
    if (colon != std::string::npos)
    {
        long port = strtol(rest.c_str() + colon + 1, nullptr, 10);
        if (port <= 0 || port > 65535)
        {
            return false;
        }
        out->port = static_cast<uint16_t>(port);
        rest = rest.substr(0, colon);
    }
    out->host = rest;
    out->name = rest + ":" + std::to_string(out->port);
    return !rest.empty();
}

// Whether this copy plays online with a passcode: D3_ONLINE_SERVER and D3_ONLINE_CODE set.
// The server chosen in the game's Network Settings (d3_online_select), which takes the
// place of D3_ONLINE_SERVER and D3_ONLINE_CODE.
std::mutex g_menuLock;
bool g_menuChosen = false;
std::string g_menuServer, g_menuCode;

bool OnlineWithPasscode(OnlineServer * server, std::string * passcode)
{
    std::string chosenServer, chosenCode;
    bool chosen;
    {
        std::lock_guard<std::mutex> lock(g_menuLock);
        chosen = g_menuChosen;
        chosenServer = g_menuServer;
        chosenCode = g_menuCode;
    }
    const char * text = chosen ? chosenServer.c_str() : getenv("D3_ONLINE_SERVER");
    const char * code = chosen ? chosenCode.c_str() : getenv("D3_ONLINE_CODE");
    if (!text || !*text || !code || !*code)
    {
        return false;
    }
    std::string first = text;
    first = first.substr(0, first.find(','));
    if (!ParseOnlineServer(first, server))
    {
        static bool told = false;
        if (!told)
        {
            Log("D3_ONLINE_SERVER: cannot read '%s' (host[:port][#key])", first.c_str());
            told = true;
        }
        return false;
    }
    *passcode = code;
    return true;
}

// online-servers.txt in the save folder: "host:port key" for each server visited, so that
// a server that changes its key (or one pretending to be it) is noticed.
bool KnownKey(const std::string & name, uint8_t key[32])
{
    FILE * f = fopen(SavePath("online-servers.txt").c_str(), "rb");
    if (!f)
    {
        return false;
    }
    char line[512];
    bool found = false;
    while (!found && fgets(line, sizeof(line), f))
    {
        std::string l = line;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
        {
            l.pop_back();
        }
        size_t space = l.find(' ');
        found = space != std::string::npos && l.substr(0, space) == name && d3secure::FromHex(l.substr(space + 1), key, 32);
    }
    fclose(f);
    return found;
}

void RememberKey(const std::string & name, const uint8_t key[32])
{
    if (FILE * f = fopen(SavePath("online-servers.txt").c_str(), "ab"))
    {
        fprintf(f, "%s %s\n", name.c_str(), d3secure::Hex(key, 32).c_str());
        fclose(f);
    }
}

// This copy's own key (player-key.txt in the save folder, made on first use).
bool PlayerKey(uint8_t secret[32])
{
    static uint8_t key[32];
    static bool have = false;
    if (!have)
    {
        have = d3secure::LoadOrMakeKey(SavePath("player-key.txt"), key);
        if (!have)
        {
            Log("cannot read or make player-key.txt in the save folder");
            return false;
        }
    }
    memcpy(secret, key, 32);
    return true;
}

// The passcode's key for a server; kept for the last server and passcode (it takes a
// fraction of a second to make).
bool PasscodeKeyFor(const std::string & passcode, const uint8_t serverPublic[32], uint8_t psk[32])
{
    static std::string lastCode;
    static uint8_t lastPublic[32], lastPsk[32];
    static bool have = false;
    if (!have || passcode != lastCode || !d3secure::Equal32(serverPublic, lastPublic))
    {
        if (!d3secure::PasscodeKey(passcode, serverPublic, lastPsk))
        {
            have = false;
            return false;
        }
        lastCode = passcode;
        memcpy(lastPublic, serverPublic, 32);
        have = true;
    }
    memcpy(psk, lastPsk, 32);
    return true;
}

// Player: opens a connection to the server and finishes the handshake with it: the
// server's key is checked against its pin (in D3_ONLINE_SERVER, or online-servers.txt
// from an earlier visit) before the passcode is used. A server whose key is not known yet
// is trusted and remembered when trustNew; otherwise its key goes to newKey and nothing is
// sent. Returns a D3_ONLINE_ status (D3_ONLINE_OK: connected; a wrong passcode only shows
// in the server's first answer); *why says what went wrong.
int OpenSecure(uint32_t address, const OnlineServer & server, const std::string & passcode, Connection * c,
               std::string * why, bool trustNew, uint8_t newKey[32])
{
    const uint16_t port = htons(server.port);
    uint8_t own[32];
    if (!PlayerKey(own))
    {
        *why = "this copy has no key of its own (see the save folder)";
        return D3_ONLINE_OTHER;
    }
    RawSocket s = ConnectTcp(address, port, 3000);
    if (s == kNoSocket)
    {
        *why = "cannot reach it";
        return D3_ONLINE_NO_ANSWER;
    }
    auto handshake = std::make_shared<d3secure::Handshake>(true, own, kPrologue, sizeof(kPrologue) - 1);
    d3secure::Wipe(own, sizeof(own));
    std::vector<uint8_t> message, payload, input, frame;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    if (!handshake->Write(nullptr, 0, &message) || !SendFrame(s, message) || !ReadFrame(s, input, &frame, deadline))
    {
        *why = "no answer (too many wrong passcodes from here in the last minute, or not a server with a passcode)";
        CloseSocket(s);
        return D3_ONLINE_NO_ANSWER;
    }
    if (frame.size() != d3secure::Handshake::kMessage2 || !handshake->Read(frame.data(), frame.size(), &payload))
    {
        *why = "it does not speak this version of online play";
        CloseSocket(s);
        return D3_ONLINE_OTHER;
    }
    const uint8_t * key = handshake->RemoteStatic();
    if (newKey)
    {
        memcpy(newKey, key, 32);
    }
    uint8_t known[32];
    if (server.pinned && !d3secure::Equal32(key, server.pin))
    {
        *why = "its key is not the one in D3_ONLINE_SERVER (fingerprint " + d3secure::Fingerprint(key) + ")";
        CloseSocket(s);
        return D3_ONLINE_KEY_CHANGED;
    }
    if (!server.pinned)
    {
        if (KnownKey(server.name, known))
        {
            if (!d3secure::Equal32(key, known))
            {
                *why = "its key changed since the last visit (fingerprint now " + d3secure::Fingerprint(key) +
                       "). If its owner made a new key, remove its line from online-servers.txt in the save folder";
                CloseSocket(s);
                return D3_ONLINE_KEY_CHANGED;
            }
        }
        else if (!trustNew)
        {
            *why = "first visit: its key's fingerprint is " + d3secure::Fingerprint(key);
            CloseSocket(s);
            return D3_ONLINE_NEW_KEY;
        }
        else
        {
            RememberKey(server.name, key);
            Log("first visit to %s: its key's fingerprint is %s; check it with the server's owner", server.name.c_str(),
                d3secure::Fingerprint(key).c_str());
        }
    }
    uint8_t psk[32];
    if (!PasscodeKeyFor(passcode, key, psk))
    {
        *why = "not enough memory to use the passcode";
        CloseSocket(s);
        return D3_ONLINE_OTHER;
    }
    handshake->SetPsk(psk);
    d3secure::Wipe(psk, sizeof(psk));
    if (!handshake->Write(nullptr, 0, &message) || !SendFrame(s, message))
    {
        *why = "the connection closed";
        CloseSocket(s);
        return D3_ONLINE_NO_ANSWER;
    }
    c->socket = s;
    c->address = address;
    c->input = input;
    c->stage = STAGE_SECURE;
    handshake->Split(&c->send, &c->receive, &c->datagrams);
    return D3_ONLINE_OK;
}

// Says what happened with the online server, once for each new outcome (scans repeat).
void TellOnline(const std::string & text)
{
    static std::string last;
    if (text != last)
    {
        Log("%s", text.c_str());
        last = text;
    }
}

// Asks the server what it hosts, over a connection that passed the handshake (the scan a
// LAN does by broadcast). Returns a D3_ONLINE_ status; with D3_ONLINE_OK, what it hosts in
// *f. newKey as for OpenSecure.
int AskServer(const OnlineServer & server, const std::string & passcode, uint64_t wanted, bool trustNew, Found * f,
              std::string * why, uint8_t newKey[32])
{
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo * list = nullptr;
    if (getaddrinfo(server.host.c_str(), nullptr, &hints, &list) != 0 || !list)
    {
        *why = "cannot find '" + server.host + "'";
        return D3_ONLINE_BAD_ADDRESS;
    }
    const uint32_t address = reinterpret_cast<sockaddr_in *>(list->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(list);
    Connection c;
    int status = OpenSecure(address, server, passcode, &c, why, trustNew, newKey);
    if (status != D3_ONLINE_OK)
    {
        return status;
    }
    Writer w(MSG_SCAN);
    w.Put(&wanted, sizeof(wanted));
    std::vector<uint8_t> frame, reply;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    bool answered = SendMessage(c, w.Done()) && ReadFrame(c.socket, c.input, &frame, deadline);
    bool opened = answered && c.receive.Decrypt(frame.data(), frame.size(), &reply);
    CloseSocket(c.socket);
    if (!opened)
    {
        Reader r(frame.data(), frame.size());
        uint8_t type = 0;
        if (answered && frame.size() == kHeaderSize - 4 + 1 && Header(r, &type) && type == MSG_REJECT && r.Get8() == 1)
        {
            *why = "wrong passcode";
            return D3_ONLINE_WRONG_CODE;
        }
        *why = "no answer";
        return D3_ONLINE_NO_ANSWER;
    }
    char build[16];
    if (!ParseScanReply(reply.data(), reply.size(), &f->port, &f->info, build))
    {
        *why = "it sent something this copy cannot read";
        return D3_ONLINE_OTHER;
    }
    if (strcmp(build, BuildKind()) != 0)
    {
        *why = "it is a " + KindText(build) + ", and this is a " + KindText(BuildKind());
        return D3_ONLINE_OTHER;
    }
    f->address = address;
    f->port = htons(server.port);
    f->secure = true;
    return D3_ONLINE_OK;
}

// Player with a passcode: the scan. After a wrong passcode or key, waits 30 seconds before
// asking again (the server counts wrong passcodes).
std::vector<Found> SecureScan(const OnlineServer & server, const std::string & passcode, uint64_t wanted)
{
    std::vector<Found> found;
    static auto waitUntil = std::chrono::steady_clock::time_point();
    static std::string waitingFor;
    const std::string asking = server.name + "\n" + passcode;
    if (asking == waitingFor && std::chrono::steady_clock::now() < waitUntil)
    {
        return found;
    }
    Found f;
    std::string why;
    int status = AskServer(server, passcode, wanted, true, &f, &why, nullptr);
    if (status != D3_ONLINE_OK)
    {
        TellOnline("online server " + server.name + ": " + why +
                   (status == D3_ONLINE_WRONG_CODE ? " (D3_ONLINE_CODE, or the one given in the game)" : ""));
        if (status == D3_ONLINE_WRONG_CODE || status == D3_ONLINE_KEY_CHANGED || status == D3_ONLINE_OTHER)
        {
            waitingFor = asking;
            waitUntil = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        }
        return found;
    }
    waitingFor.clear();
    found.push_back(f);
    TellOnline("online server " + server.name + ": found '" + std::string(f.info.nodes[0].userName) + "'");
    return found;
}

}  // namespace

// ---- For nn::socket (ldn_lan.h) ----

extern "C" int d3_ldn_is_own_address(uint32_t address)
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_ownNode >= 0 && g_data != kNoSocket && address == NetworkOrder(SessionAddress(g_ownNode));
}

namespace {

void SendTo(const Peer & p, const void * data, size_t size)
{
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = p.port;
    to.sin_addr.s_addr = p.address;
    sendto(g_data, static_cast<const char *>(data), static_cast<int>(size), 0, reinterpret_cast<sockaddr *>(&to), sizeof(to));
}

void Put64(uint8_t * out, uint64_t v)
{
    for (int i = 0; i < 8; i++)
    {
        out[i] = static_cast<uint8_t>(v >> (8 * i));
    }
}

uint64_t Get64(const uint8_t * in)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--)
    {
        v = v << 8 | in[i];
    }
    return v;
}

// A relayed datagram: the header, then the game's datagram; sealed with the keys of
// g_seals[keys] when there are any (a server with a passcode, and its players).
void SendRelayed(const Peer & p, int keys, uint8_t from, uint8_t to, const void * data, size_t size)
{
    static uint8_t packet[kSealedHeader + 65507 + d3secure::kTagSize];
    if (size > 65507 - kSealedHeader - d3secure::kTagSize)
    {
        return;
    }
    packet[1] = from;
    packet[2] = to;
    d3secure::DatagramKeys & seal = g_seals[keys];
    if (seal.on)
    {
        packet[0] = kSealedMark;
        Put64(packet + kRelayHeader, seal.sent++);
        d3secure::Seal(seal.send, Get64(packet + kRelayHeader), packet, kSealedHeader, static_cast<const uint8_t *>(data),
                       size, packet + kSealedHeader);
        SendTo(p, packet, kSealedHeader + size + d3secure::kTagSize);
        return;
    }
    packet[0] = kRelayMark;
    if (size)
    {
        memcpy(packet + kRelayHeader, data, size);
    }
    SendTo(p, packet, kRelayHeader + size);
}

// A sealed datagram from the holder of g_seals[keys]: opened into a buffer of its own (in
// *payload), if it is genuine and not seen before.
bool Unseal(int keys, const uint8_t * packet, size_t size, const uint8_t ** payload, size_t * payloadSize)
{
    static std::vector<uint8_t> opened(65536);
    d3secure::DatagramKeys & seal = g_seals[keys];
    if (!seal.on || size < kSealedHeader + d3secure::kTagSize || packet[0] != kSealedMark)
    {
        return false;
    }
    const uint64_t counter = Get64(packet + kRelayHeader);
    const size_t sealedSize = size - kSealedHeader;
    if (!seal.Fresh(counter) || sealedSize - d3secure::kTagSize > opened.size() ||
        !d3secure::Open(seal.receive, counter, packet, kSealedHeader, packet + kSealedHeader, sealedSize, opened.data()))
    {
        return false;
    }
    seal.Accept(counter);
    *payload = opened.data();
    *payloadSize = sealedSize - d3secure::kTagSize;
    return true;
}

// Station in a relayed network: tells the host where this player's datagrams come from (a
// home router may give them another port than the one the join named) and keeps the
// router's mapping open, so the host's datagrams get through.
void SendKeepAlive()
{
    if (g_data != kNoSocket && g_ownNode > 0 && g_peers[0].used)
    {
        SendRelayed(g_peers[0], 0, static_cast<uint8_t>(g_ownNode), kRelayKeepAlive, nullptr, 0);
    }
    g_keptAlive = std::chrono::steady_clock::now();
}

// Whether the node is a player in the network other than this one.
bool OtherPlayer(int node)
{
    return node >= 0 && node < kNodes && node != g_ownNode && g_peers[node].used && g_info.nodes[node].isConnected;
}

// Host of a relayed network: a datagram from a player. The player is known by the node it
// names, which must be at the address the player joined from; its port is taken from the
// datagram (behind a home router it is not the one the join named). What is for other players
// is passed on; true, with the game's part in *payload, when the host's game is to have it.
bool HostRelays(const uint8_t * packet, size_t size, const sockaddr_in & source, int * fromNode,
                const uint8_t ** payload, size_t * payloadSize)
{
    if (size < kRelayHeader || packet[0] != (g_secureHost ? kSealedMark : kRelayMark))
    {
        return false;
    }
    const int from = packet[1], to = packet[2];
    if (from == 0 || !OtherPlayer(from) || g_peers[from].address != source.sin_addr.s_addr)
    {
        return false;
    }
    const uint8_t * data = packet + kRelayHeader;
    size_t dataSize = size - kRelayHeader;
    // Sealed: only the player's own keys open it, so its port can be trusted too.
    if (g_secureHost && !Unseal(from, packet, size, &data, &dataSize))
    {
        return false;
    }
    Peer & p = g_peers[from];
    if (p.port != source.sin_port)
    {
        Log("'%s' (node %d) sends from port %u", g_info.nodes[from].userName, from, ntohs(source.sin_port));
        p.port = source.sin_port;
    }
    if (to == kRelayKeepAlive)
    {
        return false;
    }
    if (to == kRelayAll)
    {
        for (int node = 1; node < kNodes; node++)
        {
            if (node != from && OtherPlayer(node))
            {
                SendRelayed(g_peers[node], node, static_cast<uint8_t>(from), kRelayAll, data, dataSize);
            }
        }
    }
    else if (to != 0)
    {
        if (to != from && OtherPlayer(to))
        {
            SendRelayed(g_peers[to], to, static_cast<uint8_t>(from), static_cast<uint8_t>(to), data, dataSize);
        }
        return false;
    }
    *fromNode = from;
    *payload = data;
    *payloadSize = dataSize;
    return true;
}

// Station in a relayed network: a datagram, which must come from the host and name a player
// in the network as its sender, and this player or everyone as its receiver.
bool StationUnwraps(const uint8_t * packet, size_t size, const sockaddr_in & source, int * fromNode,
                    const uint8_t ** payload, size_t * payloadSize)
{
    const Peer & host = g_peers[0];
    const bool sealed = g_seals[0].on;
    if (size < kRelayHeader || packet[0] != (sealed ? kSealedMark : kRelayMark) || !host.used ||
        host.address != source.sin_addr.s_addr || host.port != source.sin_port)
    {
        return false;
    }
    const int from = packet[1], to = packet[2];
    if (!OtherPlayer(from) || (to != g_ownNode && to != kRelayAll))
    {
        return false;
    }
    *payload = packet + kRelayHeader;
    *payloadSize = size - kRelayHeader;
    if (sealed && !Unseal(0, packet, size, payload, payloadSize))
    {
        return false;
    }
    *fromNode = from;
    return true;
}

}  // namespace

extern "C" void d3_ldn_send(const void * data, size_t size, uint32_t address)
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_data == kNoSocket || g_ownNode < 0 || size > 65507)
    {
        return;
    }
    uint32_t hostOrder = ntohl(address);
    bool broadcast = hostOrder == 0xffffffffu || hostOrder == (SessionAddress(0) | 0xffu);
    if (g_relay && !g_host)
    {
        // Everything goes to the host, which passes it on.
        int to = broadcast ? kRelayAll : -1;
        for (int node = 0; node < kNodes && to < 0; node++)
        {
            to = OtherPlayer(node) && NetworkOrder(SessionAddress(node)) == address ? node : -1;
        }
        if (to >= 0 && g_peers[0].used)
        {
            SendRelayed(g_peers[0], 0, static_cast<uint8_t>(g_ownNode), static_cast<uint8_t>(to), data, size);
        }
        return;
    }
    for (int node = 0; node < kNodes; node++)
    {
        const Peer & p = g_peers[node];
        if (node == g_ownNode || !p.used || p.address == 0 || (!broadcast && NetworkOrder(SessionAddress(node)) != address))
        {
            continue;
        }
        if (g_relay)
        {
            SendRelayed(p, node, 0, broadcast ? kRelayAll : static_cast<uint8_t>(node), data, size);
        }
        else
        {
            SendTo(p, data, size);
        }
    }
}

extern "C" long d3_ldn_receive(void * buffer, size_t size, uint32_t * from)
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_data == kNoSocket)
    {
        return -1;
    }
    static std::vector<uint8_t> relayed(kRelayHeader + 65536);
    for (;;)
    {
        sockaddr_in source = {};
        socklen_t length = sizeof(source);
        uint8_t * into = g_relay ? relayed.data() : static_cast<uint8_t *>(buffer);
        const size_t room = g_relay ? relayed.size() : size;
        long n = recvfrom(g_data, reinterpret_cast<char *>(into), static_cast<int>(room), 0, reinterpret_cast<sockaddr *>(&source), &length);
        if (n < 0)
        {
#ifdef _WIN32
            if (WSAGetLastError() == WSAEMSGSIZE)
            {
                continue;     // larger than the game's buffer: dropped, as elsewhere it is cut short
            }
#endif
            return -1;
        }
        if (g_relay)
        {
            int node = -1;
            const uint8_t * payload = nullptr;
            size_t payloadSize = 0;
            bool mine = g_host ? HostRelays(into, static_cast<size_t>(n), source, &node, &payload, &payloadSize)
                               : StationUnwraps(into, static_cast<size_t>(n), source, &node, &payload, &payloadSize);
            if (!mine)
            {
                continue;     // passed on, a keep-alive, or not from the network: nothing for the game
            }
            const size_t taken = std::min(payloadSize, size);     // cut short, as recvfrom does
            if (taken)
            {
                memcpy(buffer, payload, taken);
            }
            *from = NetworkOrder(SessionAddress(node));
            return static_cast<long>(taken);
        }
        for (int node = 0; node < kNodes; node++)
        {
            const Peer & p = g_peers[node];
            if (node != g_ownNode && p.used && p.port == source.sin_port && p.address == source.sin_addr.s_addr)
            {
                *from = NetworkOrder(SessionAddress(node));
                return n;
            }
        }
        // Not from a player in this network: dropped.
    }
}

// ---- Online play chosen in the game (online.h) ----

extern "C" void d3_online_select(const char * server, const char * passcode)
{
    std::lock_guard<std::mutex> lock(g_menuLock);
    g_menuChosen = server && *server;
    g_menuServer = g_menuChosen ? server : "";
    g_menuCode = g_menuChosen && passcode ? passcode : "";
}

extern "C" int d3_lan_peers_get(char * out, int size)
{
    std::string all;
    const std::string path = LanPeersPath();
    FILE * f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
    if (f)
    {
        char line[1024];
        while (fgets(line, sizeof(line), f))
        {
            all += line;
        }
        fclose(f);
    }
    while (!all.empty() && (all.back() == '\n' || all.back() == '\r'))
    {
        all.pop_back();
    }
    for (char & c : all)
    {
        if (c == '\n' || c == '\r' || c == '\t')
        {
            c = ',';
        }
    }
    if (size > 0)
    {
        snprintf(out, static_cast<size_t>(size), "%s", all.c_str());
    }
    return f != nullptr;
}

extern "C" int d3_lan_peers_set(const char * text)
{
    const std::string path = LanPeersPath();
    FILE * f = path.empty() ? nullptr : fopen(path.c_str(), "wb");
    if (!f)
    {
        fprintf(stderr, "ldn: cannot write %s\n", path.c_str());
        return 0;
    }
    fprintf(f, "%s\n", text ? text : "");
    fclose(f);
    fprintf(stderr, "ldn: LAN addresses now '%s'\n", text ? text : "");
    return 1;
}

extern "C" void d3_online_check(const char * text, const char * passcode, struct d3_online_result * out)
{
    memset(out, 0, sizeof(*out));
    if (!StartSockets())
    {
        out->status = D3_ONLINE_OTHER;
        snprintf(out->message, sizeof(out->message), "the network is not available");
        return;
    }
    OnlineServer server;
    if (!text || !ParseOnlineServer(text, &server))
    {
        out->status = D3_ONLINE_BAD_ADDRESS;
        snprintf(out->message, sizeof(out->message), "That is not a server address. Type host, host:port or the link the "
                                                     "server's owner gave you.");
        return;
    }
    Found f;
    std::string why;
    uint8_t key[32];
    bool haveKey = false;
    memset(key, 0, sizeof(key));
    out->status = AskServer(server, passcode ? passcode : "", 0, false, &f, &why, key);
    for (uint8_t b : key)
    {
        haveKey = haveKey || b != 0;
    }
    if (haveKey)
    {
        snprintf(out->key, sizeof(out->key), "%s", d3secure::Hex(key, 32).c_str());
        snprintf(out->fingerprint, sizeof(out->fingerprint), "%s", d3secure::Fingerprint(key).c_str());
    }
    if (out->status == D3_ONLINE_OK)
    {
        f.info.nodes[0].userName[32] = '\0';
        snprintf(out->name, sizeof(out->name), "%s", f.info.nodes[0].userName);
    }
    else
    {
        snprintf(out->message, sizeof(out->message), "%s", why.c_str());
    }
}

namespace {
std::mutex g_checkLock;
bool g_checkRunning = false;     // started and not yet collected
bool g_checkDone = false;
d3_online_result g_checkResult;
}

extern "C" int d3_online_check_start(const char * text, const char * passcode)
{
    std::lock_guard<std::mutex> lock(g_checkLock);
    if (g_checkRunning)
    {
        return 0;
    }
    g_checkRunning = true;
    g_checkDone = false;
    const std::string server = text ? text : "", code = passcode ? passcode : "";
    // Detached: a check still running when the game quits must not stop it.
    std::thread([server, code]() {
        d3_online_result r;
        d3_online_check(server.c_str(), code.c_str(), &r);
        std::lock_guard<std::mutex> lock(g_checkLock);
        g_checkResult = r;
        g_checkDone = true;
    }).detach();
    return 1;
}

extern "C" int d3_online_check_poll(struct d3_online_result * out)
{
    std::lock_guard<std::mutex> lock(g_checkLock);
    if (!g_checkRunning || !g_checkDone)
    {
        return 0;
    }
    *out = g_checkResult;
    d3secure::Wipe(&g_checkResult, sizeof(g_checkResult));
    g_checkRunning = false;
    return 1;
}

// An online server asks the home router to open its two ports (UPnP, upnp.h), so its
// owner need not forward them by hand; D3_SERVER_UPNP=0 leaves the router alone.
void OpenRouterPorts(uint16_t controlPort, uint16_t dataPort)
{
    const char * upnp = getenv("D3_SERVER_UPNP");
    if (upnp && strcmp(upnp, "0") == 0)
    {
        Log("router: not asked to open ports (D3_SERVER_UPNP=0); forward TCP %u and UDP %u yourself", controlPort, dataPort);
        return;
    }
    Log("router: asking it to open TCP %u and UDP %u (UPnP)", controlPort, dataPort);
    const std::string key = g_secureHost ? "#" + d3secure::Hex(g_serverPublic, 32) : std::string();
    d3upnp::Start({{true, controlPort}, {false, dataPort}}, "Diablo III server",
                  [controlPort, dataPort, key](const d3upnp::Outcome & o) {
                      if (!o.found)
                      {
                          Log("router: no router with UPnP answered; forward TCP %u and UDP %u to this computer yourself",
                              controlPort, dataPort);
                          return;
                      }
                      if (!o.failures.empty())
                      {
                          Log("router: it refused %s; forward those to this computer (%s) yourself", o.failures.c_str(),
                              o.localAddress.c_str());
                      }
                      if (!o.mapped.empty())
                      {
                          std::string opened;
                          for (const d3upnp::Port & p : o.mapped)
                          {
                              opened += (opened.empty() ? "" : " and ") + std::string(p.tcp ? "TCP " : "UDP ") + std::to_string(p.port);
                          }
                          Log("router: opened %s to %s; closed again when the server stops", opened.c_str(), o.localAddress.c_str());
                      }
                      if (o.publicAddress.empty())
                      {
                          Log("router: it did not give its public address; players use yours (search \"what is my IP\")");
                      }
                      else if (o.publicIsPrivate)
                      {
                          Log("router: its own internet address %s is private: another router, or your provider's NAT, is in "
                              "front of it, and players cannot reach this server through it",
                              o.publicAddress.c_str());
                      }
                      else
                      {
                          Log("router: players add %s:%u%s", o.publicAddress.c_str(), controlPort, key.c_str());
                      }
                  });
}

// ---- nn::ldn ----

namespace nn { namespace ldn {

Ipv4Address MakeIpv4Address(unsigned char a, unsigned char b, unsigned char c, unsigned char d)
{
    return Ipv4Address{static_cast<uint32_t>(a) << 24 | static_cast<uint32_t>(b) << 16 | static_cast<uint32_t>(c) << 8 | d};
}

bool operator==(Ipv4Address left, Ipv4Address right)
{
    return left.raw == right.raw;
}

Result Initialize()
{
    // With LAN play off (the lan setting, as the game started; on by default) local
    // wireless stays unavailable, as before.
    if (!d3_mod_start_on("lan"))
    {
        return Unavailable();
    }
    if (!StartSockets())
    {
        return Unavailable();
    }
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_state == State_None)
    {
        g_state = State_Initialized;
    }
    return ResultSuccess();
}

void Finalize()
{
    CloseNetwork();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state = State_None;
}

State GetState()
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_state;
}

Result OpenAccessPoint()
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_state != State_Initialized)
    {
        return InvalidState();
    }
    g_state = State_AccessPoint;
    g_advertiseSize = 0;
    return ResultSuccess();
}

Result CloseAccessPoint()
{
    CloseNetwork();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_state != State_AccessPoint && g_state != State_AccessPointCreated)
    {
        return InvalidState();
    }
    g_state = State_Initialized;
    return ResultSuccess();
}

Result SetAdvertiseData(const void * data, unsigned long size)
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (size > sizeof(g_advertise) || (size && !data))
    {
        return InvalidState();
    }
    if (g_state != State_AccessPoint && g_state != State_AccessPointCreated)
    {
        return InvalidState();
    }
    memcpy(g_advertise, data, size);
    g_advertiseSize = static_cast<uint16_t>(size);
    if (g_state == State_AccessPointCreated)
    {
        memcpy(g_info.advertiseData, g_advertise, sizeof(g_advertise));
        g_info.advertiseDataSize = g_advertiseSize;
    }
    return ResultSuccess();
}

Result CreateNetwork(const NetworkConfig & config, const SecurityConfig & security, const UserConfig & user)
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_state != State_AccessPoint)
    {
        return InvalidState();
    }
    const uint16_t first = EnvPort("D3_LDN_PORT", 41750);
    uint16_t port = first;
    for (int i = 0; i < kControlPorts && g_listen == kNoSocket; i++)
    {
        port = static_cast<uint16_t>(first + i);
        g_discovery = OpenUdp(port, &g_controlPort, true);
        g_listen = g_discovery != kNoSocket ? OpenListener(port) : kNoSocket;
        if (g_listen == kNoSocket)
        {
            CloseSocket(g_discovery);
        }
    }
    if (g_listen == kNoSocket || !OpenData())
    {
        Log("cannot host: ports %u-%u are in use or not allowed (set D3_LDN_PORT to others)", first, first + kControlPorts - 1);
        CloseSocket(g_discovery);
        CloseSocket(g_listen);
        CloseSocket(g_data);
        return Unavailable();
    }
    memset(&g_info, 0, sizeof(g_info));
    g_info.localCommunicationId = config.localCommunicationId;
    g_info.sceneId = config.sceneId;
    FillRandom(g_info.sessionId, sizeof(g_info.sessionId));
    FillRandom(g_info.bssid, sizeof(g_info.bssid));
    g_info.bssid[0] = static_cast<uint8_t>((g_info.bssid[0] & 0xfe) | 0x02);
    snprintf(g_info.ssid, sizeof(g_info.ssid), "D3LAN%02x%02x%02x%02x", g_info.sessionId[0], g_info.sessionId[1],
             g_info.sessionId[2], g_info.sessionId[3]);
    g_info.ssidLength = static_cast<uint8_t>(strlen(g_info.ssid));
    g_info.channel = config.channel ? config.channel : 1;
    g_info.linkLevel = 3;
    g_info.networkType = 2;
    FillRandom(g_info.serverRandom, sizeof(g_info.serverRandom));
    g_info.securityMode = security.securityMode;
    g_info.nodeCountMax = static_cast<int8_t>(config.nodeCountMax < 1 || config.nodeCountMax > kNodes ? kNodes : config.nodeCountMax);
    // A server with no hero (the headless host's D3_SERVER_NO_HERO) is a node of its own but
    // not a player, so the game's four players need one node more than it asks for.
    if (getenv("D3_SERVER_NO_HERO") && g_info.nodeCountMax < kNodes)
        g_info.nodeCountMax++;
    NodeInfo & self = g_info.nodes[0];
    self.ipv4Address = SessionAddress(0);
    memcpy(self.macAddress, g_info.bssid, sizeof(self.macAddress));
    self.nodeId = 0;
    self.isConnected = true;
    memcpy(self.userName, user.userName, sizeof(self.userName));
    self.userName[32] = '\0';
    self.localCommunicationVersion = config.localCommunicationVersion;
    g_info.nodeCount = 1;
    memcpy(g_info.advertiseData, g_advertise, sizeof(g_advertise));
    g_info.advertiseDataSize = g_advertiseSize;
    g_security = security;
    g_peers[0].used = true;
    g_peers[0].address = 0;          // stations put in where they reached the host
    g_peers[0].port = g_dataPort;
    memset(g_changes, 0, sizeof(g_changes));
    g_host = true;
    g_ownNode = 0;
    const char * relay = getenv("D3_SERVER_RELAY");
    g_relay = relay && *relay && strcmp(relay, "0") != 0;
    const char * code = getenv("D3_SERVER_CODE");
    g_secureHost = code && *code;
    if (g_secureHost)
    {
        // The server's key (server-key.txt in its save folder, made on first start) and the
        // passcode's key; players reach nothing here without both.
        if (!d3secure::LoadOrMakeKey(SavePath("server-key.txt"), g_serverSecret) ||
            (d3secure::PublicKey(g_serverSecret, g_serverPublic), !d3secure::PasscodeKey(code, g_serverPublic, g_serverPsk)))
        {
            Log("cannot host with a passcode: cannot read or make server-key.txt in the save folder, or not enough memory");
            g_secureHost = false;
            CloseSocket(g_discovery);
            CloseSocket(g_listen);
            CloseSocket(g_data);
            memset(&g_info, 0, sizeof(g_info));
            return Unavailable();
        }
        g_relay = true;
    }
    g_state = State_AccessPointCreated;
    Log("hosting '%s' on port %u (game traffic on port %u)", self.userName, port, ntohs(g_dataPort));
    if (g_secureHost)
    {
        Log("passcode required; traffic encrypted and relayed. Key fingerprint %s", d3secure::Fingerprint(g_serverPublic).c_str());
        Log("players join with D3_ONLINE_SERVER=<this server's address>:%u#%s and D3_ONLINE_CODE=<the passcode>", port,
            d3secure::Hex(g_serverPublic, 32).c_str());
    }
    else if (g_relay)
    {
        Log("relaying the game's traffic: players reach each other only through this host, and see no one's address");
    }
    if (g_relay)
    {
        OpenRouterPorts(port, ntohs(g_dataPort));
    }
    StartThread();
    return ResultSuccess();
}

Result DestroyNetwork()
{
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        if (g_state != State_AccessPointCreated)
        {
            return InvalidState();
        }
    }
    CloseNetwork();
    d3upnp::Stop();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state = State_AccessPoint;
    Log("stopped hosting");
    return ResultSuccess();
}

Result OpenStation()
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_state != State_Initialized)
    {
        return InvalidState();
    }
    g_state = State_Station;
    return ResultSuccess();
}

Result CloseStation()
{
    CloseNetwork();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_state != State_Station && g_state != State_StationConnected)
    {
        return InvalidState();
    }
    g_state = State_Initialized;
    return ResultSuccess();
}

Result Scan(NetworkInfo * out, int * count, int capacity, const ScanFilter & filter, int)
{
    *count = 0;
    if (!StartSockets())
    {
        return Unavailable();
    }
    uint8_t ownSession[16] = {};
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        if (g_state == State_None)
        {
            return InvalidState();
        }
        if (g_host)
        {
            memcpy(ownSession, g_info.sessionId, sizeof(ownSession));
        }
    }
    uint64_t wanted = (filter.flag & 1) ? filter.localCommunicationId : 0;
    OnlineServer server;
    std::string passcode;
    if (OnlineWithPasscode(&server, &passcode))
    {
        std::vector<Found> found = SecureScan(server, passcode, wanted);
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_found = found;
        for (const Found & f : found)
        {
            if (*count < capacity && (!wanted || f.info.localCommunicationId == wanted) &&
                memcmp(f.info.sessionId, ownSession, sizeof(ownSession)) != 0)
            {
                out[(*count)++] = f.info;
            }
        }
        return ResultSuccess();
    }
    RawSocket s = OpenUdp(0, nullptr, true);
    if (s == kNoSocket)
    {
        return Unavailable();
    }
    Writer w(MSG_SCAN);
    w.Put(&wanted, sizeof(wanted));
    w.bytes.resize(kScanSize);     // padded to a reply's size
    const std::vector<uint8_t> & request = w.Done();
    for (const sockaddr_in & to : ScanTargets())
    {
        sendto(s, reinterpret_cast<const char *>(request.data()), static_cast<int>(request.size()), 0,
               reinterpret_cast<const sockaddr *>(&to), sizeof(to));
    }
    std::vector<Found> found;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
    std::vector<uint8_t> buffer(kScanReplySize + 1);     // one byte more, so that a larger datagram shows
    while (std::chrono::steady_clock::now() < deadline)
    {
        pollfd p = {s, POLLIN, 0};
        d3_poll(&p, 1, 50);
        for (;;)
        {
            sockaddr_in from = {};
            socklen_t length = sizeof(from);
            long n = recvfrom(s, reinterpret_cast<char *>(buffer.data()), static_cast<int>(buffer.size()), 0,
                              reinterpret_cast<sockaddr *>(&from), &length);
            if (n < 0)
            {
                break;
            }
            Found f;
            char build[16];
            f.address = from.sin_addr.s_addr;
            if (!ParseScanReply(buffer.data(), static_cast<size_t>(n), &f.port, &f.info, build))
            {
                // A copy that speaks another version of these messages: said once for each.
                uint32_t magic = 0;
                if (n >= static_cast<long>(kHeaderSize))
                {
                    memcpy(&magic, buffer.data() + 4, 4);
                }
                static std::vector<uint32_t> toldVersion;
                if (magic == kMagic && buffer[8] != kVersion &&
                    std::find(toldVersion.begin(), toldVersion.end(), f.address) == toldVersion.end())
                {
                    toldVersion.push_back(f.address);
                    Log("not listing a game at %s: it runs an %s build of this game", AddressText(f.address, 0).c_str(),
                        buffer[8] < kVersion ? "older" : "newer");
                }
                continue;
            }
            if (!UsableAddress(f.address) || (wanted && f.info.localCommunicationId != wanted) ||
                memcmp(f.info.sessionId, ownSession, sizeof(ownSession)) == 0)
            {
                continue;
            }
            if (strcmp(build, BuildKind()) != 0)
            {
                // Said once for each such game, not on every scan.
                static std::vector<std::string> told;
                std::string key(reinterpret_cast<const char *>(f.info.sessionId), sizeof(f.info.sessionId));
                if (std::find(told.begin(), told.end(), key) == told.end())
                {
                    told.push_back(key);
                    f.info.nodes[0].userName[32] = '\0';
                    Log("not listing '%s' at %s: it is a %s, and this is a %s", f.info.nodes[0].userName,
                        AddressText(f.address, 0).c_str(), KindText(build).c_str(), KindText(BuildKind()).c_str());
                }
                continue;
            }
            bool seen = false;
            for (const Found & g : found)
            {
                seen = seen || memcmp(g.info.sessionId, f.info.sessionId, sizeof(f.info.sessionId)) == 0;
            }
            if (!seen)
            {
                found.push_back(f);
            }
        }
    }
    CloseSocket(s);
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_found = found;
    for (const Found & f : found)
    {
        if (*count < capacity)
        {
            out[(*count)++] = f.info;
        }
    }
    static size_t lastCount = static_cast<size_t>(-1);
    if (found.size() != lastCount)
    {
        Log("scan found %d game%s", static_cast<int>(found.size()), found.size() == 1 ? "" : "s");
        lastCount = found.size();
    }
    return ResultSuccess();
}

Result Connect(const NetworkInfo & network, const SecurityConfig & security, const UserConfig & user, int version, ConnectOption)
{
    Found target;
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        if (g_state != State_Station)
        {
            return InvalidState();
        }
        bool known = false;
        for (const Found & f : g_found)
        {
            if (memcmp(f.info.sessionId, network.sessionId, sizeof(network.sessionId)) == 0)
            {
                target = f;
                known = true;
            }
        }
        if (!known)
        {
            return NotFound();
        }
        if (!OpenData())
        {
            return Unavailable();
        }
    }
    Connection c;
    c.address = target.address;
    if (target.secure)
    {
        OnlineServer server;
        std::string passcode, why;
        if (!OnlineWithPasscode(&server, &passcode) ||
            OpenSecure(target.address, server, passcode, &c, &why, true, nullptr) != D3_ONLINE_OK)
        {
            Log("cannot join the online server at %s: %s", AddressText(target.address, target.port).c_str(),
                why.empty() ? "D3_ONLINE_SERVER or D3_ONLINE_CODE changed" : why.c_str());
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            CloseSocket(g_data);
            return ConnectionFailed();
        }
    }
    else
    {
        c.socket = ConnectTcp(target.address, target.port, 3000);
        if (c.socket == kNoSocket)
        {
            Log("cannot reach the host at %s", AddressText(target.address, target.port).c_str());
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            CloseSocket(g_data);
            return ConnectionFailed();
        }
    }
    RawSocket s = c.socket;
    Writer w(MSG_JOIN);
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        w.Put16(g_dataPort);
    }
    w.Put16(static_cast<uint16_t>(version));
    w.Put16(security.passphraseSize);
    w.Put(security.passphrase, sizeof(security.passphrase));
    w.Put(user.userName, sizeof(user.userName));
    w.Put(BuildKind(), kBuildSize);
    int node = -1;
    bool refused = false;
    uint8_t reason = 0;
    if (SendMessage(c, w.Done()))
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (node < 0 && !refused && std::chrono::steady_clock::now() < deadline)
        {
            pollfd q = {s, POLLIN, 0};
            d3_poll(&q, 1, 50);
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            bool ok = Pump(c, [&](uint8_t type, Reader & r) {
                if (type == MSG_REJECT && node < 0)
                {
                    reason = r.Get8();
                    refused = r.ok && r.left == 0;
                    return refused;
                }
                if (type == MSG_ACCEPT && node < 0)
                {
                    int n = r.Get8();
                    if (n <= 0 || n >= kNodes || !ReadPeers(r, target.address, target.info.sessionId) ||
                        !g_info.nodes[n].isConnected)
                    {
                        return false;
                    }
                    node = n;
                    return true;
                }
                return type == MSG_UPDATE && node >= 0 && ReadPeers(r, target.address, target.info.sessionId);
            });
            if (!ok)
            {
                break;
            }
        }
    }
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (node < 0)
    {
        if (refused)
        {
            Log("the host at %s refused to let us join (%s)", AddressText(target.address, target.port).c_str(),
                reason == 4 ? "a different kind of build, or different mods that add items" : RejectText(reason, "").c_str());
        }
        else if (c.plainReject == 1)
        {
            Log("the online server at %s refused the passcode (D3_ONLINE_CODE)", AddressText(target.address, target.port).c_str());
        }
        else
        {
            Log("no answer from the host at %s", AddressText(target.address, target.port).c_str());
        }
        CloseSocket(s);
        CloseSocket(g_data);
        memset(&g_info, 0, sizeof(g_info));
        for (Peer & peer : g_peers)
        {
            peer = Peer();
        }
        return ConnectionFailed();
    }
    g_connections.clear();
    g_connections.push_back(c);
    if (c.stage == STAGE_SECURE)
    {
        g_seals[0] = c.datagrams;
    }
    g_ownNode = node;
    g_host = false;
    memset(g_changes, 0, sizeof(g_changes));
    for (int i = 0; i < kNodes; i++)
    {
        if (g_info.nodes[i].isConnected)
        {
            g_changes[i] = 1;
        }
    }
    g_state = State_StationConnected;
    Log("joined '%s' at %s as node %d%s", g_info.nodes[0].userName, AddressText(target.address, target.port).c_str(), node,
        g_seals[0].on ? " (passcode accepted; traffic encrypted and relayed by the server)"
                      : g_relay ? " (the host relays the game's traffic)" : "");
    if (g_relay)
    {
        SendKeepAlive();
    }
    StartThread();
    return ResultSuccess();
}

Result Disconnect()
{
    {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        if (g_state != State_Station && g_state != State_StationConnected)
        {
            return g_state == State_None ? InvalidState() : ResultSuccess();
        }
    }
    CloseNetwork();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state = State_Station;
    return ResultSuccess();
}

Result GetIpv4Address(Ipv4Address * address, SubnetMask * mask)
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_ownNode < 0 || (g_state != State_AccessPointCreated && g_state != State_StationConnected))
    {
        return InvalidState();
    }
    address->raw = SessionAddress(g_ownNode);
    if (mask)
    {
        mask->raw = 0xffffff00u;
    }
    return ResultSuccess();
}

Result GetNetworkInfo(NetworkInfo * info, NodeLatestUpdate * updates, int count)
{
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_state != State_AccessPointCreated && g_state != State_StationConnected)
    {
        return InvalidState();
    }
    *info = g_info;
    for (int i = 0; i < count && i < kNodes; i++)
    {
        memset(&updates[i], 0, sizeof(updates[i]));
        updates[i].stateChange = g_changes[i];
        g_changes[i] = 0;
    }
    return ResultSuccess();
}

}}  // namespace nn::ldn

// LAN play with a PS4: real UDP sockets for the game's own LAN code (ps4_lan.h).
//
//   D3_PS4_LAN=1            the mode is on from the start, without the menu (tests)
//   D3_PS4_LAN_IP=a.b.c.d   this computer's address, when the one found is the wrong one
//   D3_PS4_LAN_LOG=1        every datagram's size and address in the log
//
// With a loopback address (127.x.y.z) broadcasts go to 127.0.0.2 to 127.0.0.9, so copies on
// one computer, each with its own address, find each other.
#include "ps4_lan.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
typedef SOCKET RawSocket;
static const RawSocket kNoSocket = INVALID_SOCKET;
#define d3_close_socket closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int RawSocket;
static const RawSocket kNoSocket = -1;
#define d3_close_socket close
#endif

#include <atomic>
#include <mutex>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <time.h>
#include <vector>

namespace {

// Error numbers as the game's network library tests them.
const int kBadSocket = 9;
const int kWouldBlock = 11;
const int kInvalid = 22;
const int kAddressInUse = 98;
const int kAddressUnavailable = 99;
const int kUnreachable = 101;

const int kSlots = 64;

struct Slot {
    bool used = false;
    bool bound = false;
    RawSocket socket = kNoSocket;
};

std::mutex g_lock;
Slot g_slots[kSlots];
std::vector<uint64_t> g_seen;       // peers already named in the log
std::vector<uint32_t> g_refused;    // addresses already refused in the log

void Log(const char * format, ...) __attribute__((format(printf, 1, 2)));
void Log(const char * format, ...)
{
    va_list args;
    va_start(args, format);
    char text[256];
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    fprintf(stderr, "ps4lan: %s\n", text);
}

std::string Text(uint32_t address)
{
    const uint8_t * b = reinterpret_cast<const uint8_t *>(&address);
    char text[16];
    snprintf(text, sizeof(text), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return text;
}

bool EnvOn(const char * name)
{
    const char * value = getenv(name);
    return value && *value && *value != '0';
}

// Off at every start: the menu turns it on, or D3_PS4_LAN.
std::atomic<int> & Active()
{
#ifdef D3_MOD_PS4_LAN
    static std::atomic<int> on(EnvOn("D3_PS4_LAN") ? 1 : 0);
#else
    static std::atomic<int> on(0);      // a build without the mod stays off
#endif
    return on;
}

bool LogAll()
{
    static const bool on = EnvOn("D3_PS4_LAN_LOG");
    return on;
}

bool Start()
{
#ifdef _WIN32
    static const bool started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return started;
#else
    return true;
#endif
}

bool Loopback(uint32_t address) { return ntohl(address) >> 24 == 127; }

// On a home network, a VPN or this computer: 10/8, 172.16/12, 192.168/16, 100.64/10,
// 169.254/16 and 127/8.
bool Private(uint32_t address)
{
    const uint32_t a = ntohl(address);
    return a >> 24 == 10 || a >> 20 == 0xac1 || a >> 16 == 0xc0a8 || a >> 22 == (0x6440 >> 6) || a >> 16 == 0xa9fe ||
           a >> 24 == 127;
}

struct Adapter {
    uint32_t address;
    uint32_t mask;
};

std::vector<Adapter> Adapters()
{
    std::vector<Adapter> found;
#ifdef _WIN32
    RawSocket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kNoSocket)
    {
        return found;
    }
    INTERFACE_INFO list[64];
    DWORD bytes = 0;
    if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, nullptr, 0, list, sizeof(list), &bytes, nullptr, nullptr) == 0)
    {
        for (DWORD i = 0; i < bytes / sizeof(list[0]); i++)
        {
            if ((list[i].iiFlags & IFF_UP) && !(list[i].iiFlags & IFF_LOOPBACK))
            {
                found.push_back({static_cast<uint32_t>(list[i].iiAddress.AddressIn.sin_addr.s_addr),
                                 static_cast<uint32_t>(list[i].iiNetmask.AddressIn.sin_addr.s_addr)});
            }
        }
    }
    d3_close_socket(s);
#else
    ifaddrs * all = nullptr;
    if (getifaddrs(&all) == 0)
    {
        for (ifaddrs * f = all; f; f = f->ifa_next)
        {
            if (f->ifa_addr && f->ifa_netmask && f->ifa_addr->sa_family == AF_INET && (f->ifa_flags & IFF_UP) &&
                !(f->ifa_flags & IFF_LOOPBACK))
            {
                found.push_back({static_cast<uint32_t>(reinterpret_cast<sockaddr_in *>(f->ifa_addr)->sin_addr.s_addr),
                                 static_cast<uint32_t>(reinterpret_cast<sockaddr_in *>(f->ifa_netmask)->sin_addr.s_addr)});
            }
        }
        freeifaddrs(all);
    }
#endif
    return found;
}

// The address this computer reaches other networks from. Connecting a UDP socket only looks
// up the route; nothing is sent (the address is one reserved for documentation).
uint32_t RouteAddress()
{
    RawSocket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kNoSocket)
    {
        return 0;
    }
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(9);
    a.sin_addr.s_addr = htonl(0xc0000201u);     // 192.0.2.1
    socklen_t length = sizeof(a);
    uint32_t address = 0;
    if (connect(s, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0 &&
        getsockname(s, reinterpret_cast<sockaddr *>(&a), &length) == 0)
    {
        address = a.sin_addr.s_addr;
    }
    d3_close_socket(s);
    return address;
}

// D3_PS4_LAN_IP, or 0.
uint32_t ChosenAddress()
{
    static const uint32_t chosen = [] {
        const char * text = getenv("D3_PS4_LAN_IP");
        in_addr a = {};
        if (text && *text && inet_pton(AF_INET, text, &a) != 1)
        {
            Log("D3_PS4_LAN_IP is not an address: %s", text);
        }
        return static_cast<uint32_t>(a.s_addr);
    }();
    return chosen;
}

bool Find(uint32_t * address, uint32_t * mask)
{
    const uint32_t chosen = ChosenAddress();
    if (chosen && Loopback(chosen))
    {
        *address = chosen;
        *mask = htonl(0xff000000u);
        return true;
    }
    const std::vector<Adapter> adapters = Adapters();
    const uint32_t wanted = chosen ? chosen : RouteAddress();
    const Adapter * best = nullptr;
    for (const Adapter & a : adapters)
    {
        if (a.address == wanted && Private(a.address))
        {
            best = &a;
            break;
        }
        if (!best && !chosen && Private(a.address) && ntohl(a.address) >> 16 != 0xa9fe)
        {
            best = &a;
        }
    }
    if (!best)
    {
        return false;
    }
    *address = best->address;
    *mask = best->mask;
    return true;
}

struct Config {
    bool ok = false;
    uint32_t address = 0, mask = 0;
};

// The address, looked up again every few seconds (the game asks on every network update).
Config Current()
{
    static std::mutex lock;
    static Config config;
    static time_t checked = 0;
    std::lock_guard<std::mutex> hold(lock);
    const time_t now = time(nullptr);
    if (checked == 0 || now - checked >= 5)
    {
        Config next;
        next.ok = Start() && Find(&next.address, &next.mask);
        if (checked == 0 || next.ok != config.ok || next.address != config.address)
        {
            Log("%s", next.ok ? ("this computer is " + Text(next.address) + " mask " + Text(next.mask)).c_str()
                              : "no LAN address found");
        }
        config = next;
        checked = now;
    }
    return config;
}

int LastError()
{
#ifdef _WIN32
    switch (WSAGetLastError())
    {
    case WSAEWOULDBLOCK:
    case WSAECONNRESET:      // an earlier datagram found no listener
    case WSAENETRESET:
    case WSAEMSGSIZE: return kWouldBlock;
    case WSAEADDRINUSE:
    case WSAEACCES: return kAddressInUse;
    case WSAEADDRNOTAVAIL: return kAddressUnavailable;
    case WSAEINVAL: return kInvalid;
    default: return kUnreachable;
    }
#else
    switch (errno)
    {
    case EAGAIN:
    case EINTR:
    case ECONNREFUSED: return kWouldBlock;
    case EADDRINUSE: return kAddressInUse;
    case EADDRNOTAVAIL: return kAddressUnavailable;
    case EINVAL: return kInvalid;
    default: return kUnreachable;
    }
#endif
}

RawSocket SocketOf(int slot)
{
    std::lock_guard<std::mutex> hold(g_lock);
    return slot >= 0 && slot < kSlots && g_slots[slot].used ? g_slots[slot].socket : kNoSocket;
}

void Met(uint32_t address, uint16_t port, const char * how)
{
    std::lock_guard<std::mutex> hold(g_lock);
    const uint64_t key = static_cast<uint64_t>(address) << 16 | port;
    for (uint64_t seen : g_seen)
    {
        if (seen == key)
        {
            return;
        }
    }
    if (g_seen.size() >= 256)
    {
        g_seen.clear();
    }
    g_seen.push_back(key);
    Log("%s %s:%u", how, Text(address).c_str(), ntohs(port));
}

void Refuse(uint32_t address, const char * how)
{
    std::lock_guard<std::mutex> hold(g_lock);
    for (uint32_t seen : g_refused)
    {
        if (seen == address)
        {
            return;
        }
    }
    if (g_refused.size() < 64)
    {
        g_refused.push_back(address);
        Log("refused: %s %s, which is not on this network", how, Text(address).c_str());
    }
}

long SendOne(RawSocket s, const void * data, size_t size, uint32_t address, uint16_t port)
{
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = port;
    a.sin_addr.s_addr = address;
    const long n = static_cast<long>(sendto(s, static_cast<const char *>(data), static_cast<int>(size), 0,
                                            reinterpret_cast<sockaddr *>(&a), sizeof(a)));
    const int error = n < 0 ? LastError() : 0;
    if (LogAll())
    {
        Log("> %s:%u %u bytes type %u%s", Text(address).c_str(), ntohs(port), static_cast<unsigned>(size),
            size ? static_cast<const uint8_t *>(data)[0] : 0u, n < 0 ? " FAILED" : "");
    }
    return n < 0 ? -error : n;
}

}  // namespace

int d3_ps4_lan_active(void) { return Active().load(std::memory_order_relaxed); }

void d3_ps4_lan_set(int on)
{
    if (Active().exchange(on ? 1 : 0) != (on ? 1 : 0))
    {
        Log("LAN Play (PS4) is %s", on ? "on" : "off");
    }
}

int d3_ps4_lan_config(uint32_t * address, uint32_t * mask, uint32_t * gateway)
{
    const Config config = Current();
    if (!config.ok)
    {
        return 0;
    }
    if (address) *address = config.address;
    if (mask) *mask = config.mask;
    if (gateway) *gateway = 0;      // only UPnP asks for it, and a LAN game uses none
    return 1;
}

int d3_ps4_lan_open(void)
{
    if (!Start())
    {
        return -1;
    }
    RawSocket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kNoSocket)
    {
        return -1;
    }
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&on), sizeof(on));
#ifdef _WIN32
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    BOOL off = FALSE;
    DWORD bytes = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &bytes, nullptr, nullptr);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
#endif
    std::lock_guard<std::mutex> hold(g_lock);
    for (int i = 0; i < kSlots; i++)
    {
        if (!g_slots[i].used)
        {
            g_slots[i].used = true;
            g_slots[i].bound = false;
            g_slots[i].socket = s;
            return i;
        }
    }
    d3_close_socket(s);
    return -1;
}

void d3_ps4_lan_close(int slot)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (slot >= 0 && slot < kSlots && g_slots[slot].used)
    {
        d3_close_socket(g_slots[slot].socket);
        g_slots[slot] = Slot();
    }
}

int d3_ps4_lan_bind(int slot, uint32_t address, uint16_t port)
{
    RawSocket s = SocketOf(slot);
    if (s == kNoSocket)
    {
        return -kBadSocket;
    }
    // "Any" stays any on a real LAN, so broadcasts arrive. Copies on one computer each keep
    // to their own loopback address.
    const Config config = Current();
    if (config.ok && Loopback(config.address))
    {
        address = config.address;
    }
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = port;
    a.sin_addr.s_addr = address;
    if (bind(s, reinterpret_cast<sockaddr *>(&a), sizeof(a)) != 0)
    {
        const int error = LastError();
        Log("cannot use %s port %u (error %d)", Text(address).c_str(), ntohs(port), error);
        return -error;
    }
    if (port)
    {
        Log("listening at %s:%u", Text(address).c_str(), ntohs(port));
    }
    std::lock_guard<std::mutex> hold(g_lock);
    g_slots[slot].bound = true;
    return 0;
}

long d3_ps4_lan_send(int slot, const void * data, size_t size, uint32_t address, uint16_t port)
{
    RawSocket s = SocketOf(slot);
    if (s == kNoSocket)
    {
        return -kBadSocket;
    }
    const Config config = Current();
    if (!config.ok)
    {
        return -kUnreachable;
    }
    bool bound;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        bound = g_slots[slot].bound;
    }
    if (!bound)
    {
        d3_ps4_lan_bind(slot, config.address, 0);     // send from the address the game was told
    }
    const bool broadcast = address == 0xffffffffu || address == (config.address | ~config.mask);
    if (broadcast && Loopback(config.address))
    {
        for (uint32_t last = 2; last <= 9; last++)
        {
            const uint32_t to = htonl(0x7f000000u | last);
            if (to != config.address)
            {
                SendOne(s, data, size, to, port);
            }
        }
        return static_cast<long>(size);
    }
    if (!broadcast && !Private(address))
    {
        Refuse(address, "sending to");
        return -kUnreachable;
    }
    if (!broadcast)
    {
        Met(address, port, "first sent to");
    }
    return SendOne(s, data, size, address, port);
}

long d3_ps4_lan_receive(int slot, void * buffer, size_t size, uint32_t * address, uint16_t * port)
{
    RawSocket s = SocketOf(slot);
    if (s == kNoSocket)
    {
        return -kBadSocket;
    }
    for (int i = 0; i < 16; i++)
    {
        sockaddr_in a = {};
        socklen_t length = sizeof(a);
        const long n = static_cast<long>(recvfrom(s, static_cast<char *>(buffer), static_cast<int>(size), 0,
                                                  reinterpret_cast<sockaddr *>(&a), &length));
        if (n < 0)
        {
            // An unbound socket has nothing to read yet; Windows calls that invalid.
            const int error = LastError();
            return -(error == kInvalid ? kWouldBlock : error);
        }
        if (!Private(a.sin_addr.s_addr))
        {
            Refuse(a.sin_addr.s_addr, "a datagram from");
            continue;
        }
        Met(a.sin_addr.s_addr, a.sin_port, "first heard from");
        if (LogAll())
        {
            Log("< %s:%u %d bytes type %u", Text(a.sin_addr.s_addr).c_str(), ntohs(a.sin_port), static_cast<int>(n),
                n ? static_cast<uint8_t *>(buffer)[0] : 0u);
        }
        *address = a.sin_addr.s_addr;
        *port = a.sin_port;
        return n;
    }
    return -kWouldBlock;
}

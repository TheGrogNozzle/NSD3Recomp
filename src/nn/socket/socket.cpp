// nn::socket. There is no network: the port does not talk to the game's online
// services, which need a console's credentials. Start-up, shutdown, the byte-order
// helpers and address formatting are real; every call that would open or use a
// connection behaves like a console with no network attached: sockets can be made
// and set up, what is sent goes nowhere, nothing ever arrives, and connecting fails
// with "network is unreachable". (Failing socket creation itself is not an option:
// the game's network library then does not start, and later code assumes it did.)
//
// The one exception is local wireless play (src/nn/ldn/ldn.cpp): a UDP socket the game
// binds to its own address in a local-wireless session sends to, and receives from, the
// other players in that session only (ldn_lan.h).
//
// While "LAN Play (PS4)" is chosen, UDP sockets are real ones that reach the LAN and nothing
// else (ps4_lan.h).
#include "nn/nn_types.h"
#include "nn/ldn/ldn_lan.h"
#include "ps4_lan.h"

#include <time.h>

namespace nn { namespace socket {

class Config;

Result Initialize(const Config &)
{
    return ResultSuccess();
}

Result Finalize()
{
    return ResultSuccess();
}

unsigned int InetHtonl(unsigned int value) { return __builtin_bswap32(value); }
unsigned short InetHtons(unsigned short value) { return __builtin_bswap16(value); }
unsigned int InetNtohl(unsigned int value) { return __builtin_bswap32(value); }
unsigned short InetNtohs(unsigned short value) { return __builtin_bswap16(value); }

}}  // namespace nn::socket

// The Switch's own socket types; only pointers to them pass through here.
struct sockaddr;
struct addrinfo;
struct hostent;
struct pollfd;
struct in_addr { unsigned int s_addr; };

namespace nn { namespace socket {

// Error numbers as the game's network library tests them (DemonWare's
// bdPlatformSocket::platformErrToBDErr): EAGAIN is 11.
const int kWouldBlock = 11;         // EAGAIN: nothing to read yet
const int kUnreachable = 101;       // ENETUNREACH
const int kSockets = 1024;
static thread_local int t_error;
static int g_nextSocket = 3;

// What the game's sockets are: only whether one is joined to the local-wireless session,
// and at which port it was bound (the session's players all use the same one).
struct SocketState {
    bool session;
    unsigned short port;            // network byte order, as bound
    int real;                       // LAN play with a PS4: its real socket + 1, or 0
};
static SocketState g_sockets[kSockets];

static int Fail(int error)
{
    t_error = error;
    return -1;
}

// The Switch's sockaddr_in: length, family (2), port and address in network order.
struct SwitchAddress {
    unsigned char length;
    unsigned char family;
    unsigned short port;
    unsigned int address;
    unsigned char zero[8];
};
static_assert(sizeof(SwitchAddress) == 16, "sockaddr_in");

static SocketState * Find(int socket)
{
    return socket >= 0 && socket < kSockets ? &g_sockets[socket] : nullptr;
}

int GetLastErrno() { return t_error; }
int Socket(int, int type, int)
{
    int socket = __atomic_fetch_add(&g_nextSocket, 1, __ATOMIC_RELAXED) & (kSockets - 1);
    g_sockets[socket] = SocketState{};
    if (type == 2 && d3_ps4_lan_active())       // SOCK_DGRAM
    {
        g_sockets[socket].real = d3_ps4_lan_open() + 1;
    }
    return socket;
}
int Close(int socket)
{
    if (SocketState * s = Find(socket))
    {
        if (s->real)
        {
            d3_ps4_lan_close(s->real - 1);
        }
        *s = SocketState{};
    }
    return 0;
}
int Bind(int socket, const sockaddr * address, unsigned int size)
{
    SocketState * s = Find(socket);
    if (s && address && size >= sizeof(SwitchAddress))
    {
        const SwitchAddress * a = reinterpret_cast<const SwitchAddress *>(address);
        s->session = a->family == 2 && d3_ldn_is_own_address(a->address);
        s->port = a->port;
        if (s->real && !s->session)
        {
            int result = d3_ps4_lan_bind(s->real - 1, a->address, a->port);
            return result < 0 ? Fail(-result) : 0;
        }
    }
    return 0;
}
int Connect(int, const sockaddr *, unsigned int) { return Fail(kUnreachable); }
int Fcntl(int, int, ...) { return 0; }
int SetSockOpt(int, int, int, const void *, unsigned int) { return 0; }
int Poll(pollfd *, unsigned long, int timeoutMs)
{
    // Nothing ever becomes ready: wait as asked (briefly, so that no caller spins) and say so.
    timespec wait = {0, (timeoutMs < 0 || timeoutMs > 50 ? 50 : timeoutMs) * 1000000L};
    nanosleep(&wait, nullptr);
    return 0;
}
long Recv(int, void *, unsigned long, int) { return Fail(kWouldBlock); }
long RecvFrom(int socket, void * buffer, unsigned long size, int, sockaddr * from, unsigned int * fromSize)
{
    SocketState * s = Find(socket);
    if (s && s->real && !s->session)
    {
        SwitchAddress a = {};
        long n = d3_ps4_lan_receive(s->real - 1, buffer, size, &a.address, &a.port);
        if (n < 0)
        {
            return Fail(static_cast<int>(-n));
        }
        if (from && fromSize && *fromSize >= sizeof(a))
        {
            a.length = sizeof(a);
            a.family = 2;
            __builtin_memcpy(from, &a, sizeof(a));
            *fromSize = sizeof(a);
        }
        return n;
    }
    if (!s || !s->session)
    {
        return Fail(kWouldBlock);
    }
    unsigned int sender = 0;
    long n = d3_ldn_receive(buffer, size, &sender);
    if (n < 0)
    {
        return Fail(kWouldBlock);
    }
    if (from && fromSize && *fromSize >= sizeof(SwitchAddress))
    {
        SwitchAddress a = {};
        a.length = sizeof(a);
        a.family = 2;
        a.port = s->port;
        a.address = sender;
        __builtin_memcpy(from, &a, sizeof(a));
        *fromSize = sizeof(a);
    }
    return n;
}
long Send(int, const void *, unsigned long size, int) { return static_cast<long>(size); }
long SendTo(int socket, const void * data, unsigned long size, int, const sockaddr * to, unsigned int toSize)
{
    SocketState * s = Find(socket);
    if (s && s->real && !s->session)
    {
        const SwitchAddress * a = reinterpret_cast<const SwitchAddress *>(to);
        if (!a || toSize < sizeof(*a))
        {
            return Fail(22);        // EINVAL
        }
        long n = d3_ps4_lan_send(s->real - 1, data, size, a->address, a->port);
        return n < 0 ? Fail(static_cast<int>(-n)) : n;
    }
    if (s && s->session && to && toSize >= sizeof(SwitchAddress))
    {
        d3_ldn_send(data, size, reinterpret_cast<const SwitchAddress *>(to)->address);
    }
    return static_cast<long>(size);
}
hostent * GetHostByName(const char *) { return nullptr; }
int GetAddrInfo(const char *, const char *, const addrinfo *, addrinfo ** result)
{
    if (result)
    {
        *result = nullptr;
    }
    return 2;       // EAI_AGAIN: the name could not be looked up for now
}
void FreeAddrInfo(addrinfo *) {}

// "1.2.3.4" to four bytes and back. Only IPv4 (family 2); returns as inet_pton does.
int InetPton(int family, const char * text, void * out)
{
    if (family != 2 || !text || !out)
    {
        return family == 2 ? 0 : -1;
    }
    unsigned char bytes[4];
    for (int i = 0; i < 4; i++)
    {
        if (*text < '0' || *text > '9')
        {
            return 0;
        }
        unsigned value = 0;
        while (*text >= '0' && *text <= '9')
        {
            value = value * 10 + static_cast<unsigned>(*text++ - '0');
            if (value > 255)
            {
                return 0;
            }
        }
        bytes[i] = static_cast<unsigned char>(value);
        if (i < 3 && *text++ != '.')
        {
            return 0;
        }
    }
    if (*text)
    {
        return 0;
    }
    __builtin_memcpy(out, bytes, 4);
    return 1;
}

static void Format(const unsigned char * b, char * out, unsigned int size)
{
    char text[16];
    int n = 0;
    for (int i = 0; i < 4; i++)
    {
        unsigned v = b[i];
        if (v >= 100) text[n++] = static_cast<char>('0' + v / 100);
        if (v >= 10) text[n++] = static_cast<char>('0' + v / 10 % 10);
        text[n++] = static_cast<char>('0' + v % 10);
        text[n++] = i < 3 ? '.' : '\0';
    }
    for (unsigned int i = 0; i < size; i++)
    {
        out[i] = i < static_cast<unsigned int>(n) ? text[i] : '\0';
    }
    if (size)
    {
        out[size - 1] = '\0';
    }
}

const char * InetNtop(int family, const void * address, char * out, unsigned int size)
{
    if (family != 2 || !address || !out || size < 16)
    {
        return nullptr;
    }
    Format(static_cast<const unsigned char *>(address), out, size);
    return out;
}

char * InetNtoa(in_addr address)
{
    static char text[16];
    Format(reinterpret_cast<const unsigned char *>(&address.s_addr), text, sizeof(text));
    return text;
}

}}  // namespace nn::socket

extern "C" {
unsigned short nnsocketInetHtons(unsigned short value) { return __builtin_bswap16(value); }
unsigned short nnsocketInetNtohs(unsigned short value) { return __builtin_bswap16(value); }
}

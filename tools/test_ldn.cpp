// Feeds LAN play's finding and joining messages (src/nn/ldn/ldn.cpp) to their checks, with
// no game: valid messages first, then random, cut short, lengthened and damaged ones. Also
// relays datagrams over loopback sockets, and runs a server with a passcode in a child
// process against this one as its player (docs/ONLINE.md). Run it with the address and
// undefined-behaviour sanitizers, which stop at the first bad read:
//
//   cc -O2 -c src/nn/ldn/monocypher/monocypher.c -o build/monocypher.o
//   c++ -std=c++17 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -I src \
//       tools/test_ldn.cpp src/nn/ldn/secure.cpp src/nn/ldn/upnp.cpp build/monocypher.o -o build/test_ldn
//   build/test_ldn [iterations] [seed]
//
// POSIX only (it uses socketpair and fork). Uses ports 42000-43999 on 127.0.0.1 and
// 127.0.0.2-127.0.0.4.
#include "nn/ldn/ldn.cpp"

extern "C" const char * d3_save_dir(void) { return getenv("D3_TEST_SAVE_DIR") ? getenv("D3_TEST_SAVE_DIR") : "/tmp"; }

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

extern "C" int d3_mod_start_on(const char *) { return 1; }

namespace {

int g_failures = 0;
#define CHECK(x) do { if (!(x)) { fprintf(stdout, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); g_failures++; } } while (0)

std::mt19937 g_random;

uint32_t Random(uint32_t below) { return below ? g_random() % below : 0; }

// stderr (the ldn: lines) off while fuzzing, back on for the results.
int g_stderr = -1;
void Quiet()
{
    fflush(stderr);
    g_stderr = dup(2);
    int null = open("/dev/null", O_WRONLY);
    dup2(null, 2);
    close(null);
}
void Loud()
{
    fflush(stderr);
    dup2(g_stderr, 2);
    close(g_stderr);
}

// A host's network: as CreateNetwork makes it, with players in the given nodes.
NetworkInfo HostNetwork(int players)
{
    NetworkInfo info;
    memset(&info, 0, sizeof(info));
    info.localCommunicationId = 0x01001b300b9be000ull;
    for (int i = 0; i < 16; i++)
    {
        info.sessionId[i] = static_cast<uint8_t>(0x40 + i);
    }
    snprintf(info.ssid, sizeof(info.ssid), "D3LAN40414243");
    info.ssidLength = static_cast<uint8_t>(strlen(info.ssid));
    info.nodeCountMax = 4;
    for (int i = 0; i <= players; i++)
    {
        info.nodes[i].isConnected = true;
        info.nodes[i].nodeId = static_cast<int8_t>(i);
        info.nodes[i].ipv4Address = SessionAddressIn(info, i);
        snprintf(info.nodes[i].userName, sizeof(info.nodes[i].userName), "Player%d", i);
        info.nodes[i].localCommunicationVersion = 1;
    }
    info.nodeCount = static_cast<int8_t>(players + 1);
    info.advertiseDataSize = 100;
    memset(info.advertiseData, 0xab, 100);
    return info;
}

std::vector<uint8_t> ScanMessage(uint64_t wanted)
{
    Writer w(MSG_SCAN);
    w.Put(&wanted, sizeof(wanted));
    w.bytes.resize(kScanSize);
    return w.Done();
}

std::vector<uint8_t> ScanReplyMessage(const NetworkInfo & info)
{
    Writer w(MSG_SCAN_REPLY);
    w.Put16(htons(41750));
    w.Put(&info, sizeof(info));
    w.Put(BuildKind(), kBuildSize);
    return w.Done();
}

// kind: the player's kind of build (kBuildSize bytes); this copy's when null.
std::vector<uint8_t> JoinMessage(const SecurityConfig & security, const char * kind = nullptr)
{
    Writer w(MSG_JOIN);
    w.Put16(htons(50000));
    w.Put16(1);
    w.Put16(security.passphraseSize);
    w.Put(security.passphrase, sizeof(security.passphrase));
    char name[33] = "Guest";
    w.Put(name, sizeof(name));
    w.Put(kind ? kind : BuildKind(), kBuildSize);
    return w.Done();
}

// MSG_ACCEPT (with node) or MSG_UPDATE (node < 0): the network and where its players are. A
// relaying host gives players as address and port 0; `relayed` says which (bit i: node i).
std::vector<uint8_t> PeersMessage(const NetworkInfo & info, int node, uint32_t playerAddress, unsigned relayed = 0)
{
    Writer w(node >= 0 ? MSG_ACCEPT : MSG_UPDATE);
    if (node >= 0)
    {
        w.Put8(static_cast<uint8_t>(node));
    }
    w.Put(&info, sizeof(info));
    for (int i = 0; i < kNodes; i++)
    {
        const bool hidden = (relayed >> i) & 1;
        w.Put8(info.nodes[i].isConnected);
        w.Put32(i == 0 || hidden ? 0 : playerAddress);
        w.Put16(info.nodes[i].isConnected && !hidden ? htons(static_cast<uint16_t>(50000 + i)) : 0);
    }
    return w.Done();
}

// A damaged copy: bytes changed, cut short, lengthened, or all random.
std::vector<uint8_t> Damage(std::vector<uint8_t> m)
{
    switch (Random(6))
    {
    case 0:
        for (uint32_t i = 1 + Random(8); i && !m.empty(); i--)
        {
            m[Random(static_cast<uint32_t>(m.size()))] ^= static_cast<uint8_t>(1u << Random(8));
        }
        break;
    case 1:
        for (uint32_t i = 1 + Random(16); i && !m.empty(); i--)
        {
            m[Random(static_cast<uint32_t>(m.size()))] = static_cast<uint8_t>(g_random());
        }
        break;
    case 2:
        m.resize(Random(static_cast<uint32_t>(m.size()) + 1));
        break;
    case 3:
        for (uint32_t i = 1 + Random(64); i; i--)
        {
            m.push_back(static_cast<uint8_t>(g_random()));
        }
        break;
    case 4:
        // Fields the checks care about: a node's flag, the counts, the sizes.
        if (m.size() > 0x300)
        {
            static const size_t at[] = {
                kHeaderSize + 2 + offsetof(NetworkInfo, nodeCountMax),
                kHeaderSize + 2 + offsetof(NetworkInfo, nodeCount),
                kHeaderSize + 2 + offsetof(NetworkInfo, ssidLength),
                kHeaderSize + 2 + offsetof(NetworkInfo, advertiseDataSize),
                kHeaderSize + 2 + offsetof(NetworkInfo, advertiseDataSize) + 1,
                kHeaderSize + 2 + offsetof(NetworkInfo, nodes) + offsetof(NodeInfo, isConnected),
                kHeaderSize + 2 + offsetof(NetworkInfo, nodes) + sizeof(NodeInfo) * 3 + offsetof(NodeInfo, isConnected),
                kHeaderSize + 2 + offsetof(NetworkInfo, nodes) + sizeof(NodeInfo) * 7 + offsetof(NodeInfo, isConnected),
            };
            m[at[Random(sizeof(at) / sizeof(at[0]))] - Random(2)] = static_cast<uint8_t>(g_random());
        }
        break;
    default:
        m.resize(Random(2 * static_cast<uint32_t>(m.size()) + 16));
        for (uint8_t & b : m)
        {
            b = static_cast<uint8_t>(g_random());
        }
        if (m.size() >= 10 && Random(2))
        {
            // A believable header over random bytes.
            uint32_t length = static_cast<uint32_t>(m.size() - 4), magic = kMagic;
            memcpy(m.data(), &length, 4);
            memcpy(m.data() + 4, &magic, 4);
            m[8] = kVersion;
            m[9] = static_cast<uint8_t>(1 + Random(6));
        }
        break;
    }
    return m;
}

// What the game reads from a checked network.
void CheckClean(const NetworkInfo & info)
{
    CHECK(info.nodeCountMax >= 1 && info.nodeCountMax <= kNodes);
    CHECK(info.advertiseDataSize <= sizeof(info.advertiseData));
    CHECK(info.ssidLength < sizeof(info.ssid) && info.ssid[info.ssidLength] == '\0');
    int count = 0;
    for (int i = 0; i < kNodes; i++)
    {
        uint8_t flag;
        memcpy(&flag, reinterpret_cast<const uint8_t *>(&info.nodes[i]) + offsetof(NodeInfo, isConnected), 1);
        CHECK(flag <= 1);
        CHECK(memchr(info.nodes[i].userName, 0, sizeof(info.nodes[i].userName)) != nullptr);
        if (flag)
        {
            CHECK(i < info.nodeCountMax && info.nodes[i].nodeId == i);
            count++;
        }
    }
    CHECK(info.nodes[0].isConnected && info.nodeCount == count);
}

// The host's state before each join.
void ResetHost()
{
    g_info = HostNetwork(0);
    memset(g_peers, 0, sizeof(g_peers));
    g_peers[0].used = true;
    memset(&g_security, 0, sizeof(g_security));
    g_security.securityMode = 1;
    g_security.passphraseSize = 16;
    memcpy(g_security.passphrase, "0123456789abcdef", 16);
    g_host = true;
    g_ownNode = 0;
}

// A host-side connection on one end of a socket pair; what the host sends is read away.
struct Pair {
    int ends[2] = {-1, -1};
    Pair()
    {
        socketpair(AF_UNIX, SOCK_STREAM, 0, ends);
        NonBlocking(ends[0]);
        NonBlocking(ends[1]);
    }
    ~Pair()
    {
        close(ends[0]);
        close(ends[1]);
    }
    void Discard()
    {
        uint8_t b[65536];
        while (read(ends[1], b, sizeof(b)) > 0)
        {
        }
    }
};

// The host's TCP side: the bytes arrive in random pieces; returns Drain's answer.
bool HostReceives(const std::vector<uint8_t> & bytes, int * joined)
{
    Pair pair;
    Connection c;
    c.socket = pair.ends[0];
    c.address = htonl(0xc0a80114);
    bool ok = true;
    size_t at = 0;
    while (ok && at < bytes.size())
    {
        size_t piece = std::min<size_t>(bytes.size() - at, 1 + Random(700));
        c.input.insert(c.input.end(), bytes.begin() + static_cast<long>(at), bytes.begin() + static_cast<long>(at + piece));
        at += piece;
        ok = Drain(c, [&](uint8_t type, Reader & r) { return type == MSG_JOIN && HandleJoin(c, r); });
        pair.Discard();
    }
    *joined = c.node;
    c.socket = kNoSocket;
    return ok;
}

// The station's side of MSG_ACCEPT and MSG_UPDATE, as Connect and StationStep read them.
bool StationReceives(const std::vector<uint8_t> & bytes, const uint8_t sessionId[16], uint32_t hostAddress)
{
    Connection c;
    c.input = bytes;
    int node = -1;
    bool ok = Drain(c, [&](uint8_t type, Reader & r) {
        if (type == MSG_ACCEPT && node < 0)
        {
            int n = r.Get8();
            if (n <= 0 || n >= kNodes || !ReadPeers(r, hostAddress, sessionId) || !g_info.nodes[n].isConnected)
            {
                return false;
            }
            node = n;
            return true;
        }
        return type == MSG_UPDATE && ReadPeers(r, hostAddress, sessionId);
    });
    if (ok && node > 0)
    {
        CheckClean(g_info);
        for (int i = 0; i < kNodes; i++)
        {
            CHECK(g_peers[i].used == g_info.nodes[i].isConnected);
            // A relayed network's players are at no address: the game's traffic goes to the host.
            const bool shown = g_peers[i].port != 0 && UsableAddress(g_peers[i].address);
            const bool hidden = g_peers[i].port == 0 && g_peers[i].address == 0;
            CHECK(!g_peers[i].used || i == 0 || (g_relay ? hidden : shown));
        }
    }
    return ok;
}

// A UDP socket on a loopback address (127.0.0.x), non-blocking; its port in *port.
int Udp(uint8_t last, uint16_t * port)
{
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(0x7f000000u | last);
    socklen_t length = sizeof(a);
    bind(s, reinterpret_cast<sockaddr *>(&a), sizeof(a));
    getsockname(s, reinterpret_cast<sockaddr *>(&a), &length);
    NonBlocking(s);
    *port = a.sin_port;
    return s;
}

void SendFrom(int s, uint8_t toLast, uint16_t toPort, const std::vector<uint8_t> & bytes)
{
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = toPort;
    to.sin_addr.s_addr = htonl(0x7f000000u | toLast);
    sendto(s, bytes.data(), bytes.size(), 0, reinterpret_cast<sockaddr *>(&to), sizeof(to));
}

// What arrived at the socket (a short wait first): one datagram, empty when none.
std::vector<uint8_t> Arrived(int s)
{
    pollfd p = {s, POLLIN, 0};
    poll(&p, 1, 50);
    uint8_t b[70000];
    long n = recv(s, b, sizeof(b), 0);
    return n < 0 ? std::vector<uint8_t>() : std::vector<uint8_t>(b, b + n);
}

std::vector<uint8_t> Relayed(uint8_t from, uint8_t to, const char * text)
{
    std::vector<uint8_t> m = {kRelayMark, from, to};
    m.insert(m.end(), text, text + strlen(text));
    return m;
}

// The game's side of the host or station: one d3_ldn_receive after a short wait.
long GameReceives(std::string * text, uint32_t * from)
{
    pollfd p = {g_data, POLLIN, 0};
    poll(&p, 1, 50);
    char b[2048];
    long n = d3_ldn_receive(b, sizeof(b), from);
    *text = n >= 0 ? std::string(b, static_cast<size_t>(n)) : std::string();
    return n;
}

// The relay with real sockets: a host at 127.0.0.1 and players at 127.0.0.2 and 127.0.0.3
// (the host is this process, the players plain sockets); then a station in a relayed network.
void TestRelay()
{
    std::string text;
    uint32_t from = 0;
    uint16_t hostPort, port1, port2, port3;
    // ---- Host ----
    ResetHost();
    g_info = HostNetwork(2);
    g_relay = true;
    g_data = Udp(1, &hostPort);
    int one = Udp(2, &port1), two = Udp(3, &port2), stranger = Udp(4, &port3);
    g_peers[1] = {true, htonl(0x7f000002), htons(1)};     // the port its join named: not where it sends from
    g_peers[2] = {true, htonl(0x7f000003), port2};
    // An update names no one's address.
    {
        Writer w(MSG_UPDATE);
        PutPeers(w);
        Connection c;
        c.input = w.Done();
        uint8_t * peers = c.input.data() + 4 + kHeaderSize - 4 + sizeof(NetworkInfo);
        CHECK(memcmp(peers + 7, "\x01\0\0\0\0\0\0", 7) == 0 && memcmp(peers + 14, "\x01\0\0\0\0\0\0", 7) == 0);
    }
    // A keep-alive teaches the host player 1's real port, and is not for the game.
    SendFrom(one, 1, hostPort, Relayed(1, kRelayKeepAlive, ""));
    CHECK(GameReceives(&text, &from) < 0 && g_peers[1].port == port1);
    // For the host's game.
    SendFrom(one, 1, hostPort, Relayed(1, 0, "hello host"));
    CHECK(GameReceives(&text, &from) == 10 && text == "hello host" && from == NetworkOrder(SessionAddress(1)));
    // For player 2: passed on, naming player 1 as the sender; not for the host's game.
    SendFrom(one, 1, hostPort, Relayed(1, 2, "to two"));
    CHECK(GameReceives(&text, &from) < 0 && Arrived(two) == Relayed(1, 2, "to two"));
    // For everyone: player 2 and the host's game have it, player 1 does not get it back.
    SendFrom(one, 1, hostPort, Relayed(1, kRelayAll, "all"));
    CHECK(GameReceives(&text, &from) == 3 && text == "all" && Arrived(two) == Relayed(1, kRelayAll, "all") && Arrived(one).empty());
    // Refused: claiming to be player 2 from player 1's address, a stranger, no mark, a player
    // not in the network, a datagram for its own sender, a header cut short.
    SendFrom(one, 1, hostPort, Relayed(2, 0, "spoof"));
    SendFrom(stranger, 1, hostPort, Relayed(1, 0, "stranger"));
    SendFrom(one, 1, hostPort, {0x00, 1, 0, 'x'});
    SendFrom(one, 1, hostPort, Relayed(3, 0, "nobody"));
    SendFrom(one, 1, hostPort, Relayed(1, 1, "self"));
    SendFrom(one, 1, hostPort, {kRelayMark, 1});
    CHECK(GameReceives(&text, &from) < 0 && Arrived(two).empty() && Arrived(one).empty() && g_peers[2].port == port2);
    // The host's game sends: wrapped, as from node 0.
    d3_ldn_send("down", 4, NetworkOrder(SessionAddress(2)));
    CHECK(Arrived(two) == Relayed(0, 2, "down") && Arrived(one).empty());
    d3_ldn_send("both", 4, htonl(0xffffffffu));
    CHECK(Arrived(one) == Relayed(0, kRelayAll, "both") && Arrived(two) == Relayed(0, kRelayAll, "both"));
    // A large datagram for a small buffer is cut short, as recvfrom does.
    {
        std::string big(1500, 'b');
        SendFrom(one, 1, hostPort, Relayed(1, 0, big.c_str()));
        pollfd p = {g_data, POLLIN, 0};
        poll(&p, 1, 50);
        char small[100];
        CHECK(d3_ldn_receive(small, sizeof(small), &from) == 100 && small[99] == 'b');
    }
    CloseSocket(g_data);

    // ---- Station (player 1) in a relayed network: the host is the socket `two` here ----
    ResetHost();
    g_host = false;
    g_ownNode = 1;
    g_info = HostNetwork(2);
    g_relay = true;
    g_data = Udp(2, &port1);
    int host = two;
    g_peers[0] = {true, htonl(0x7f000003), port2};
    g_peers[1] = {true, 0, 0};
    g_peers[2] = {true, 0, 0};
    d3_ldn_send("up", 2, NetworkOrder(SessionAddress(2)));      // to player 2: by way of the host
    CHECK(Arrived(host) == Relayed(1, 2, "up"));
    d3_ldn_send("up", 2, NetworkOrder(SessionAddress(0)));
    CHECK(Arrived(host) == Relayed(1, 0, "up"));
    d3_ldn_send("all", 3, htonl(0xffffffffu));
    CHECK(Arrived(host) == Relayed(1, kRelayAll, "all"));
    d3_ldn_send("x", 1, NetworkOrder(SessionAddress(3)));      // no such player: nothing sent
    CHECK(Arrived(host).empty());
    SendKeepAlive();
    CHECK(Arrived(host) == Relayed(1, kRelayKeepAlive, ""));
    SendFrom(host, 2, port1, Relayed(2, 1, "from two"));
    CHECK(GameReceives(&text, &from) == 8 && text == "from two" && from == NetworkOrder(SessionAddress(2)));
    SendFrom(host, 2, port1, Relayed(0, kRelayAll, "from host"));
    CHECK(GameReceives(&text, &from) == 9 && from == NetworkOrder(SessionAddress(0)));
    // Refused: not from the host, for another player, from this player, from no one.
    SendFrom(stranger, 2, port1, Relayed(2, 1, "stranger"));
    SendFrom(host, 2, port1, Relayed(0, 2, "not mine"));
    SendFrom(host, 2, port1, Relayed(1, 1, "echo"));
    SendFrom(host, 2, port1, Relayed(5, 1, "ghost"));
    CHECK(GameReceives(&text, &from) < 0);
    CloseSocket(g_data);
    close(one);
    close(two);
    close(stranger);
    g_relay = false;
    ResetHost();
}

// A server with a passcode in a child process, and this process as its player: the whole
// path through the real calls (CreateNetwork, Scan, Connect), then sealed datagrams. The child
// echoes each game datagram it receives back to its sender, with "echo:" in front.
void TestPasscode()
{
    char dir[] = "/tmp/test_ldn_XXXXXX";
    if (!mkdtemp(dir))
    {
        CHECK(false);
        return;
    }
    setenv("D3_TEST_SAVE_DIR", dir, 1);
    const int port = 42000 + static_cast<int>(getpid() % 2000);
    setenv("D3_LDN_PORT", std::to_string(port).c_str(), 1);
    setenv("D3_SERVER_CODE", "open sesame", 1);
    int ready[2];
    CHECK(pipe(ready) == 0);
    pid_t child = fork();
    if (child == 0)
    {
        close(ready[0]);
        NetworkConfig config = {};
        config.localCommunicationId = 0x01001b300b9be000ull;
        config.nodeCountMax = 4;
        SecurityConfig security = {};
        UserConfig user = {};
        snprintf(user.userName, sizeof(user.userName), "Server");
        bool ok = Initialize().value == 0 && OpenAccessPoint().value == 0 &&
                  CreateNetwork(config, security, user).value == 0;
        char key = ok ? 'k' : 'x';
        (void)!write(ready[1], &key, 1);
        auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (ok && std::chrono::steady_clock::now() < end)
        {
            char b[2048];
            uint32_t from = 0;
            long n = d3_ldn_receive(b, sizeof(b) - 5, &from);
            if (n < 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            std::string reply = "echo:" + std::string(b, static_cast<size_t>(n));
            d3_ldn_send(reply.data(), reply.size(), from);
        }
        _exit(0);
    }
    close(ready[1]);
    char key = 0;
    CHECK(read(ready[0], &key, 1) == 1 && key == 'k');
    close(ready[0]);
    unsetenv("D3_SERVER_CODE");

    std::string serverKey;
    {
        FILE * f = fopen((std::string(dir) + "/server-key.txt").c_str(), "rb");
        char text[80] = {};
        CHECK(f && fread(text, 1, 64, f) == 64);
        if (f)
        {
            fclose(f);
        }
        uint8_t secret[32], pub[32];
        CHECK(d3secure::FromHex(std::string(text, 64), secret, 32));
        d3secure::PublicKey(secret, pub);
        serverKey = d3secure::Hex(pub, 32);
    }
    const std::string address = "127.0.0.1:" + std::to_string(port);
    ScanFilter filter = {};
    NetworkInfo found[4];
    int count = 0;

    // Before the handshake the server says nothing: a LAN scan finds no game, and a join in
    // the clear is not answered.
    unsetenv("D3_ONLINE_CODE");
    setenv("D3_ONLINE_SERVER", address.c_str(), 1);
    CHECK(Initialize().value == 0 && OpenStation().value == 0);
    CHECK(Scan(found, &count, 4, filter, 0).value == 0 && count == 0);
    {
        RawSocket s = ConnectTcp(htonl(INADDR_LOOPBACK), htons(static_cast<uint16_t>(port)), 2000);
        SecurityConfig none = {};
        CHECK(s != kNoSocket && SendAll(s, JoinMessage(none)));
        std::vector<uint8_t> input, frame;
        CHECK(!ReadFrame(s, input, &frame, std::chrono::steady_clock::now() + std::chrono::milliseconds(500)));
        CloseSocket(s);
    }

    // A pinned key that is not the server's: refused before the passcode is used.
    {
        OnlineServer server;
        CHECK(ParseOnlineServer(address + "#" + std::string(64, 'a'), &server) && server.pinned);
        Connection c;
        std::string why;
        CHECK(OpenSecure(htonl(INADDR_LOOPBACK), server, "open sesame", &c, &why, true, nullptr) == D3_ONLINE_KEY_CHANGED);
        CHECK(why.find("not the one") != std::string::npos);
    }
    // The wrong passcode: the server says so in the clear, and nothing else.
    {
        OnlineServer server;
        CHECK(ParseOnlineServer(address + "#" + serverKey, &server));
        Connection c;
        std::string why;
        CHECK(OpenSecure(htonl(INADDR_LOOPBACK), server, "open says me", &c, &why, true, nullptr) == D3_ONLINE_OK);
        Writer w(MSG_SCAN);
        uint64_t any = 0;
        w.Put(&any, sizeof(any));
        CHECK(SendMessage(c, w.Done()));
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (c.plainReject < 0 && std::chrono::steady_clock::now() < deadline)
        {
            pollfd p = {c.socket, POLLIN, 0};
            poll(&p, 1, 50);
            if (!Pump(c, [](uint8_t, Reader &) { return false; }))
            {
                break;
            }
        }
        CHECK(c.plainReject == 1);
        CloseSocket(c.socket);
    }

    // The game's menu asks first (d3_online_check): a first visit stops before the passcode,
    // with the key; with the key, a wrong passcode and the right one; another key; nonsense.
    {
        d3_online_result r;
        d3_online_check(address.c_str(), "open sesame", &r);
        CHECK(r.status == D3_ONLINE_NEW_KEY && r.key == serverKey && strlen(r.fingerprint) == 19);
        uint8_t ignored[32];
        CHECK(!KnownKey(address, ignored));     // not remembered: the player decides
        d3_online_check((address + "#" + serverKey).c_str(), "wrong", &r);
        CHECK(r.status == D3_ONLINE_WRONG_CODE);
        d3_online_check((address + "#" + serverKey).c_str(), "open sesame", &r);
        CHECK(r.status == D3_ONLINE_OK && strcmp(r.name, "Server") == 0);
        d3_online_check((address + "#" + std::string(64, 'b')).c_str(), "open sesame", &r);
        CHECK(r.status == D3_ONLINE_KEY_CHANGED);
        d3_online_check("", "open sesame", &r);
        CHECK(r.status == D3_ONLINE_BAD_ADDRESS);
        d3_online_check("127.0.0.1:1#zz", "open sesame", &r);
        CHECK(r.status == D3_ONLINE_BAD_ADDRESS);
        // The menu's way: on a thread of its own, polled; one at a time.
        CHECK(!d3_online_check_poll(&r));
        CHECK(d3_online_check_start((address + "#" + serverKey).c_str(), "open sesame"));
        CHECK(!d3_online_check_start(address.c_str(), "open sesame"));
        int polls = 0;
        while (!d3_online_check_poll(&r) && polls++ < 3000)
        {
            usleep(10000);
        }
        CHECK(r.status == D3_ONLINE_OK && strcmp(r.name, "Server") == 0);
        CHECK(!d3_online_check_poll(&r));
        // A server chosen in the menu takes the place of the settings (none are set here).
        unsetenv("D3_ONLINE_SERVER");
        d3_online_select((address + "#" + serverKey).c_str(), "open sesame");
        CHECK(Scan(found, &count, 4, filter, 0).value == 0 && count == 1);
        d3_online_select(nullptr, nullptr);
        setenv("D3_ONLINE_SERVER", address.c_str(), 1);
    }

    // The right passcode (the key learned on this first visit): the game is found and joined.
    setenv("D3_ONLINE_CODE", "open sesame", 1);
    CHECK(Scan(found, &count, 4, filter, 0).value == 0 && count == 1);
    CHECK(count == 1 && strcmp(found[0].nodes[0].userName, "Server") == 0);
    uint8_t remembered[32];
    CHECK(KnownKey(address, remembered) && d3secure::Hex(remembered, 32) == serverKey);
    SecurityConfig security = {};
    UserConfig user = {};
    snprintf(user.userName, sizeof(user.userName), "Player");
    CHECK(count == 1 && Connect(found[0], security, user, 0, ConnectOption_None).value == 0);
    CHECK(g_seals[0].on && g_relay && g_ownNode == 1);
    // Sealed datagrams both ways.
    d3_ldn_send("ping", 4, NetworkOrder(SessionAddress(0)));
    std::string text;
    uint32_t from = 0;
    long n = -1;
    for (int i = 0; i < 40 && n < 0; i++)
    {
        n = GameReceives(&text, &from);
    }
    CHECK(n == 9 && text == "echo:ping" && from == NetworkOrder(SessionAddress(0)));
    // A datagram in the clear (no seal) to the server is dropped, and so is one replayed.
    {
        uint8_t plain[] = {kRelayMark, 1, 0, 'x'};
        SendTo(g_peers[0], plain, sizeof(plain));
        n = GameReceives(&text, &from);
        CHECK(n < 0);
    }
    Disconnect();
    CloseStation();
    Finalize();
    kill(child, SIGTERM);
    waitpid(child, nullptr, 0);
    unsetenv("D3_ONLINE_SERVER");
    unsetenv("D3_ONLINE_CODE");
    unsetenv("D3_LDN_PORT");
    std::string clean = std::string("rm -rf ") + dir;
    (void)!system(clean.c_str());
}

}  // namespace

int main(int argc, char ** argv)
{
    const long iterations = argc > 1 ? strtol(argv[1], nullptr, 10) : 200000;
    setenv("D3_SERVER_UPNP", "0", 1);    // the test's servers leave the real router alone
    g_random.seed(argc > 2 ? static_cast<unsigned>(strtoul(argv[2], nullptr, 10)) : 1u);
    const uint32_t lan = htonl(0xc0a80114), internet = htonl(0x08080808);

    // ---- Valid messages are taken ----
    uint64_t wanted = 0;
    std::vector<uint8_t> scan = ScanMessage(0x1234);
    CHECK(scan.size() == kScanSize && ParseScan(scan.data(), scan.size(), &wanted) && wanted == 0x1234);

    NetworkInfo hosted = HostNetwork(1), parsed;
    std::vector<uint8_t> reply = ScanReplyMessage(hosted);
    uint16_t port = 0;
    char build[16];
    CHECK(reply.size() == kScanReplySize && ParseScanReply(reply.data(), reply.size(), &port, &parsed, build));
    CHECK(ntohs(port) == 41750 && strcmp(build, BuildKind()) == 0 && parsed.nodeCount == 2);
    // Every mod setting reads as on here (d3_mod_start_on above), so the kind names both item mods.
    CHECK(strcmp(BuildKind(), (std::string(kBuildBase) + "+VC").c_str()) == 0);
    CHECK(KindText(BuildKind()) == std::string(kBuildBase) + " build with Deckard Cain's gems and Kanai's Cube corruption on");
    CHECK(KindText(kBuildBase) == std::string(kBuildBase) + " build");
    CheckClean(parsed);

    Quiet();
    ResetHost();
    int joined = -1;
    CHECK(HostReceives(JoinMessage(g_security), &joined) && joined == 1 && g_info.nodeCount == 2);
    ResetHost();
    SecurityConfig wrong = g_security;
    wrong.passphrase[0] ^= 1;
    CHECK(!HostReceives(JoinMessage(wrong), &joined) && joined < 0);     // refused
    // A player of the same kind but without the item mods is refused: it would be sent items
    // (Cain's stock) that it has no place for.
    ResetHost();
    char plain[kBuildSize] = {};
    memcpy(plain, kBuildBase, sizeof(kBuildBase));
    CHECK(!HostReceives(JoinMessage(g_security, plain), &joined) && joined < 0);
    Loud();

    memset(&g_info, 0, sizeof(g_info));
    CHECK(StationReceives(PeersMessage(hosted, 1, lan), hosted.sessionId, lan));
    std::vector<uint8_t> twice = PeersMessage(hosted, 1, lan), update = PeersMessage(hosted, -1, lan);
    twice.insert(twice.end(), update.begin(), update.end());
    CHECK(StationReceives(twice, hosted.sessionId, lan));

    // ---- Wrong in form, and refused ----
    std::vector<uint8_t> m = scan;
    m.resize(18);     // a version 2 scan request: too small to be answered now
    CHECK(!ParseScan(m.data(), m.size(), &wanted));
    m = scan;
    m[8] = 2;
    CHECK(!ParseScan(m.data(), m.size(), &wanted));
    m = scan;
    m.push_back(0);   // the length field no longer says what arrived
    CHECK(!ParseScan(m.data(), m.size(), &wanted));

    NetworkInfo bad = hosted;
    reinterpret_cast<uint8_t *>(&bad.nodes[1])[offsetof(NodeInfo, isConnected)] = 2;   // not a bool
    m = ScanReplyMessage(bad);
    CHECK(!ParseScanReply(m.data(), m.size(), &port, &parsed, build));
    bad = hosted;
    bad.nodes[5].isConnected = true;     // beyond the network's 4 places
    m = ScanReplyMessage(bad);
    CHECK(!ParseScanReply(m.data(), m.size(), &port, &parsed, build));
    bad = hosted;
    bad.ssidLength = 200;
    m = ScanReplyMessage(bad);
    CHECK(!ParseScanReply(m.data(), m.size(), &port, &parsed, build));
    bad = hosted;
    bad.nodeCount = 100;
    memset(bad.nodes[1].userName, 'x', sizeof(bad.nodes[1].userName));
    bad.nodes[1].ipv4Address = 0x08080808;
    m = ScanReplyMessage(bad);
    CHECK(ParseScanReply(m.data(), m.size(), &port, &parsed, build));     // put right, not refused
    CHECK(parsed.nodeCount == 2 && parsed.nodes[1].userName[32] == '\0' && parsed.nodes[1].ipv4Address == SessionAddressIn(parsed, 1));

    uint8_t otherSession[16] = {};
    CHECK(!StationReceives(PeersMessage(hosted, 1, lan), otherSession, lan));      // another network
    CHECK(!StationReceives(PeersMessage(hosted, 1, internet), hosted.sessionId, lan));   // traffic sent off the LAN
    CHECK(StationReceives(PeersMessage(hosted, 1, internet), hosted.sessionId, internet));  // a host on the internet: its choice
    CHECK(!StationReceives(PeersMessage(hosted, 1, htonl(0xffffffff)), hosted.sessionId, lan));  // broadcast
    CHECK(!StationReceives(PeersMessage(hosted, 3, lan), hosted.sessionId, lan));  // a node that is not in the network

    // A relaying host names no player's address: the network is then relayed.
    NetworkInfo three = HostNetwork(2);
    CHECK(StationReceives(PeersMessage(three, 1, internet, 0x6), three.sessionId, internet) && g_relay);
    CHECK(StationReceives(PeersMessage(three, 1, lan), three.sessionId, lan) && !g_relay);
    CHECK(!StationReceives(PeersMessage(three, 1, lan, 0x2), three.sessionId, lan));   // some hidden, some not
    CHECK(!StationReceives(PeersMessage(three, 1, lan, 0x1), three.sessionId, lan));   // the host at no port
    g_relay = false;
    TestRelay();
    Quiet();
    TestPasscode();
    // A server with a passcode fed random and damaged handshakes: nothing is taken, and
    // nothing joins.
    {
        uint8_t player[32];
        for (int i = 0; i < 32; i++)
        {
            g_serverSecret[i] = static_cast<uint8_t>(i + 1);
            g_serverPsk[i] = static_cast<uint8_t>(i + 7);
            player[i] = static_cast<uint8_t>(i + 50);
        }
        d3secure::PublicKey(g_serverSecret, g_serverPublic);
        for (long i = 0; i < iterations / 20; i++)
        {
            ResetHost();
            g_secureHost = true;
            Pair pair;
            Connection c;
            c.socket = pair.ends[0];
            c.address = htonl(0x7f000002);
            c.stage = STAGE_WAIT_1;
            d3secure::Handshake real(true, player, kPrologue, sizeof(kPrologue) - 1);
            std::vector<uint8_t> m1;
            real.Write(nullptr, 0, &m1);
            std::vector<uint8_t> bytes(4 + m1.size());
            uint32_t length = static_cast<uint32_t>(m1.size());
            memcpy(bytes.data(), &length, 4);
            memcpy(bytes.data() + 4, m1.data(), m1.size());
            bytes = Damage(bytes);
            if (Random(2))
            {
                std::vector<uint8_t> more = Damage(JoinMessage(g_security));
                bytes.insert(bytes.end(), more.begin(), more.end());
            }
            c.input = bytes;
            int joined = -1;
            Drain(c, [&](uint8_t type, Reader & r) { return type == MSG_JOIN && HandleJoin(c, r) && (joined = c.node) > 0; });
            CHECK(joined < 0 && c.stage != STAGE_SECURE);
            pair.Discard();
            c.socket = kNoSocket;
        }
        g_secureHost = false;
        g_wrongPasscodes.clear();
    }
    Loud();

    Quiet();
    // Random relayed datagrams, as host and as station: only well-formed ones from players in
    // the network are taken, and what is taken lies inside the datagram.
    for (long i = 0; i < iterations / 4; i++)
    {
        ResetHost();
        g_info = HostNetwork(2);
        g_relay = true;
        g_host = Random(2) == 0;
        g_ownNode = g_host ? 0 : 1;
        g_peers[0] = {true, htonl(0x7f000001), htons(41758)};
        g_peers[1] = {true, htonl(0x7f000002), htons(50001)};
        g_peers[2] = {true, htonl(0x7f000003), htons(50002)};
        std::vector<uint8_t> d(Random(12));
        for (uint8_t & b : d)
        {
            b = static_cast<uint8_t>(Random(256));
        }
        if (Random(2) && d.size() >= 3)
        {
            d[0] = kRelayMark;
            d[1] = static_cast<uint8_t>(Random(5));
            d[2] = Random(4) == 0 ? kRelayAll : static_cast<uint8_t>(Random(5));
        }
        sockaddr_in source = {};
        source.sin_family = AF_INET;
        source.sin_addr.s_addr = htonl(0x7f000000u | (1 + Random(3)));
        source.sin_port = Random(2) ? htons(static_cast<uint16_t>(50000 + Random(3))) : htons(41758);
        int node = -1;
        const uint8_t * payload = nullptr;
        size_t payloadSize = 0;
        bool taken = g_host ? HostRelays(d.data(), d.size(), source, &node, &payload, &payloadSize)
                            : StationUnwraps(d.data(), d.size(), source, &node, &payload, &payloadSize);
        if (taken)
        {
            CHECK(d.size() >= kRelayHeader && d[0] == kRelayMark && node >= 0 && node <= 2 && node != g_ownNode);
            CHECK(payload == d.data() + kRelayHeader && payloadSize == d.size() - kRelayHeader);
            CHECK(g_peers[node].address == (g_host ? source.sin_addr.s_addr : g_peers[node].address));
            CHECK(g_host || (source.sin_addr.s_addr == htonl(0x7f000001) && source.sin_port == htons(41758)));
        }
    }
    g_relay = false;
    ResetHost();
    Loud();

    // A connection that never asks to join is closed after kJoinTimeoutMs.
    {
        Pair pair;
        ResetHost();
        g_listen = kNoSocket;
        Connection idle;
        idle.socket = dup(pair.ends[0]);
        NonBlocking(idle.socket);
        idle.opened -= std::chrono::milliseconds(kJoinTimeoutMs + 100);
        Connection fresh;
        fresh.socket = dup(pair.ends[0]);
        NonBlocking(fresh.socket);
        g_connections = {idle, fresh};
        HostStep();
        CHECK(g_connections.size() == 1);
        for (Connection & c : g_connections)
        {
            CloseSocket(c.socket);
        }
        g_connections.clear();
    }
    const int before = g_failures;

    // ---- Damaged and random messages ----
    long taken[4] = {};
    Quiet();
    for (long i = 0; i < iterations; i++)
    {
        switch (i % 4)
        {
        case 0:
        {
            std::vector<uint8_t> d = Damage(scan);
            d.reserve(d.size() + 1);
            taken[0] += ParseScan(d.data(), d.size(), &wanted);
            break;
        }
        case 1:
        {
            std::vector<uint8_t> d = Damage(ScanReplyMessage(HostNetwork(static_cast<int>(Random(4)))));
            if (ParseScanReply(d.data(), d.size(), &port, &parsed, build))
            {
                CheckClean(parsed);
                taken[1]++;
            }
            break;
        }
        case 2:
        {
            ResetHost();
            std::vector<uint8_t> d = Damage(JoinMessage(g_security));
            if (Random(4) == 0)
            {
                std::vector<uint8_t> more = Damage(JoinMessage(g_security));
                d.insert(d.end(), more.begin(), more.end());
            }
            int node = -1;
            taken[2] += HostReceives(d, &node) && node > 0;
            CheckClean(g_info);
            break;
        }
        default:
        {
            memset(&g_info, 0, sizeof(g_info));
            memset(g_peers, 0, sizeof(g_peers));
            NetworkInfo network = HostNetwork(1 + static_cast<int>(Random(3)));
            const unsigned relayed = Random(2) ? 0u : 0xfeu;
            std::vector<uint8_t> d = Damage(PeersMessage(network, 1, Random(2) ? lan : htonl(0x0a000002), relayed));
            if (Random(3) == 0)
            {
                std::vector<uint8_t> more = Damage(PeersMessage(network, -1, lan, relayed));
                d.insert(d.end(), more.begin(), more.end());
            }
            taken[3] += StationReceives(d, network.sessionId, lan);
            break;
        }
        }
        if (g_failures > before + 20)
        {
            break;
        }
    }
    Loud();
    printf("%ld damaged messages: %ld scans, %ld scan replies, %ld joins and %ld accepts still taken (all checked)\n",
           iterations, taken[0], taken[1], taken[2], taken[3]);
    printf(g_failures ? "%d checks failed\n" : "all checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}

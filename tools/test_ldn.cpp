// Feeds LAN play's finding and joining messages (src/nn/ldn/ldn.cpp) to their checks, with
// no game: valid messages first, then random, cut short, lengthened and damaged ones. Run
// it with the address and undefined-behaviour sanitizers, which stop at the first bad read:
//
//   c++ -std=c++17 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -I src \
//       tools/test_ldn.cpp -o build/test_ldn
//   build/test_ldn [iterations] [seed]
//
// POSIX only (it uses socketpair for the host's side).
#include "nn/ldn/ldn.cpp"

#include <fcntl.h>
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

// MSG_ACCEPT (with node) or MSG_UPDATE (node < 0): the network and where its players are.
std::vector<uint8_t> PeersMessage(const NetworkInfo & info, int node, uint32_t playerAddress)
{
    Writer w(node >= 0 ? MSG_ACCEPT : MSG_UPDATE);
    if (node >= 0)
    {
        w.Put8(static_cast<uint8_t>(node));
    }
    w.Put(&info, sizeof(info));
    for (int i = 0; i < kNodes; i++)
    {
        w.Put8(info.nodes[i].isConnected);
        w.Put32(i == 0 ? 0 : playerAddress);
        w.Put16(info.nodes[i].isConnected ? htons(static_cast<uint16_t>(50000 + i)) : 0);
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
            CHECK(!g_peers[i].used || i == 0 || (g_peers[i].port != 0 && UsableAddress(g_peers[i].address)));
        }
    }
    return ok;
}

}  // namespace

int main(int argc, char ** argv)
{
    const long iterations = argc > 1 ? strtol(argv[1], nullptr, 10) : 200000;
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
            std::vector<uint8_t> d = Damage(PeersMessage(network, 1, Random(2) ? lan : htonl(0x0a000002)));
            if (Random(3) == 0)
            {
                std::vector<uint8_t> more = Damage(PeersMessage(network, -1, lan));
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

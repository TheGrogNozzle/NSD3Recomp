// Checks online play's cryptography (src/nn/ldn/secure.cpp): a handshake between two sides,
// a wrong passcode, a wrong server key, damaged messages, datagram counters; and, with
// "vectors", prints the handshake's messages and keys for fixed inputs, so that
// tools/test_secure.py can compare them with an independent implementation (Python's
// cryptography package):
//
//   cc -O2 -c src/nn/ldn/monocypher/monocypher.c -o build/monocypher.o
//   c++ -std=c++17 -g -O1 -fsanitize=address,undefined -I src tools/test_secure.cpp \
//       src/nn/ldn/secure.cpp build/monocypher.o -o build/test_secure
//   build/test_secure && build/test_secure vectors | python3 tools/test_secure.py
#include "nn/ldn/secure.h"

#include <stdio.h>
#include <string.h>

using namespace d3secure;

namespace {

int g_failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); g_failures++; } } while (0)

const char kPrologue[] = "test prologue";

void Fill(uint8_t * out, size_t size, uint8_t start)
{
    for (size_t i = 0; i < size; i++)
    {
        out[i] = static_cast<uint8_t>(start + i);
    }
}

struct Pair {
    uint8_t playerKey[32], serverKey[32];
    Handshake player, server;
    Pair() : player(true, Key(playerKey, 0x10), kPrologue, sizeof(kPrologue) - 1),
             server(false, Key(serverKey, 0x40), kPrologue, sizeof(kPrologue) - 1) {}
    static const uint8_t * Key(uint8_t * k, uint8_t start)
    {
        Fill(k, 32, start);
        return k;
    }
};

// Runs a handshake; the passcodes' keys may differ. True when both sides finished.
bool Run(Pair & p, const uint8_t playerPsk[32], const uint8_t serverPsk[32], std::vector<uint8_t> * m1 = nullptr,
         std::vector<uint8_t> * m2 = nullptr, std::vector<uint8_t> * m3 = nullptr)
{
    std::vector<uint8_t> a, b, c, payload;
    if (!p.player.Write(nullptr, 0, &a) || a.size() != Handshake::kMessage1 || !p.server.Read(a.data(), a.size(), &payload))
    {
        return false;
    }
    if (!p.server.Write(nullptr, 0, &b) || b.size() != Handshake::kMessage2 || !p.player.Read(b.data(), b.size(), &payload))
    {
        return false;
    }
    p.player.SetPsk(playerPsk);
    p.server.SetPsk(serverPsk);
    if (!p.player.Write(nullptr, 0, &c) || c.size() != Handshake::kMessage3)
    {
        return false;
    }
    if (m1)
    {
        *m1 = a;
        *m2 = b;
        *m3 = c;
    }
    return p.server.Read(c.data(), c.size(), &payload) && p.player.Done() && p.server.Done();
}

void PrintHex(const char * name, const uint8_t * data, size_t size)
{
    printf("%s %s\n", name, Hex(data, size).c_str());
}

}  // namespace

int main(int argc, char ** argv)
{
    if (argc > 1 && strcmp(argv[1], "vectors") == 0)
    {
        // Fixed keys; the Python side recomputes everything from these.
        Pair p;
        uint8_t ePlayer[32], eServer[32], psk[32];
        Fill(ePlayer, 32, 0x70);
        Fill(eServer, 32, 0xa0);
        p.player.SetEphemeralForTest(ePlayer);
        p.server.SetEphemeralForTest(eServer);
        uint8_t serverPublic[32];
        PublicKey(p.serverKey, serverPublic);
        CHECK(PasscodeKey("correct horse", serverPublic, psk));
        std::vector<uint8_t> m1, m2, m3;
        CHECK(Run(p, psk, psk, &m1, &m2, &m3));
        Cipher send, receive, serverSend, serverReceive;
        DatagramKeys d, serverD;
        p.player.Split(&send, &receive, &d);
        p.server.Split(&serverSend, &serverReceive, &serverD);
        const uint8_t hello[] = "hello server";
        std::vector<uint8_t> t = send.Encrypt(hello, sizeof(hello) - 1);
        uint8_t ad[11];
        Fill(ad, sizeof(ad), 1);
        uint8_t datagram[5 + kTagSize];
        Seal(d.send, 7, ad, sizeof(ad), reinterpret_cast<const uint8_t *>("ping!"), 5, datagram);
        uint8_t mac[kHashSize];
        Hmac(reinterpret_cast<const uint8_t *>("key"), 3, reinterpret_cast<const uint8_t *>("data"), 4, mac);
        PrintHex("prologue", reinterpret_cast<const uint8_t *>(kPrologue), sizeof(kPrologue) - 1);
        PrintHex("player_static", p.playerKey, 32);
        PrintHex("server_static", p.serverKey, 32);
        PrintHex("player_ephemeral", ePlayer, 32);
        PrintHex("server_ephemeral", eServer, 32);
        PrintHex("psk", psk, 32);
        PrintHex("message1", m1.data(), m1.size());
        PrintHex("message2", m2.data(), m2.size());
        PrintHex("message3", m3.data(), m3.size());
        PrintHex("transport1", t.data(), t.size());
        PrintHex("datagram_key_player", d.send, 32);
        PrintHex("datagram_key_server", d.receive, 32);
        PrintHex("datagram", datagram, sizeof(datagram));
        PrintHex("hmac", mac, sizeof(mac));
        printf("fingerprint %s\n", Fingerprint(serverPublic).c_str());
        return g_failures ? 1 : 0;
    }

    uint8_t psk[32], other[32];
    Fill(psk, 32, 0x55);
    Fill(other, 32, 0x56);

    // A handshake both sides finish: their keys pair up, and messages go both ways.
    {
        Pair p;
        CHECK(Run(p, psk, psk));
        uint8_t serverPublic[32], playerPublic[32];
        PublicKey(p.serverKey, serverPublic);
        PublicKey(p.playerKey, playerPublic);
        CHECK(p.player.RemoteStatic() && Equal32(p.player.RemoteStatic(), serverPublic));
        CHECK(p.server.RemoteStatic() && Equal32(p.server.RemoteStatic(), playerPublic));
        Cipher ps, pr, ss, sr;
        DatagramKeys pd, sd;
        p.player.Split(&ps, &pr, &pd);
        p.server.Split(&ss, &sr, &sd);
        CHECK(memcmp(ps.key, sr.key, 32) == 0 && memcmp(pr.key, ss.key, 32) == 0 && memcmp(ps.key, pr.key, 32) != 0);
        CHECK(memcmp(pd.send, sd.receive, 32) == 0 && memcmp(pd.receive, sd.send, 32) == 0);
        CHECK(memcmp(pd.send, ps.key, 32) != 0 && memcmp(pd.send, pr.key, 32) != 0);
        std::vector<uint8_t> plain;
        for (int i = 0; i < 3; i++)
        {
            std::vector<uint8_t> c = ps.Encrypt(reinterpret_cast<const uint8_t *>("abc"), 3);
            CHECK(sr.Decrypt(c.data(), c.size(), &plain) && plain.size() == 3 && memcmp(plain.data(), "abc", 3) == 0);
        }
        std::vector<uint8_t> c = ss.Encrypt(reinterpret_cast<const uint8_t *>("xyz"), 3);
        std::vector<uint8_t> replay = c;
        CHECK(pr.Decrypt(c.data(), c.size(), &plain));
        CHECK(!pr.Decrypt(replay.data(), replay.size(), &plain));     // the nonce moved on
        c = ss.Encrypt(reinterpret_cast<const uint8_t *>("xyz"), 3);
        c[1] ^= 1;
        CHECK(!pr.Decrypt(c.data(), c.size(), &plain));
    }
    // The wrong passcode: the server cannot read the third message.
    {
        Pair p;
        CHECK(!Run(p, psk, other));
    }
    // Another prologue (another protocol version): the first message already fails (in a psk
    // handshake its payload is encrypted, under a key the prologue went into).
    {
        uint8_t a[32], b[32];
        Fill(a, 32, 1);
        Fill(b, 32, 2);
        Handshake player(true, a, "one", 3), server(false, b, "two", 3);
        std::vector<uint8_t> m, payload;
        CHECK(player.Write(nullptr, 0, &m) && !server.Read(m.data(), m.size(), &payload));
    }
    // Out of turn, and the third message without a pre-shared key.
    {
        Pair p;
        std::vector<uint8_t> m, spare, payload;
        CHECK(!p.server.Write(nullptr, 0, &spare));
        CHECK(p.player.Write(nullptr, 0, &m) && !p.player.Write(nullptr, 0, &spare));
        CHECK(p.server.Read(m.data(), m.size(), &payload) && p.server.Write(nullptr, 0, &m) &&
              p.player.Read(m.data(), m.size(), &payload));
        CHECK(!p.player.Write(nullptr, 0, &spare));
    }
    // Every damaged byte of every message is refused (and nothing is read past its end).
    for (int which = 0; which < 3; which++)
    {
        Pair clean;
        std::vector<uint8_t> m1, m2, m3;
        CHECK(Run(clean, psk, psk, &m1, &m2, &m3));
        const std::vector<uint8_t> & m = which == 0 ? m1 : which == 1 ? m2 : m3;
        for (size_t at = 0; at <= m.size(); at++)
        {
            Pair p;
            std::vector<uint8_t> a, b, c, payload, bad;
            bool ok = p.player.Write(nullptr, 0, &a);
            if (which == 0)
            {
                // A changed ephemeral key still reads; it only shows later (the third
                // message then fails). A shorter or longer one does not read.
                bad = m1;
                if (at < bad.size())
                {
                    bad[at] ^= 0x20;
                }
                else
                {
                    bad.push_back(0);
                }
                ok = p.server.Read(bad.data(), bad.size(), &payload) && p.server.Write(nullptr, 0, &b) &&
                     p.player.Read(b.data(), b.size(), &payload);
                p.player.SetPsk(psk);
                p.server.SetPsk(psk);
                ok = ok && p.player.Write(nullptr, 0, &c) && p.server.Read(c.data(), c.size(), &payload);
                CHECK(!ok);
                continue;
            }
            ok = ok && p.server.Read(a.data(), a.size(), &payload) && p.server.Write(nullptr, 0, &b);
            if (which == 1)
            {
                bad = b;
                if (at < bad.size())
                {
                    bad[at] ^= 0x20;
                }
                else
                {
                    bad.push_back(0);
                }
                CHECK(!p.player.Read(bad.data(), bad.size(), &payload));
                continue;
            }
            ok = ok && p.player.Read(b.data(), b.size(), &payload);
            p.player.SetPsk(psk);
            p.server.SetPsk(psk);
            ok = ok && p.player.Write(nullptr, 0, &c);
            bad = c;
            if (at < bad.size())
            {
                bad[at] ^= 0x20;
            }
            else
            {
                bad.push_back(0);
            }
            CHECK(ok && !p.server.Read(bad.data(), bad.size(), &payload));
        }
        for (size_t cut = 0; cut < m.size(); cut++)
        {
            Pair p;
            std::vector<uint8_t> a, payload;
            p.player.Write(nullptr, 0, &a);
            if (which == 0)
            {
                CHECK(!p.server.Read(m1.data(), cut, &payload) || cut >= 32);
            }
        }
    }
    // Datagram counters: each taken once; up to 63 behind the highest; not older.
    {
        DatagramKeys k;
        CHECK(k.Fresh(5));
        k.Accept(5);
        CHECK(!k.Fresh(5) && k.Fresh(4) && k.Fresh(6));
        k.Accept(4);
        CHECK(!k.Fresh(4));
        k.Accept(100);
        CHECK(!k.Fresh(100) && k.Fresh(99) && k.Fresh(37) && !k.Fresh(36) && !k.Fresh(5));
        k.Accept(37);
        CHECK(!k.Fresh(37));
        k.Accept(1000);
        CHECK(!k.Fresh(100) && k.Fresh(999));
    }
    // Seal and Open: a changed byte anywhere, or another nonce or ad, is refused.
    {
        uint8_t key[32], ad[5] = {1, 2, 3, 4, 5}, sealed[10 + kTagSize], out[10];
        Fill(key, 32, 9);
        Seal(key, 3, ad, sizeof(ad), reinterpret_cast<const uint8_t *>("0123456789"), 10, sealed);
        CHECK(Open(key, 3, ad, sizeof(ad), sealed, sizeof(sealed), out) && memcmp(out, "0123456789", 10) == 0);
        CHECK(!Open(key, 4, ad, sizeof(ad), sealed, sizeof(sealed), out));
        ad[0] ^= 1;
        CHECK(!Open(key, 3, ad, sizeof(ad), sealed, sizeof(sealed), out));
        ad[0] ^= 1;
        for (size_t i = 0; i < sizeof(sealed); i++)
        {
            sealed[i] ^= 0x80;
            CHECK(!Open(key, 3, ad, sizeof(ad), sealed, sizeof(sealed), out));
            sealed[i] ^= 0x80;
        }
        CHECK(!Open(key, 3, ad, sizeof(ad), sealed, kTagSize - 1, out));
    }
    // Keys as text.
    {
        uint8_t k[32], back[32];
        Fill(k, 32, 0xf0);
        CHECK(FromHex(Hex(k, 32), back, 32) && memcmp(k, back, 32) == 0);
        CHECK(!FromHex("zz", back, 1) && !FromHex(Hex(k, 31), back, 32));
        CHECK(Fingerprint(k).size() == 19 && Fingerprint(k)[4] == '-');
    }
    printf(g_failures ? "%d checks failed\n" : "all checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}

// Online play's cryptography: see secure.h.
#include "secure.h"

#include "monocypher/monocypher.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/random.h>
#endif
#endif

namespace d3secure {

namespace {

// The protocol's name, which starts the handshake hash (shorter than a hash: padded with zeros).
const char kProtocol[] = "Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b";
const char kDatagramLabel[] = "D3 game datagrams";

void Put64(uint8_t * out, uint64_t v)
{
    for (int i = 0; i < 8; i++)
    {
        out[i] = static_cast<uint8_t>(v >> (8 * i));
    }
}

void NonceBytes(uint64_t nonce, uint8_t out[12])
{
    memset(out, 0, 4);
    Put64(out + 4, nonce);
}

// RFC 8439 section 2.8: the Poly1305 key is the first 32 bytes of block 0; the text is
// encrypted from block 1; the tag covers ad, padding, text, padding and both lengths.
void Tag(const uint8_t polyKey[32], const uint8_t * ad, size_t adSize, const uint8_t * text, size_t size, uint8_t tag[16])
{
    static const uint8_t zeros[16] = {};
    crypto_poly1305_ctx ctx;
    crypto_poly1305_init(&ctx, polyKey);
    crypto_poly1305_update(&ctx, ad, adSize);
    crypto_poly1305_update(&ctx, zeros, (16 - adSize % 16) % 16);
    crypto_poly1305_update(&ctx, text, size);
    crypto_poly1305_update(&ctx, zeros, (16 - size % 16) % 16);
    uint8_t lengths[16];
    Put64(lengths, adSize);
    Put64(lengths + 8, size);
    crypto_poly1305_update(&ctx, lengths, sizeof(lengths));
    crypto_poly1305_final(&ctx, tag);
}

void PolyKey(const uint8_t key[32], const uint8_t nonce[12], uint8_t polyKey[32])
{
    uint8_t block[64] = {};
    crypto_chacha20_ietf(block, block, sizeof(block), key, nonce, 0);
    memcpy(polyKey, block, 32);
    crypto_wipe(block, sizeof(block));
}

const char kBase32[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";   // no I, O, 0 or 1

}  // namespace

bool Random(void * out, size_t size)
{
    uint8_t * p = static_cast<uint8_t *>(out);
#ifdef _WIN32
    return BCryptGenRandom(nullptr, p, static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__APPLE__) || defined(__ANDROID__)   // Android: getrandom() needs API 28
    arc4random_buf(p, size);
    return true;
#else
#if defined(__linux__)
    size_t got = 0;
    while (got < size)
    {
        ssize_t n = getrandom(p + got, size - got, 0);
        if (n < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            break;
        }
        got += static_cast<size_t>(n);
    }
    if (got == size)
    {
        return true;
    }
#endif
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0)
    {
        return false;
    }
    size_t done = 0;
    while (done < size)
    {
        ssize_t n = read(fd, p + done, size - done);
        if (n <= 0)
        {
            close(fd);
            return false;
        }
        done += static_cast<size_t>(n);
    }
    close(fd);
    return true;
#endif
}

void Seal(const uint8_t key[32], uint64_t nonce, const uint8_t * ad, size_t adSize, const uint8_t * plain, size_t size,
          uint8_t * out)
{
    uint8_t n[12], polyKey[32];
    NonceBytes(nonce, n);
    PolyKey(key, n, polyKey);
    crypto_chacha20_ietf(out, plain, size, key, n, 1);
    Tag(polyKey, ad, adSize, out, size, out + size);
    crypto_wipe(polyKey, sizeof(polyKey));
}

bool Open(const uint8_t key[32], uint64_t nonce, const uint8_t * ad, size_t adSize, const uint8_t * sealed, size_t size,
          uint8_t * out)
{
    if (size < kTagSize)
    {
        return false;
    }
    const size_t textSize = size - kTagSize;
    uint8_t n[12], polyKey[32], tag[16];
    NonceBytes(nonce, n);
    PolyKey(key, n, polyKey);
    Tag(polyKey, ad, adSize, sealed, textSize, tag);
    crypto_wipe(polyKey, sizeof(polyKey));
    if (crypto_verify16(tag, sealed + textSize) != 0)
    {
        return false;
    }
    crypto_chacha20_ietf(out, sealed, textSize, key, n, 1);
    return true;
}

std::vector<uint8_t> Cipher::Encrypt(const uint8_t * plain, size_t size)
{
    std::vector<uint8_t> out(size + kTagSize);
    Seal(key, nonce++, nullptr, 0, plain, size, out.data());
    return out;
}

bool Cipher::Decrypt(const uint8_t * sealed, size_t size, std::vector<uint8_t> * plain)
{
    if (size < kTagSize)
    {
        return false;
    }
    plain->resize(size - kTagSize);
    if (!Open(key, nonce, nullptr, 0, sealed, size, plain->data()))
    {
        return false;
    }
    nonce++;
    return true;
}

void Cipher::Wipe()
{
    crypto_wipe(key, sizeof(key));
    nonce = 0;
    on = false;
}

bool DatagramKeys::Fresh(uint64_t counter) const
{
    if (!any || counter > highest)
    {
        return true;
    }
    const uint64_t back = highest - counter;
    return back < 64 && !((seen >> back) & 1);
}

void DatagramKeys::Accept(uint64_t counter)
{
    if (!any)
    {
        any = true;
        highest = counter;
        seen = 1;
        return;
    }
    if (counter > highest)
    {
        const uint64_t shift = counter - highest;
        seen = shift >= 64 ? 0 : seen << shift;
        seen |= 1;
        highest = counter;
        return;
    }
    seen |= uint64_t(1) << (highest - counter);
}

void DatagramKeys::Wipe()
{
    crypto_wipe(send, sizeof(send));
    crypto_wipe(receive, sizeof(receive));
    *this = DatagramKeys();
}

void Hmac(const uint8_t * key, size_t keySize, const uint8_t * data, size_t size, uint8_t out[kHashSize])
{
    // RFC 2104 with BLAKE2b (block 128 bytes); keys here are never longer than a block.
    uint8_t block[128] = {};
    memcpy(block, key, keySize < sizeof(block) ? keySize : sizeof(block));
    uint8_t pad[128];
    uint8_t inner[kHashSize];
    crypto_blake2b_ctx ctx;
    for (int i = 0; i < 128; i++)
    {
        pad[i] = static_cast<uint8_t>(block[i] ^ 0x36);
    }
    crypto_blake2b_init(&ctx, kHashSize);
    crypto_blake2b_update(&ctx, pad, sizeof(pad));
    crypto_blake2b_update(&ctx, data, size);
    crypto_blake2b_final(&ctx, inner);
    for (int i = 0; i < 128; i++)
    {
        pad[i] = static_cast<uint8_t>(block[i] ^ 0x5c);
    }
    crypto_blake2b_init(&ctx, kHashSize);
    crypto_blake2b_update(&ctx, pad, sizeof(pad));
    crypto_blake2b_update(&ctx, inner, sizeof(inner));
    crypto_blake2b_final(&ctx, out);
    crypto_wipe(block, sizeof(block));
    crypto_wipe(pad, sizeof(pad));
    crypto_wipe(inner, sizeof(inner));
}

void Hkdf(const uint8_t ck[kHashSize], const uint8_t * input, size_t size, uint8_t * out1, uint8_t * out2, uint8_t * out3)
{
    uint8_t temp[kHashSize], buffer[kHashSize + 1];
    Hmac(ck, kHashSize, input, size, temp);
    uint8_t one = 1;
    Hmac(temp, kHashSize, &one, 1, out1);
    memcpy(buffer, out1, kHashSize);
    buffer[kHashSize] = 2;
    Hmac(temp, kHashSize, buffer, sizeof(buffer), out2);
    if (out3)
    {
        memcpy(buffer, out2, kHashSize);
        buffer[kHashSize] = 3;
        Hmac(temp, kHashSize, buffer, sizeof(buffer), out3);
    }
    crypto_wipe(temp, sizeof(temp));
    crypto_wipe(buffer, sizeof(buffer));
}

Handshake::Handshake(bool initiator, const uint8_t own[32], const void * prologue, size_t prologueSize)
    : initiator_(initiator)
{
    memcpy(s_, own, 32);
    crypto_x25519_public_key(sPublic_, s_);
    memset(h_, 0, sizeof(h_));
    memcpy(h_, kProtocol, sizeof(kProtocol) - 1);
    memcpy(ck_, h_, sizeof(ck_));
    MixHash(static_cast<const uint8_t *>(prologue), prologueSize);
}

Handshake::~Handshake()
{
    crypto_wipe(s_, sizeof(s_));
    crypto_wipe(e_, sizeof(e_));
    crypto_wipe(psk_, sizeof(psk_));
    crypto_wipe(ck_, sizeof(ck_));
    crypto_wipe(k_, sizeof(k_));
}

void Handshake::SetEphemeralForTest(const uint8_t e[32])
{
    memcpy(e_, e, 32);
    fixedE_ = true;
}

void Handshake::SetPsk(const uint8_t psk[32])
{
    memcpy(psk_, psk, 32);
    havePsk_ = true;
}

void Handshake::MixHash(const uint8_t * data, size_t size)
{
    crypto_blake2b_ctx ctx;
    crypto_blake2b_init(&ctx, kHashSize);
    crypto_blake2b_update(&ctx, h_, sizeof(h_));
    crypto_blake2b_update(&ctx, data, size);
    crypto_blake2b_final(&ctx, h_);
}

void Handshake::MixKey(const uint8_t * input, size_t size)
{
    uint8_t ck[kHashSize], k[kHashSize];
    Hkdf(ck_, input, size, ck, k, nullptr);
    memcpy(ck_, ck, sizeof(ck_));
    memcpy(k_, k, 32);
    haveK_ = true;
    n_ = 0;
    crypto_wipe(ck, sizeof(ck));
    crypto_wipe(k, sizeof(k));
}

void Handshake::MixKeyAndHash(const uint8_t * input, size_t size)
{
    uint8_t ck[kHashSize], h[kHashSize], k[kHashSize];
    Hkdf(ck_, input, size, ck, h, k);
    memcpy(ck_, ck, sizeof(ck_));
    MixHash(h, sizeof(h));
    memcpy(k_, k, 32);
    haveK_ = true;
    n_ = 0;
    crypto_wipe(ck, sizeof(ck));
    crypto_wipe(h, sizeof(h));
    crypto_wipe(k, sizeof(k));
}

void Handshake::EncryptAndHash(const uint8_t * plain, size_t size, std::vector<uint8_t> * out)
{
    std::vector<uint8_t> c;
    if (haveK_)
    {
        c.resize(size + kTagSize);
        Seal(k_, n_++, h_, sizeof(h_), plain, size, c.data());
    }
    else
    {
        c.assign(plain, plain + size);
    }
    MixHash(c.data(), c.size());
    out->insert(out->end(), c.begin(), c.end());
}

bool Handshake::DecryptAndHash(const uint8_t * sealed, size_t size, std::vector<uint8_t> * out)
{
    if (haveK_)
    {
        if (size < kTagSize)
        {
            return false;
        }
        out->resize(size - kTagSize);
        if (!Open(k_, n_, h_, sizeof(h_), sealed, size, out->data()))
        {
            return false;
        }
        n_++;
    }
    else
    {
        out->assign(sealed, sealed + size);
    }
    MixHash(sealed, size);
    return true;
}

void Handshake::Dh(const uint8_t secret[32], const uint8_t remote[32])
{
    uint8_t shared[32];
    crypto_x25519(shared, secret, remote);
    MixKey(shared, sizeof(shared));
    crypto_wipe(shared, sizeof(shared));
}

bool Handshake::Write(const uint8_t * payload, size_t payloadSize, std::vector<uint8_t> * message)
{
    message->clear();
    const bool mine = (step_ % 2 == 0) == initiator_;
    if (failed_ || step_ >= 3 || !mine || (step_ == 2 && !havePsk_))
    {
        return false;
    }
    if (step_ == 0 || step_ == 1)
    {
        // e: a fresh key pair; its public key in the clear, mixed in (and, as this is a psk
        // handshake, also into the key).
        if (!fixedE_ && !Random(e_, sizeof(e_)))
        {
            failed_ = true;
            return false;
        }
        crypto_x25519_public_key(ePublic_, e_);
        message->insert(message->end(), ePublic_, ePublic_ + 32);
        MixHash(ePublic_, 32);
        MixKey(ePublic_, 32);
    }
    if (step_ == 1)
    {
        Dh(e_, re_);                                  // ee
        EncryptAndHash(sPublic_, 32, message);       // s
        Dh(s_, re_);                                  // es (the responder's s)
    }
    else if (step_ == 2)
    {
        EncryptAndHash(sPublic_, 32, message);       // s
        Dh(s_, re_);                                  // se (the initiator's s)
        MixKeyAndHash(psk_, 32);                      // psk
    }
    EncryptAndHash(payload, payloadSize, message);
    step_++;
    return true;
}

bool Handshake::Read(const uint8_t * message, size_t size, std::vector<uint8_t> * payload)
{
    const bool theirs = (step_ % 2 == 0) != initiator_;
    if (failed_ || step_ >= 3 || !theirs || (step_ == 2 && !havePsk_))
    {
        failed_ = true;
        return false;
    }
    const uint8_t * p = message;
    size_t left = size;
    std::vector<uint8_t> clear;
    failed_ = true;     // until the whole message is read
    if (step_ == 0 || step_ == 1)
    {
        if (left < 32)
        {
            return false;
        }
        memcpy(re_, p, 32);
        p += 32;
        left -= 32;
        MixHash(re_, 32);
        MixKey(re_, 32);
    }
    if (step_ == 1)
    {
        Dh(e_, re_);                                  // ee
        if (left < 32 + kTagSize || !DecryptAndHash(p, 32 + kTagSize, &clear))   // s
        {
            return false;
        }
        memcpy(rs_, clear.data(), 32);
        haveRemoteStatic_ = true;
        p += 32 + kTagSize;
        left -= 32 + kTagSize;
        Dh(e_, rs_);                                  // es
    }
    else if (step_ == 2)
    {
        if (left < 32 + kTagSize || !DecryptAndHash(p, 32 + kTagSize, &clear))   // s
        {
            return false;
        }
        memcpy(rs_, clear.data(), 32);
        haveRemoteStatic_ = true;
        p += 32 + kTagSize;
        left -= 32 + kTagSize;
        Dh(e_, rs_);                                  // se
        MixKeyAndHash(psk_, 32);                      // psk
    }
    if (!DecryptAndHash(p, left, payload))
    {
        return false;
    }
    failed_ = false;
    step_++;
    return true;
}

void Handshake::Split(Cipher * send, Cipher * receive, DatagramKeys * datagrams)
{
    uint8_t k1[kHashSize], k2[kHashSize];
    static const uint8_t empty = 0;
    Hkdf(ck_, &empty, 0, k1, k2, nullptr);
    memcpy(send->key, initiator_ ? k1 : k2, 32);
    memcpy(receive->key, initiator_ ? k2 : k1, 32);
    send->nonce = receive->nonce = 0;
    send->on = receive->on = true;
    // Datagram keys: from the same chaining key with a label of their own, so they are
    // independent of the transport's.
    Hkdf(ck_, reinterpret_cast<const uint8_t *>(kDatagramLabel), sizeof(kDatagramLabel) - 1, k1, k2, nullptr);
    *datagrams = DatagramKeys();
    memcpy(datagrams->send, initiator_ ? k1 : k2, 32);
    memcpy(datagrams->receive, initiator_ ? k2 : k1, 32);
    datagrams->on = true;
    crypto_wipe(k1, sizeof(k1));
    crypto_wipe(k2, sizeof(k2));
}

bool PasscodeKey(const std::string & passcode, const uint8_t serverPublic[32], uint8_t psk[32])
{
    const uint32_t blocks = 65536;     // 64 MiB
    void * work = malloc(static_cast<size_t>(blocks) * 1024);
    if (!work)
    {
        return false;
    }
    crypto_argon2_config config = {CRYPTO_ARGON2_ID, blocks, 3, 1};
    crypto_argon2_inputs inputs = {reinterpret_cast<const uint8_t *>(passcode.data()), serverPublic,
                                   static_cast<uint32_t>(passcode.size()), 32};
    crypto_argon2(psk, 32, work, config, inputs, crypto_argon2_no_extras);
    crypto_wipe(work, static_cast<size_t>(blocks) * 1024);
    free(work);
    return true;
}

void PublicKey(const uint8_t secret[32], uint8_t out[32])
{
    crypto_x25519_public_key(out, secret);
}

std::string Hex(const uint8_t * data, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < size; i++)
    {
        s += digits[data[i] >> 4];
        s += digits[data[i] & 15];
    }
    return s;
}

bool FromHex(const std::string & text, uint8_t * out, size_t size)
{
    if (text.size() != 2 * size)
    {
        return false;
    }
    for (size_t i = 0; i < size; i++)
    {
        int v = 0;
        for (int j = 0; j < 2; j++)
        {
            char c = text[2 * i + j];
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0)
            {
                return false;
            }
            v = v * 16 + d;
        }
        out[i] = static_cast<uint8_t>(v);
    }
    return true;
}

std::string Fingerprint(const uint8_t key[32])
{
    uint8_t hash[10];
    crypto_blake2b(hash, sizeof(hash), key, 32);
    std::string s;
    uint32_t bits = 0;
    int have = 0;
    for (uint8_t b : hash)
    {
        bits = bits << 8 | b;
        have += 8;
        while (have >= 5)
        {
            if (!s.empty() && (s.size() + 1) % 5 == 0)
            {
                s += '-';
            }
            s += kBase32[(bits >> (have - 5)) & 31];
            have -= 5;
        }
    }
    return s;
}

bool LoadOrMakeKey(const std::string & path, uint8_t secret[32])
{
    if (FILE * f = fopen(path.c_str(), "rb"))
    {
        char text[80] = {};
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        std::string s(text, n);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
        {
            s.pop_back();
        }
        bool ok = FromHex(s, secret, 32);
        crypto_wipe(text, sizeof(text));
        return ok;
    }
    if (!Random(secret, 32))
    {
        return false;
    }
    std::string text = Hex(secret, 32) + "\n";
#ifdef _WIN32
    FILE * f = fopen(path.c_str(), "wb");
#else
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    FILE * f = fd >= 0 ? fdopen(fd, "wb") : nullptr;
#endif
    bool ok = f && fwrite(text.data(), 1, text.size(), f) == text.size();
    if (f)
    {
        ok = fclose(f) == 0 && ok;
    }
    crypto_wipe(&text[0], text.size());
    return ok;
}

void Wipe(void * secret, size_t size)
{
    crypto_wipe(secret, size);
}

bool Equal32(const uint8_t a[32], const uint8_t b[32])
{
    return crypto_verify32(a, b) == 0;
}

}  // namespace d3secure

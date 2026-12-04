// Online play's cryptography (docs/ONLINE.md): a Noise handshake that a player must finish,
// with the server's passcode, before the server tells it anything; then encrypted control
// messages and game datagrams.
//
//  - The handshake is Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b (noiseprotocol.org, revision 34).
//    The player starts it; both sides prove a long-term X25519 key, and the pre-shared key
//    is the passcode stretched with Argon2id, salted with the server's public key. The player
//    checks the server's key (its pin) before it sends the message that proves the passcode,
//    so a server that is not the one it pinned learns nothing it could guess the passcode
//    from.
//  - Afterwards each direction has a key for control messages (Noise's own transport) and
//    one for game datagrams, each datagram carrying its counter as the nonce; a datagram seen
//    before, or too old, is dropped.
//
// The primitives come from Monocypher (monocypher/, BSD-2-Clause or CC0). Nothing here keeps
// a key in a file except LoadOrMakeKey, which keeps this copy's own in the save folder.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace d3secure {

const size_t kKeySize = 32;
const size_t kTagSize = 16;
const size_t kHashSize = 64;

// The operating system's random numbers. False when there were none (nothing is used then).
bool Random(void * out, size_t size);

// ChaCha20-Poly1305 as RFC 8439 defines it, with Noise's nonce: 4 zero bytes, then the
// counter in little-endian. out holds size + kTagSize bytes; Open writes size - kTagSize.
void Seal(const uint8_t key[32], uint64_t nonce, const uint8_t * ad, size_t adSize, const uint8_t * plain, size_t size,
          uint8_t * out);
bool Open(const uint8_t key[32], uint64_t nonce, const uint8_t * ad, size_t adSize, const uint8_t * sealed, size_t size,
          uint8_t * out);

// One direction of Noise's transport: the key and the next nonce.
struct Cipher {
    uint8_t key[32] = {};
    uint64_t nonce = 0;
    bool on = false;
    std::vector<uint8_t> Encrypt(const uint8_t * plain, size_t size);
    bool Decrypt(const uint8_t * sealed, size_t size, std::vector<uint8_t> * plain);
    void Wipe();
};

// One direction of game datagrams: sealed with a counter carried in the clear; the receiving
// side keeps a window of the last 64 counters so that each is taken once.
struct DatagramKeys {
    uint8_t send[32] = {};
    uint8_t receive[32] = {};
    uint64_t sent = 0;
    uint64_t highest = 0;
    uint64_t seen = 0;          // bit i: highest - i was taken
    bool any = false;           // whether anything was taken yet
    bool on = false;
    // Whether the counter may be taken (not yet seen, not too old); Accept records it, once
    // the datagram opened.
    bool Fresh(uint64_t counter) const;
    void Accept(uint64_t counter);
    void Wipe();
};

// Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b, one side of it.
//   player -> server: e
//   server -> player: e, ee, s, es
//   player -> server: s, se, psk
class Handshake {
public:
    // The player is the initiator. own is this side's X25519 secret key; prologue must be the
    // same on both sides (it names the protocol's use).
    Handshake(bool initiator, const uint8_t own[32], const void * prologue, size_t prologueSize);
    ~Handshake();
    // The pre-shared key, needed before the third message is written or read.
    void SetPsk(const uint8_t psk[32]);
    // The next message, with the payload (empty here; kept for completeness). False when it is
    // not this side's turn, or there are no random numbers.
    bool Write(const uint8_t * payload, size_t payloadSize, std::vector<uint8_t> * message);
    // Reads the other side's next message. False when it is malformed or does not decrypt
    // (for the third: the wrong passcode). Nothing more may be done with a handshake then.
    bool Read(const uint8_t * message, size_t size, std::vector<uint8_t> * payload);
    // The other side's static public key, once it is known (after the second message for the
    // player, the third for the server).
    const uint8_t * RemoteStatic() const { return haveRemoteStatic_ ? rs_ : nullptr; }
    bool Done() const { return step_ == 3; }
    // Once done: the transport keys (initiator to responder, and back) and the datagram keys.
    void Split(Cipher * send, Cipher * receive, DatagramKeys * datagrams);
    // The sizes of the three messages with empty payloads.
    static const size_t kMessage1 = 32 + kTagSize;
    static const size_t kMessage2 = 32 + 32 + kTagSize + kTagSize;
    static const size_t kMessage3 = 32 + kTagSize + kTagSize;
    // Tests only (tools/test_secure.cpp): the ephemeral key the next e uses, instead of a
    // random one, so that messages can be compared with another implementation's.
    void SetEphemeralForTest(const uint8_t e[32]);

private:
    void MixHash(const uint8_t * data, size_t size);
    void MixKey(const uint8_t * input, size_t size);
    void MixKeyAndHash(const uint8_t * input, size_t size);
    void EncryptAndHash(const uint8_t * plain, size_t size, std::vector<uint8_t> * out);
    bool DecryptAndHash(const uint8_t * sealed, size_t size, std::vector<uint8_t> * out);
    void Dh(const uint8_t secret[32], const uint8_t remote[32]);

    bool initiator_;
    int step_ = 0;              // messages done
    bool failed_ = false;
    uint8_t s_[32], sPublic_[32];
    uint8_t e_[32], ePublic_[32];
    uint8_t rs_[32], re_[32];
    bool haveRemoteStatic_ = false;
    uint8_t psk_[32];
    bool havePsk_ = false;
    uint8_t ck_[kHashSize], h_[kHashSize];
    uint8_t k_[32];
    bool haveK_ = false;
    uint64_t n_ = 0;
    bool fixedE_ = false;
};

// HMAC-BLAKE2b and Noise's HKDF (two or three outputs of 64 bytes).
void Hmac(const uint8_t * key, size_t keySize, const uint8_t * data, size_t size, uint8_t out[kHashSize]);
void Hkdf(const uint8_t ck[kHashSize], const uint8_t * input, size_t size, uint8_t * out1, uint8_t * out2,
          uint8_t * out3);

// The passcode stretched into the pre-shared key: Argon2id, 64 MiB, 3 passes, salted with
// the server's public key. Takes a fraction of a second; false when the memory was not there.
bool PasscodeKey(const std::string & passcode, const uint8_t serverPublic[32], uint8_t psk[32]);

// X25519 public key of a secret key.
void PublicKey(const uint8_t secret[32], uint8_t out[32]);

// This copy's long-term secret key, kept as 64 hex digits in the file (made, with the
// operating system's random numbers, when there is none). False when it can be neither read
// nor made.
bool LoadOrMakeKey(const std::string & path, uint8_t secret[32]);

// Keys as text: 64 lowercase hex digits; and a short fingerprint for people to compare
// ("7KQ4-M2XD-9FJA-...": base32 of the first 10 bytes of BLAKE2b of the key).
std::string Hex(const uint8_t * data, size_t size);
bool FromHex(const std::string & text, uint8_t * out, size_t size);
std::string Fingerprint(const uint8_t key[32]);

void Wipe(void * secret, size_t size);
bool Equal32(const uint8_t a[32], const uint8_t b[32]);

}  // namespace d3secure

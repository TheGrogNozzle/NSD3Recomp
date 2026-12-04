#!/usr/bin/env python3
"""Checks tools/test_secure.cpp's "vectors" output against an independent implementation of
Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b written from the Noise specification (revision 34) with
Python's cryptography package:

    build/test_secure vectors | python3 tools/test_secure.py
"""
import hashlib
import hmac
import sys

from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.kdf.argon2 import Argon2id
from cryptography.hazmat.primitives import serialization

RAW = serialization.Encoding.Raw
HASHLEN = 64


def h(data):
    return hashlib.blake2b(data, digest_size=64).digest()


def hmac_b2(key, data):
    return hmac.new(key, data, lambda: hashlib.blake2b(digest_size=64)).digest()


def hkdf(ck, ikm, n):
    temp = hmac_b2(ck, ikm)
    out1 = hmac_b2(temp, b"\x01")
    out2 = hmac_b2(temp, out1 + b"\x02")
    if n == 2:
        return out1, out2
    return out1, out2, hmac_b2(temp, out2 + b"\x03")


def nonce(n):
    return b"\x00" * 4 + n.to_bytes(8, "little")


def public(secret):
    return X25519PrivateKey.from_private_bytes(secret).public_key().public_bytes(RAW, serialization.PublicFormat.Raw)


def dh(secret, pub):
    return X25519PrivateKey.from_private_bytes(secret).exchange(X25519PublicKey.from_public_bytes(pub))


class Symmetric:
    def __init__(self, prologue):
        name = b"Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b"
        self.h = name.ljust(HASHLEN, b"\x00")
        self.ck = self.h
        self.k = None
        self.n = 0
        self.mix_hash(prologue)

    def mix_hash(self, data):
        self.h = h(self.h + data)

    def mix_key(self, ikm):
        self.ck, temp = hkdf(self.ck, ikm, 2)
        self.k, self.n = temp[:32], 0

    def mix_key_and_hash(self, ikm):
        self.ck, temp_h, temp_k = hkdf(self.ck, ikm, 3)
        self.mix_hash(temp_h)
        self.k, self.n = temp_k[:32], 0

    def encrypt_and_hash(self, p):
        c = ChaCha20Poly1305(self.k).encrypt(nonce(self.n), p, self.h) if self.k else p
        if self.k:
            self.n += 1
        self.mix_hash(c)
        return c


def main():
    v = {}
    for line in sys.stdin:
        name, value = line.split(None, 1)
        v[name] = value.strip()
    b = {k: bytes.fromhex(x) for k, x in v.items() if k != "fingerprint"}
    s_i, s_r, e_i, e_r = b["player_static"], b["server_static"], b["player_ephemeral"], b["server_ephemeral"]
    failures = 0

    def check(name, got):
        nonlocal failures
        if got != b[name]:
            failures += 1
            print(f"FAIL {name}: C++ {b[name].hex()}, Python {got.hex()}")

    psk = Argon2id(salt=public(s_r), length=32, iterations=3, lanes=1, memory_cost=65536).derive(b"correct horse")
    check("psk", psk)

    st = Symmetric(b["prologue"])
    # -> e (with the psk handshake's MixKey on e)
    m1 = public(e_i)
    st.mix_hash(public(e_i))
    st.mix_key(public(e_i))
    m1 += st.encrypt_and_hash(b"")
    check("message1", m1)
    # <- e, ee, s, es
    m2 = public(e_r)
    st.mix_hash(public(e_r))
    st.mix_key(public(e_r))
    st.mix_key(dh(e_r, public(e_i)))
    m2 += st.encrypt_and_hash(public(s_r))
    st.mix_key(dh(s_r, public(e_i)))
    m2 += st.encrypt_and_hash(b"")
    check("message2", m2)
    # -> s, se, psk
    m3 = st.encrypt_and_hash(public(s_i))
    st.mix_key(dh(s_i, public(e_r)))
    st.mix_key_and_hash(psk)
    m3 += st.encrypt_and_hash(b"")
    check("message3", m3)
    k1, k2 = hkdf(st.ck, b"", 2)
    check("transport1", ChaCha20Poly1305(k1[:32]).encrypt(nonce(0), b"hello server", b""))
    d1, d2 = hkdf(st.ck, b"D3 game datagrams", 2)
    check("datagram_key_player", d1[:32])
    check("datagram_key_server", d2[:32])
    ad = bytes(range(1, 12))
    check("datagram", ChaCha20Poly1305(d1[:32]).encrypt(nonce(7), b"ping!", ad))
    check("hmac", hmac_b2(b"key", b"data"))
    print("all vectors match" if not failures else f"{failures} vectors differ")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

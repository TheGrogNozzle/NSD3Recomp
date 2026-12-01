// SPDX-License-Identifier: GPL-3.0-or-later
// Native definitions for the off-line build, with no console data or SDK.
// Compile with the same definitions and upstream headers as ltm_desc.c.
#define DESC_DEF_ONLY
#include <tomcrypt.h>
#include <tommath.h>

// Each registration routine looks for a null name before it fills a slot.
// bdECCKey and bdRSAKey install ltm_desc into ltc_mp before using it.
struct ltc_cipher_descriptor cipher_descriptor[TAB_SIZE];
struct ltc_hash_descriptor hash_descriptor[TAB_SIZE];
struct ltc_prng_descriptor prng_descriptor[TAB_SIZE];
ltc_math_descriptor ltc_mp;

// Desktop tuning thresholds in limbs, not part of a file or network format.
// They select equivalent algorithms in bn_mp_mul.c and bn_mp_sqr.c.
int KARATSUBA_MUL_CUTOFF = 64;
int KARATSUBA_SQR_CUTOFF = 96;
int TOOM_MUL_CUTOFF = 256;
int TOOM_SQR_CUTOFF = 384;

const char *mp_s_rmap = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz+/";

// Trial divisors as specified by tommath.h: the first PRIME_SIZE primes.
const mp_digit ltm_prime_tab[PRIME_SIZE] = {
    2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37,
    41, 43, 47, 53, 59, 61, 67, 71, 73, 79, 83, 89,
    97, 101, 103, 107, 109, 113, 127, 131, 137, 139, 149, 151,
    157, 163, 167, 173, 179, 181, 191, 193, 197, 199, 211, 223,
    227, 229, 233, 239, 241, 251, 257, 263, 269, 271, 277, 281,
    283, 293, 307, 311, 313, 317, 331, 337, 347, 349, 353, 359,
    367, 373, 379, 383, 389, 397, 401, 409, 419, 421, 431, 433,
    439, 443, 449, 457, 461, 463, 467, 479, 487, 491, 499, 503,
    509, 521, 523, 541, 547, 557, 563, 569, 571, 577, 587, 593,
    599, 601, 607, 613, 617, 619, 631, 641, 643, 647, 653, 659,
    661, 673, 677, 683, 691, 701, 709, 719, 727, 733, 739, 743,
    751, 757, 761, 769, 773, 787, 797, 809, 811, 821, 823, 827,
    829, 839, 853, 857, 859, 863, 877, 881, 883, 887, 907, 911,
    919, 929, 937, 941, 947, 953, 967, 971, 977, 983, 991, 997,
    1009, 1013, 1019, 1021, 1031, 1033, 1039, 1049, 1051, 1061, 1063, 1069,
    1087, 1091, 1093, 1097, 1103, 1109, 1117, 1123, 1129, 1151, 1153, 1163,
    1171, 1181, 1187, 1193, 1201, 1213, 1217, 1223, 1229, 1231, 1237, 1249,
    1259, 1277, 1279, 1283, 1289, 1291, 1297, 1301, 1303, 1307, 1319, 1321,
    1327, 1361, 1367, 1373, 1381, 1399, 1409, 1423, 1427, 1429, 1433, 1439,
    1447, 1451, 1453, 1459, 1471, 1481, 1483, 1487, 1489, 1493, 1499, 1511,
    1523, 1531, 1543, 1549, 1553, 1559, 1567, 1571, 1579, 1583, 1597, 1601,
    1607, 1609, 1613, 1619,
};
_Static_assert(PRIME_SIZE == 256, "unexpected LibTomMath digit configuration");

// bdECCKey::init requests a 28-byte curve. The offline host supplies this
// curve and the end marker used by ecc_make_key/ecc_import. These are public
// NIST P-224 (secp224r1) parameters, not keys. LibTomCrypt 1.10 expects its
// bignum radix-64 alphabet (mp_s_rmap above), NOT MIME Base64, in the order
// p, b, n, Gx, Gy. The format is specified in its tomcrypt_pk.h.
const ltc_ecc_set_type ltc_ecc_sets[] = {
    {28, "P-224",
     "3/////////////////////0000000000000001",
     "2q1Gg530Ipg/L1CbPGHB2trx/OkYSBEKCZLV+q",
     "3//////////////////nQYuBZmFXFTAKLSN2ez",
     "2t3WozQxI/Vp8JaBbA0y7JLi8H8ZGoWDOHN1qX",
     "2zDsE8jVSZ+qmYt+RDGtMWMWT7P4JLWPc507uq"},
    {0}
};

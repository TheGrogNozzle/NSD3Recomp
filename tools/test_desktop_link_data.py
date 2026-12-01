# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the offline native tables using the tracked library headers and registrars."""
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
DECOMP = Path(os.environ.get("D3_DECOMP_DIR") or ROOT.parent / "NSDiablo3Decomp")
TOM = DECOMP / "src/Contrib/Contrib/DemonWare/external"

PROBE = r'''
#define DESC_DEF_ONLY
#include <tomcrypt.h>
#include <tommath.h>
int main(void) {
    char names[TAB_SIZE + 1][12];
    for (int i = 0; i <= TAB_SIZE; ++i) {
        struct ltc_cipher_descriptor c = {0};
        struct ltc_hash_descriptor h = {0};
        struct ltc_prng_descriptor r = {0};
        snprintf(names[i], sizeof(names[i]), "test%d", i);
        c.name = h.name = r.name = names[i];
        c.ID = h.ID = (unsigned char)i;
        int want = i < TAB_SIZE ? i : -1;
        if (register_cipher(&c) != want || register_hash(&h) != want ||
            register_prng(&r) != want || register_cipher(&c) != want ||
            register_hash(&h) != want || register_prng(&r) != want) return 1;
    }
    if (ltc_mp.name || !ltc_ecc_is_valid_idx(0) || ltc_ecc_is_valid_idx(1) ||
        ltc_ecc_sets[0].size != 28 || ltc_ecc_sets[1].size != 0) return 2;
    for (int i = 0; i < PRIME_SIZE; ++i)
        printf("%lu ", (unsigned long)ltm_prime_tab[i]);
    putchar('\n');
    puts(mp_s_rmap);
    puts(ltc_ecc_sets[0].prime); puts(ltc_ecc_sets[0].B);
    puts(ltc_ecc_sets[0].order); puts(ltc_ecc_sets[0].Gx);
    puts(ltc_ecc_sets[0].Gy);
    return 0;
}
'''


class DesktopLinkDataTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "C compiler unavailable")
    def test_native_consumer(self):
        self.assertTrue(TOM.is_dir(), "set D3_DECOMP_DIR to the decomp checkout")
        lib = TOM / "libtomcrypt"
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp) / "probe.c", Path(tmp) / "probe"
            src.write_text(PROBE)
            registrars = [lib / "src/misc/crypt" / ("crypt_register_" + k + ".c")
                          for k in ("cipher", "hash", "prng")]
            subprocess.run(["cc", "-D_FORTIFY_SOURCE=0", "-DARGTYPE=3", "-std=c11",
                            "-I", lib / "upstream-headers", "-I", TOM / "libtommath",
                            ROOT / "src/desktop/link_data.c", *registrars,
                            lib / "src/pk/ecc/ltc_ecc_is_valid_idx.c", src, "-o", exe],
                           check=True)
            primes, alphabet, *params = subprocess.check_output([exe], text=True).splitlines()
        expected = [n for n in range(2, 1620) if all(n % d for d in range(2, math.isqrt(n) + 1))]
        self.assertEqual(list(map(int, primes.split())), expected)
        self.assertEqual(alphabet, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz+/")
        def decode(value):
            out = 0
            for digit in value:
                out = out * 64 + alphabet.index(digit)
            return out
        p, b, n, x, y = map(decode, params)
        self.assertEqual(p, 2**224 - 2**96 + 1)
        # SEC 2, secp224r1, public domain parameters in hexadecimal.
        self.assertEqual(b, int("B4050A850C04B3ABF54132565044B0B7D7BFD8BA270B39432355FFB4", 16))
        self.assertEqual(n, int("FFFFFFFFFFFFFFFFFFFFFFFFFFFF16A2E0B8F03E13DD29455C5C2A3D", 16))
        self.assertEqual(x, int("B70E0CBD6BB4BF7F321390B94A03C1D356C21122343280D6115C1D21", 16))
        self.assertEqual(y, int("BD376388B5F723FB4C22DFE6CD4375A05A07476444D5819985007E34", 16))
        self.assertEqual((y*y - x*x*x + 3*x - b) % p, 0)


if __name__ == "__main__":
    unittest.main()

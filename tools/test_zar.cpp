// Checks the game's .zar reader (src/host/zar.cpp, issue #50) against a folder holding the same
// files: every file whole, then pieces from four threads at once across block edges, then paths
// that are not in it. Make the archive from a made-up folder (no game data) with tools/ps4/zar.py's
// write(), or with Exzap's zarchive tool:
//
//   python3 -c "import sys; sys.path.insert(0, 'tools/ps4'); import zar, os; \
//       d = 'build/zar-test'; os.makedirs(d + '/CPKs', exist_ok=True); \
//       open(d + '/CPKs/a.cpk', 'wb').write(os.urandom(300000)); \
//       open(d + '/CPKs/b.cpk', 'wb').write(b'abc' * 100000); \
//       zar.write('build/zar-test.zar', {'CPKs/a.cpk': open(d + '/CPKs/a.cpk', 'rb').read(), \
//                                        'CPKs/b.cpk': open(d + '/CPKs/b.cpk', 'rb').read()})"
//   Z=build/generated/zstd-1.6.0/lib   # or toolchain/zstd/lib, or any zstd source's lib/
//   c++ -std=c++17 -O1 -g -fsanitize=address,undefined -DD3_ZAR -I src -I $Z tools/test_zar.cpp \
//       src/host/zar.cpp $Z/common/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common}.c \
//       $Z/decompress/{huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block}.c \
//       -DZSTD_DISABLE_ASM -pthread -o build/test_zar
//   ASAN_OPTIONS=detect_leaks=0 build/test_zar build/zar-test.zar build/zar-test CPKs/a.cpk CPKs/b.cpk
//
// (An opened archive is kept for the program's life, which the leak check would report.)
#include "host/zar.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

static std::vector<char> Slurp(const std::string & path)
{
    std::vector<char> out;
    if (FILE * f = fopen(path.c_str(), "rb"))
    {
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        {
            out.insert(out.end(), buf, buf + n);
        }
        fclose(f);
    }
    return out;
}

int main(int argc, char ** argv)
{
    if (argc < 4)
    {
        fprintf(stderr, "usage: test_zar ARCHIVE.zar FOLDER FILE...\n");
        return 2;
    }
    std::string archive = argv[1], folder = argv[2];
    int failures = 0;
    for (int i = 3; i < argc; i++)
    {
        std::vector<char> want = Slurp(folder + "/" + argv[i]);
        // Either slash, any case.
        std::string inside = archive + (i % 2 ? "/" : "\\") + argv[i];
        if (i % 2 == 0)
        {
            std::transform(inside.begin() + archive.size(), inside.end(), inside.begin() + archive.size(), ::toupper);
        }
        long long size = -1, stated = -1;
        void * f = d3_zar_open(inside.c_str(), &size);
        if (!f || size != static_cast<long long>(want.size()) || d3_zar_size(inside.c_str(), &stated) != 0 || stated != size)
        {
            fprintf(stderr, "FAIL %s: open (size %lld, want %zu)\n", inside.c_str(), size, want.size());
            failures++;
            continue;
        }
        std::vector<char> got(want.size() + 10);
        if (d3_zar_read(f, 0, got.data(), got.size()) != size || memcmp(got.data(), want.data(), want.size()) != 0)
        {
            fprintf(stderr, "FAIL %s: whole file\n", inside.c_str());
            failures++;
        }
        std::atomic<int> bad{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; t++)
        {
            threads.emplace_back([&, t] {
                std::vector<char> buf(100000);
                for (long long at = t * 997; at <= size; at += 4093 + t * 7919)
                {
                    long long n = d3_zar_read(f, at, buf.data(), buf.size());
                    long long expect = std::min<long long>(static_cast<long long>(buf.size()), size - at);
                    if (n != expect || memcmp(buf.data(), want.data() + at, static_cast<size_t>(n)) != 0)
                    {
                        bad++;
                    }
                }
            });
        }
        for (auto & t : threads)
        {
            t.join();
        }
        if (bad)
        {
            fprintf(stderr, "FAIL %s: %d pieces read wrong\n", inside.c_str(), bad.load());
            failures++;
        }
        d3_zar_close(f);
        printf("ok %s (%lld bytes)\n", argv[i], size);
    }
    long long size;
    if (d3_zar_open((archive + "/no/such.cpk").c_str(), &size) || d3_zar_size((archive + "/CPKs").c_str(), &size) == 0
        || d3_zar_path((folder + "/x.zarx/y").c_str()) || !d3_zar_path((archive + "/x").c_str()))
    {
        fprintf(stderr, "FAIL: a path that is not a file in the archive\n");
        failures++;
    }
    printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}

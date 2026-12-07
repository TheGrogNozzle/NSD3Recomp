// Decodes the ATRAC9 samples of PS4 sound banks (FSB5, codec 13) with the sound host's
// decoder (src/audio/atrac9_bank.cpp), for tools/compare_atrac9.py, which checks them against
// ffmpeg's decoding of the same samples. Each sample's PCM (16-bit, interleaved) is written to
// OUT/<bank index>_<sample index>.pcm. With no arguments it checks the decoder refuses bad
// input. No game files are in the repository: the banks come from your own PS4 copy.
//
//   c++ -std=c++17 -O2 -I src tools/test_atrac9_bank.cpp src/audio/atrac9_bank.cpp src/audio/libatrac9/*.c
//       -o build/test_atrac9_bank   (the .c files as C: clang++ -x c, or compile them with cc first)
//   build/test_atrac9_bank OUT bank0.fsb bank1.fsb ...
#include "audio/atrac9_bank.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

static unsigned U32(const uint8_t * p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<unsigned>(p[3]) << 24; }

static int DecodeFile(const char * path, const std::string & out, int index)
{
    FILE * f = fopen(path, "rb");
    if (!f)
    {
        fprintf(stderr, "%s: cannot open\n", path);
        return 1;
    }
    std::vector<uint8_t> d;
    uint8_t buffer[65536];
    size_t n;
    while ((n = fread(buffer, 1, sizeof buffer, f)) > 0)
    {
        d.insert(d.end(), buffer, buffer + n);
    }
    fclose(f);
    if (d.size() < 0x40 || memcmp(d.data(), "FSB5", 4) != 0)
    {
        fprintf(stderr, "%s: not an FSB5 bank\n", path);
        return 1;
    }
    unsigned version = U32(&d[4]), count = U32(&d[8]), headers = U32(&d[12]), names = U32(&d[16]), dataSize = U32(&d[20]),
             codec = U32(&d[24]);
    unsigned base = version == 0 ? 0x40 : 0x3c, dataStart = base + headers + names;
    if (codec != 13 || dataStart > d.size())
    {
        fprintf(stderr, "%s: codec %u, not ATRAC9\n", path, codec);
        return 1;
    }
    struct Entry { unsigned offset, frames; int channels; bool config; unsigned char at9[4]; };
    static const int kChannels[4] = {1, 2, 6, 8};
    std::vector<Entry> entries;
    unsigned at = base;
    for (unsigned i = 0; i < count; i++)
    {
        unsigned a = U32(&d[at]), b = U32(&d[at + 4]);
        at += 8;
        Entry e = {(((b & 3) << 25) | (a >> 7)) << 5, b >> 2, kChannels[(a >> 5) & 3], false, {}};
        bool more = a & 1;
        while (more)
        {
            unsigned chunk = U32(&d[at]), length = (chunk >> 1) & 0xffffff, kind = chunk >> 25;
            at += 4;
            more = chunk & 1;
            if (kind == 1) e.channels = d[at];
            if (kind == 9 && length >= 8) { e.config = true; memcpy(e.at9, &d[at + 4], 4); }
            at += length;
        }
        entries.push_back(e);
    }
    int failed = 0;
    for (unsigned i = 0; i < count; i++)
    {
        unsigned end = i + 1 < count ? entries[i + 1].offset : dataSize;
        int16_t * pcm = nullptr;
        unsigned frames = 0;
        if (!entries[i].config || !d3_atrac9_decode(&d[dataStart + entries[i].offset], end - entries[i].offset, entries[i].channels,
                                                    entries[i].at9, entries[i].frames, malloc, free, &pcm, &frames))
        {
            fprintf(stderr, "%s: sample %u did not decode\n", path, i);
            failed++;
            continue;
        }
        std::string name = out + "/" + std::to_string(index) + "_" + std::to_string(i) + ".pcm";
        FILE * o = fopen(name.c_str(), "wb");
        if (o)
        {
            fwrite(pcm, 2, static_cast<size_t>(frames) * entries[i].channels, o);
            fclose(o);
        }
        free(pcm);
    }
    return failed ? 1 : 0;
}

int main(int argc, char ** argv)
{
    if (argc < 3)
    {
        // No banks: the decoder refuses what it cannot decode, without reading past the data.
        unsigned char bad[4] = {0, 0, 0, 0};
        uint8_t data[64] = {};
        int16_t * pcm = nullptr;
        unsigned frames = 0;
        bool made = d3_atrac9_decode(data, sizeof data, 2, bad, 0, malloc, free, &pcm, &frames);
        printf("bad configuration refused: %s\n", made ? "NO" : "yes");
        return made ? 1 : 0;
    }
    int failed = 0;
    for (int i = 2; i < argc; i++)
    {
        failed += DecodeFile(argv[i], argv[1], i - 2);
    }
    printf("%d bank%s, %d with a sample that did not decode\n", argc - 2, argc == 3 ? "" : "s", failed);
    return failed ? 1 : 0;
}

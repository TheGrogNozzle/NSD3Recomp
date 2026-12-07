// The PS4's sound banks hold ATRAC9 (FSB5 codec 13). The game reads them from the PS4's own
// archives and the sound host (src/audio/fmod_host.cpp) decodes each sample as it is created,
// with LibAtrac9 (src/audio/libatrac9), so the setup no longer converts the banks.
//
// The decoder gives 256 samples before the sound starts (ATRAC9's encoder delay), which the
// bank's frame counts and loop points leave out, so they are skipped; the sound is then cut to
// its frame count. tools/ps4/ps4pack.py did the same with ffmpeg (at9_trim) when the setup
// converted the banks.
#include "atrac9_bank.h"

#include "libatrac9/libatrac9.h"

#include <string.h>

namespace {
const unsigned kDelay = 256;
}

bool d3_atrac9_decode(const uint8_t * data, unsigned size, int channels, const unsigned char config[4], unsigned frames,
                      void * (*alloc)(size_t), void (*release)(void *), int16_t ** pcm, unsigned * pcmFrames)
{
    void * decoder = Atrac9GetHandle();
    if (!decoder)
    {
        return false;
    }
    Atrac9CodecInfo info;
    unsigned char setup[4];
    memcpy(setup, config, 4);
    if (Atrac9InitDecoder(decoder, setup) != 0 || Atrac9GetCodecInfo(decoder, &info) != 0 || info.channels != channels ||
        info.channels < 1 || info.channels > 2 || info.superframeSize <= 0 || info.frameSamples <= 0 ||
        info.framesInSuperframe <= 0)
    {
        Atrac9ReleaseHandle(decoder);
        return false;
    }
    unsigned superframeSize = static_cast<unsigned>(info.superframeSize);
    unsigned frameSamples = static_cast<unsigned>(info.frameSamples);
    unsigned superframes = size / superframeSize;
    unsigned decodable = superframes * frameSamples * static_cast<unsigned>(info.framesInSuperframe);
    unsigned total = decodable > kDelay ? decodable - kDelay : 0;
    if (frames && frames < total)
    {
        total = frames;
    }
    if (!total)
    {
        Atrac9ReleaseHandle(decoder);
        return false;
    }
    int16_t * out = static_cast<int16_t *>(alloc(static_cast<size_t>(total) * channels * sizeof(int16_t)));
    int16_t * block = static_cast<int16_t *>(alloc(static_cast<size_t>(frameSamples) * channels * sizeof(int16_t)));
    // Each superframe is copied out with a few bytes to spare: the decoder's bit reader reads
    // up to three bytes past the bits it takes.
    uint8_t * bytes = static_cast<uint8_t *>(alloc(superframeSize + 8));
    unsigned decoded = 0;       // samples the decoder gave, the delay included
    unsigned written = 0;
    bool ok = out && block && bytes;
    if (bytes)
    {
        memset(bytes + superframeSize, 0, 8);
    }
    for (unsigned i = 0; ok && i < superframes && written < total; i++)
    {
        memcpy(bytes, data + static_cast<size_t>(i) * superframeSize, superframeSize);
        // A superframe is its frames one after another; each Decode call takes one frame.
        unsigned at = 0;
        for (int f = 0; f < info.framesInSuperframe && written < total; f++)
        {
            int used = 0;
            if (at >= superframeSize || Atrac9Decode(decoder, bytes + at, block, &used) != 0 || used <= 0)
            {
                ok = false;
                break;
            }
            at += static_cast<unsigned>(used);
            unsigned skip = decoded < kDelay ? kDelay - decoded : 0;
            decoded += frameSamples;
            if (skip >= frameSamples)
            {
                continue;
            }
            unsigned take = frameSamples - skip;
            if (take > total - written)
            {
                take = total - written;
            }
            memcpy(out + static_cast<size_t>(written) * channels, block + static_cast<size_t>(skip) * channels,
                   static_cast<size_t>(take) * channels * sizeof(int16_t));
            written += take;
        }
    }
    if (bytes)
    {
        release(bytes);
    }
    if (block)
    {
        release(block);
    }
    Atrac9ReleaseHandle(decoder);
    if (!ok || !written)
    {
        if (out)
        {
            release(out);
        }
        return false;
    }
    *pcm = out;
    *pcmFrames = written;
    return true;
}

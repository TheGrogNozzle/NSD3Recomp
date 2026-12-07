// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic FSB5 cases through the actual host mixer. No game or audio device.
#include "Contrib/Contrib/fmodstudiosrc11005/lowlevel_api/src/fmod.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

static void (*mix_for_test)(float *, int);
extern "C" int d3_audio_start(int, void (*mix)(float *, int))
{
    mix_for_test = mix;
    return 1;
}
extern "C" void d3_at_quit(void (*)(void)) {}   // the game's close (src/nn/oe/oe.cpp); none here

static void put(std::uint8_t * out, std::uint32_t value)
{
    for (unsigned offset = 0; offset != 4; ++offset)
        out[offset] = (value >> (8 * offset)) & 0xff;
}

static FMOD_SOUND * make_sound(FMOD_SYSTEM * system, unsigned codec)
{
    std::uint8_t data[0x54] = {'F', 'S', 'B', '5'};
    put(data + 4, 1);       // version 1, header ends at 0x3c
    put(data + 8, 1);       // one sample
    put(data + 12, 16);     // sample header and one chunk
    put(data + 20, 8);      // four samples, mono, 16 bits
    put(data + 24, codec);
    put(data + 0x3c, (9u << 1) | 1u);  // 48 kHz, has a chunk
    put(data + 0x40, 4u << 2);         // four frames
    put(data + 0x44, (11u << 25) | (4u << 1)); // deliberately unknown Vorbis setup
    put(data + 0x48, 31337);
    put(data + 0x4c, 0xe0002000);     // +8192, -8192
    put(data + 0x50, 0xc0004000);     // +16384, -16384
    FMOD_CREATESOUNDEXINFO info{};
    info.cbsize = sizeof(info);
    info.length = sizeof(data);
    FMOD_SOUND * sound = nullptr;
    FMOD_System_CreateSound(system, reinterpret_cast<const char *>(data), FMOD_OPENMEMORY, &info, &sound);
    return sound;
}

int main()
{
    FMOD_SYSTEM * system = nullptr;
    if (FMOD_System_Create(&system) != FMOD_OK || FMOD_System_Init(system, 4, 0, nullptr) != FMOD_OK || !mix_for_test)
        return 1;
    FMOD_SOUND * pcm = make_sound(system, 2);
    FMOD_SOUND * vorbis = make_sound(system, 15);
    unsigned pcm_frames = 0, vorbis_frames = 1;
    FMOD_Sound_GetLength(pcm, &pcm_frames, FMOD_TIMEUNIT_PCM);
    FMOD_Sound_GetLength(vorbis, &vorbis_frames, FMOD_TIMEUNIT_PCM);
    if (pcm_frames != 4 || vorbis_frames != 0)
        return 2;
    FMOD_CHANNEL * channel = nullptr;
    if (FMOD_System_PlaySound(system, pcm, nullptr, false, &channel) != FMOD_OK)
        return 3;
    float mixed[8]{};
    mix_for_test(mixed, 4);
    for (unsigned i = 0; i != 4; ++i)
    {
        const float expected[] = {0.25f, -0.25f, 0.5f, -0.5f};
        if (std::abs(mixed[2 * i] - expected[i]) > 0.001f || std::abs(mixed[2 * i + 1] - expected[i]) > 0.001f)
        {
            std::fprintf(stderr, "unexpected mixed sample %u: %.4f / %.4f\n", i, mixed[2 * i], mixed[2 * i + 1]);
            return 4;
        }
    }
    FMOD_Sound_Release(pcm);
    FMOD_Sound_Release(vorbis);
    FMOD_System_Release(system);
    std::puts("PCM bank rendered four synthetic samples; the unknown Vorbis setup stayed silent.");
}

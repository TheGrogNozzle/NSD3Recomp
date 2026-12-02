// Checks that a streamed sound (src/audio/fmod_host.cpp, FMOD_CREATESTREAM) plays the same
// samples as the same file decoded whole, through a loop and after a jump back.
//
// It links the built sound object, and needs an Ogg Vorbis file of the game's (a loose
// copy, for example); nothing of the game's is in the repository.
//
//   c++ -std=c++17 -O2 tools/test_sound_stream.cpp build/macos-277/generated/sound.o -o build/test_sound_stream
//   build/test_sound_stream /path/to/music.ogg
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
typedef struct FMOD_SYSTEM FMOD_SYSTEM;
typedef struct FMOD_SOUND FMOD_SOUND;
typedef struct FMOD_CHANNEL FMOD_CHANNEL;
typedef struct FMOD_CHANNELGROUP FMOD_CHANNELGROUP;
int FMOD_System_Create(FMOD_SYSTEM ** system);
int FMOD_System_Init(FMOD_SYSTEM * system, int channels, unsigned flags, void * extra);
int FMOD_System_CreateSound(FMOD_SYSTEM * system, const char * name, unsigned mode, void * info, FMOD_SOUND ** sound);
int FMOD_System_PlaySound(FMOD_SYSTEM * system, FMOD_SOUND * sound, FMOD_CHANNELGROUP * group, int paused, FMOD_CHANNEL ** channel);
int FMOD_Sound_GetLength(FMOD_SOUND * sound, unsigned * length, unsigned unit);
int FMOD_Sound_Release(FMOD_SOUND * sound);
int FMOD_Channel_SetPosition(FMOD_CHANNEL * channel, unsigned position, unsigned unit);
int FMOD_Channel_Stop(FMOD_CHANNEL * channel);
void d3_sound_set_loose_lookup(const char * (*lookup)(const char *));

// What the sound object needs from the rest of the program.
struct D3VorbisSetup { unsigned id, size; const unsigned char * data; };
extern const D3VorbisSetup d3_vorbis_setups[1] = {};
extern const unsigned d3_vorbis_setup_count = 0;
static void (*g_mix)(float *, int);
int d3_audio_start(int, void (*mix)(float *, int))
{
    g_mix = mix;
    return 1;
}
}

namespace {

const unsigned kLoopNormal = 0x2, kTwoD = 0x8, kCreateStream = 0x80, kPcmFrames = 2;
const char * g_path;

const char * Lookup(const char *) { return g_path; }

// Plays <sound>, jumping back to frame <jumpTo> when <jumpAt> output frames have played (if
// jumpAt), and returns <frames> output frames.
float * Play(FMOD_SYSTEM * system, FMOD_SOUND * sound, int frames, int jumpAt, unsigned jumpTo)
{
    FMOD_CHANNEL * channel = nullptr;
    FMOD_System_PlaySound(system, sound, nullptr, 0, &channel);
    float * out = static_cast<float *>(calloc(static_cast<size_t>(frames) * 2, sizeof(float)));
    for (int done = 0; done < frames; done += 1000)
    {
        if (jumpAt && done == jumpAt)
        {
            FMOD_Channel_SetPosition(channel, jumpTo, kPcmFrames);
        }
        g_mix(out + done * 2, frames - done < 1000 ? frames - done : 1000);
    }
    FMOD_Channel_Stop(channel);
    return out;
}

}  // namespace

int main(int argc, char ** argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: %s file.ogg\n", argv[0]);
        return 2;
    }
    g_path = argv[1];
    d3_sound_set_loose_lookup(Lookup);
    FMOD_SYSTEM * system;
    FMOD_System_Create(&system);
    FMOD_System_Init(system, 128, 0, nullptr);
    FMOD_SOUND * whole = nullptr, * streamed = nullptr;
    FMOD_System_CreateSound(system, "0:music.ogg", kLoopNormal | kTwoD, nullptr, &whole);
    FMOD_System_CreateSound(system, "0:music.ogg", kLoopNormal | kTwoD | kCreateStream, nullptr, &streamed);
    unsigned lengthWhole = 0, lengthStreamed = 0;
    FMOD_Sound_GetLength(whole, &lengthWhole, kPcmFrames);
    FMOD_Sound_GetLength(streamed, &lengthStreamed, kPcmFrames);
    printf("length: whole %u frames, streamed %u frames\n", lengthWhole, lengthStreamed);
    int failures = lengthWhole == 0 || lengthStreamed != lengthWhole;

    // Played at the file's own rate, so a little over one loop for the first case.
    struct Case { const char * name; int frames, jumpAt; unsigned jumpTo; } cases[] = {
        {"through the loop", static_cast<int>(lengthWhole + lengthWhole / 4), 0, 0},
        {"jump back", 200000, 100000, 5000},
    };
    for (const Case & k : cases)
    {
        float * a = Play(system, whole, k.frames, k.jumpAt, k.jumpTo);
        float * b = Play(system, streamed, k.frames, k.jumpAt, k.jumpTo);
        double worst = 0, energy = 0;
        for (int i = 0; i < k.frames * 2; i++)
        {
            worst = fabs(a[i] - b[i]) > worst ? fabs(a[i] - b[i]) : worst;
            energy += a[i] * a[i];
        }
        bool ok = worst < 1e-6 && energy > 0;
        printf("%s %s: largest difference %g, level %.3f\n", ok ? "ok  " : "FAIL", k.name, worst, sqrt(energy / (k.frames * 2)));
        failures += ok ? 0 : 1;
        free(a);
        free(b);
    }
    FMOD_Sound_Release(whole);
    FMOD_Sound_Release(streamed);
    printf("%d failed\n", failures);
    return failures != 0;
}

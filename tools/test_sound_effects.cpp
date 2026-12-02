// Checks the mixer's effects (src/audio/sound_effects.cpp) on their own: the reverb's
// level and decay time, and that every effect stays finite and quiet down after its input.
//
//   c++ -std=c++17 -O2 -I src tools/test_sound_effects.cpp src/audio/sound_effects.cpp -o build/test_sound_effects
//   build/test_sound_effects
#include "audio/sound_effects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

const float kRate = 48000.0f;
int g_failures;

void Check(bool ok, const char * what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_failures += ok ? 0 : 1;
}

// The time for the impulse response's remaining energy to fall 60 dB, from its level 20 dB down
// to 40 dB down (a T20 measurement, times three).
float DecaySeconds(const float * response, int frames)
{
    double * tail = static_cast<double *>(calloc(frames + 1, sizeof(double)));
    for (int i = frames - 1; i >= 0; i--)
    {
        tail[i] = tail[i + 1] + response[i * 2] * response[i * 2] + response[i * 2 + 1] * response[i * 2 + 1];
    }
    int a = -1, b = -1;
    for (int i = 0; i < frames; i++)
    {
        double db = 10 * log10(tail[i] / tail[0] + 1e-30);
        if (a < 0 && db <= -20) a = i;
        if (b < 0 && db <= -40) b = i;
    }
    free(tail);
    return a >= 0 && b > a ? 3.0f * (b - a) / kRate : -1.0f;
}

void TestReverb(const char * name, d3fx::ReverbParams p)
{
    int frames = static_cast<int>(kRate * 8);
    float * in = static_cast<float *>(calloc(frames * 2, sizeof(float)));
    float * out = static_cast<float *>(calloc(frames * 2, sizeof(float)));
    in[0] = in[1] = 1.0f;
    d3fx::Reverb r;
    // Level before the HighCut filter, which takes away high frequencies on purpose.
    float highCut = p.highCut;
    p.wetLevel = 0;
    p.highCut = 20000;
    r.Set(p, kRate);
    for (int at = 0; at < frames; at += 1024)
    {
        int n = frames - at < 1024 ? frames - at : 1024;
        r.Process(in + at * 2, out + at * 2, n);
    }
    double energy = 0;
    bool finite = true;
    for (int i = 0; i < frames * 2; i++)
    {
        energy += out[i] * out[i];
        finite = finite && isfinite(out[i]);
    }
    energy /= 2;
    float decay = DecaySeconds(out, frames);
    char line[256];
    snprintf(line, sizeof(line), "%s: energy %.2f (want about 1), decay %.2f s (asked %.2f s)", name, energy,
             decay, p.decayTime / 1000.0f);
    Check(finite && energy > 0.4 && energy < 2.5 && decay > p.decayTime / 1000.0f * 0.6f && decay < p.decayTime / 1000.0f * 1.5f, line);
    (void)highCut;
    r.Free();
    free(in);
    free(out);
}

void TestEffect(const char * name, int type, const float * params, int count)
{
    d3fx::Effect e;
    e.Init(type);
    for (int i = 0; i < count; i++)
    {
        e.SetParameter(i, params[i]);
    }
    int frames = static_cast<int>(kRate * 12);
    float * buffer = static_cast<float *>(calloc(frames * 2, sizeof(float)));
    srand(1);
    for (int i = 0; i < static_cast<int>(kRate) * 2; i++)
    {
        buffer[i] = (rand() / static_cast<float>(RAND_MAX) - 0.5f) * 0.8f;
    }
    for (int at = 0; at < frames; at += 1024)
    {
        e.Process(buffer + at * 2, frames - at < 1024 ? frames - at : 1024, kRate);
    }
    bool finite = true;
    float peak = 0, last = 0;
    for (int i = 0; i < frames * 2; i++)
    {
        finite = finite && isfinite(buffer[i]);
        peak = fabsf(buffer[i]) > peak ? fabsf(buffer[i]) : peak;
        if (i >= (frames - static_cast<int>(kRate)) * 2)
        {
            last = fabsf(buffer[i]) > last ? fabsf(buffer[i]) : last;
        }
    }
    char line[256];
    snprintf(line, sizeof(line), "%s: peak %.2f, last second %.5f", name, peak, last);
    Check(finite && peak < 8.0f && peak > 0.01f && last < 0.01f, line);
    e.Free();
    free(buffer);
}

}  // namespace

int main()
{
    // FMOD's presets (fmod.h): GENERIC, STONEROOM, CAVE, CONCERTHALL, and a short room.
    TestReverb("generic", {1500, 7, 11, 5000, 83, 100, 100, 250, 0, 14500, 96, -8});
    TestReverb("stone room", {2300, 12, 17, 5000, 64, 100, 100, 250, 0, 7800, 71, -8.5f});
    TestReverb("cave", {2900, 15, 22, 5000, 100, 100, 100, 250, 0, 20000, 59, -11.3f});
    TestReverb("concert hall", {3900, 20, 29, 5000, 70, 100, 100, 250, 0, 5650, 80, -9.8f});
    TestReverb("room", {400, 2, 3, 5000, 83, 100, 100, 250, 0, 6050, 88, -9.4f});

    const float lowpass[] = {800, 4}, highpass[] = {2000, 2}, simple[] = {1200}, echo[] = {250, 60, 0, -6};
    const float flange[] = {50, 0.8f, 1.5f}, distortion[] = {0.8f}, eq[] = {1000, 1, 12}, chorus[] = {50, 0.8f, 30};
    const float compressor[] = {-20, 4, 10, 100, 6};
    const float reverb[] = {2000, 20, 40, 5000, 50, 100, 100, 250, 0, 20000, 50, -6, 0};
    TestEffect("lowpass", 3, lowpass, 2);
    TestEffect("highpass", 5, highpass, 2);
    TestEffect("lowpass simple", 20, simple, 1);
    TestEffect("echo", 6, echo, 4);
    TestEffect("flange", 8, flange, 3);
    TestEffect("distortion", 9, distortion, 1);
    TestEffect("parametric eq", 12, eq, 3);
    TestEffect("chorus", 14, chorus, 3);
    TestEffect("compressor", 18, compressor, 5);
    TestEffect("sfx reverb", 19, reverb, 13);
    printf("%d failed\n", g_failures);
    return g_failures != 0;
}

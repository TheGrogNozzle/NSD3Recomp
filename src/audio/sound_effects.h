// Effects for the software mixer (src/audio/fmod_host.cpp): a room reverb, FMOD's
// built-in effect types and the filters behind occlusion. Plain C++ on interleaved
// stereo float buffers, with no FMOD state, so that tools/test_sound_effects.cpp can
// run them on their own.
//
// These are written for this port, after what FMOD's documentation says each effect
// and parameter does. They are not FMOD's algorithms and do not sound identical.
#pragma once

namespace d3fx {

// A one-pole low-pass, 6 dB an octave.
struct OnePole {
    float a = 0, zl = 0, zr = 0;
    void SetCutoff(float hz, float rate);
    void Process(float * lr, int frames);
};

// A second-order filter (RBJ cookbook).
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z[2][2] = {};
    void SetLowpass(float hz, float q, float rate);
    void SetHighpass(float hz, float q, float rate);
    void SetPeak(float hz, float octaves, float gainDb, float rate);
    void SetLowShelf(float hz, float gainDb, float rate);
    void Process(float * lr, int frames);
};

// FMOD_REVERB_PROPERTIES, in its units: milliseconds, Hz, percent and dB.
struct ReverbParams {
    float decayTime, earlyDelay, lateDelay, hfReference, hfDecayRatio, diffusion, density,
          lowShelfFrequency, lowShelfGain, highCut, earlyLateMix, wetLevel;
};

// A room: early reflections from a tapped delay, then a late tail from eight delay lines
// fed back through a mixing matrix, losing high frequencies faster than low ones.
// The level is the same whatever the decay time, as with FMOD's: WetLevel alone sets it.
struct Reverb {
    void Set(const ReverbParams & p, float rate);
    // Adds the reverb of <in> into <out>. Cheap when nothing has been sent for a while.
    void Process(const float * in, float * out, int frames);
    void Clear();
    void Free();
    bool Ready() const { return pre != nullptr; }
    float TailEnergy(float decaySeconds, float rate);

    static const int kLines = 8, kTaps = 6, kDiffusers = 4;
    float * line[kLines] = {};
    int lineMax[kLines] = {}, len[kLines] = {}, at[kLines] = {};
    float gain[kLines] = {}, damp[kLines] = {}, lp[kLines] = {};
    float * pre = nullptr;
    int preSize = 0, preAt = 0;
    int tap[kTaps] = {};
    float tapLeft[kTaps] = {}, tapRight[kTaps] = {};
    int lateTap = 0;
    float * diffuser[kDiffusers] = {};
    int diffuserLen[kDiffusers] = {}, diffuserAt[kDiffusers] = {};
    float diffuserGain = 0;
    float early = 0, late = 0, wet = 0;
    Biquad shelf;
    OnePole cut;
    int quiet = 0;              // frames since anything was sent
};

// One of FMOD's built-in effects (FMOD_DSP_TYPE_*), with FMOD's parameter numbers.
struct Effect {
    void Init(int fmodType);
    void SetParameter(int index, float value);
    void Process(float * lr, int frames, float rate);
    // Forgets what it has heard (a pooled effect moving to another sound), keeping its settings.
    void Reset();
    void Free();

    int type = 0;
    float p[13] = {};
    bool changed = true;
    // state
    Biquad filter;
    OnePole simple;
    float * delay = nullptr;    // stereo
    int delaySize = 0, delayAt = 0;
    float phase = 0, envelope = 0;
    Reverb * reverb = nullptr;
};

float DbToGain(float db);

}  // namespace d3fx

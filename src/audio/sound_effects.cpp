// See sound_effects.h.
#include "sound_effects.h"

#include "../compat/d3_host_malloc.h"
#include <math.h>
#include <string.h>

namespace d3fx {

namespace {

const float kPi = 3.14159265f;

float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

float * NewBuffer(int floats)
{
    return static_cast<float *>(d3_host_calloc(static_cast<size_t>(floats > 0 ? floats : 1), sizeof(float)));
}

// The coefficient of a one-pole low-pass y += (1 - a)(x - y) whose gain at <hz> is
// <ratio> of its gain at DC (0 < ratio <= 1).
float PoleForRatio(float ratio, float hz, float rate)
{
    if (ratio >= 0.999f)
    {
        return 0.0f;
    }
    float c = cosf(2.0f * kPi * Clamp(hz, 10.0f, rate * 0.49f) / rate);
    float r2 = ratio * ratio;
    // r2 (1 - 2ac + a^2) = (1 - a)^2, solved for a in [0, 1).
    float A = r2 - 1.0f, B = 2.0f - 2.0f * r2 * c;
    float disc = B * B - 4.0f * A * A;
    if (disc < 0)
    {
        return 0.0f;
    }
    float a = (-B + sqrtf(disc)) / (2.0f * A);
    if (a < 0.0f || a >= 1.0f)
    {
        a = (-B - sqrtf(disc)) / (2.0f * A);
    }
    return Clamp(a, 0.0f, 0.98f);
}

}  // namespace

float DbToGain(float db) { return db <= -80.0f ? 0.0f : powf(10.0f, db / 20.0f); }

// ---- filters ----

void OnePole::SetCutoff(float hz, float rate)
{
    hz = Clamp(hz, 10.0f, rate * 0.49f);
    a = expf(-2.0f * kPi * hz / rate);
}

void OnePole::Process(float * lr, int frames)
{
    float b = 1.0f - a;
    for (int i = 0; i < frames; i++)
    {
        zl += b * (lr[i * 2] - zl);
        zr += b * (lr[i * 2 + 1] - zr);
        lr[i * 2] = zl;
        lr[i * 2 + 1] = zr;
    }
}

namespace {
void Normalise(Biquad & f, float a0, float b0, float b1, float b2, float a1, float a2)
{
    f.b0 = b0 / a0;
    f.b1 = b1 / a0;
    f.b2 = b2 / a0;
    f.a1 = a1 / a0;
    f.a2 = a2 / a0;
}
}  // namespace

void Biquad::SetLowpass(float hz, float q, float rate)
{
    float w = 2.0f * kPi * Clamp(hz, 10.0f, rate * 0.49f) / rate, alpha = sinf(w) / (2.0f * Clamp(q, 0.1f, 20.0f)), c = cosf(w);
    Normalise(*this, 1 + alpha, (1 - c) / 2, 1 - c, (1 - c) / 2, -2 * c, 1 - alpha);
}

void Biquad::SetHighpass(float hz, float q, float rate)
{
    float w = 2.0f * kPi * Clamp(hz, 10.0f, rate * 0.49f) / rate, alpha = sinf(w) / (2.0f * Clamp(q, 0.1f, 20.0f)), c = cosf(w);
    Normalise(*this, 1 + alpha, (1 + c) / 2, -(1 + c), (1 + c) / 2, -2 * c, 1 - alpha);
}

void Biquad::SetPeak(float hz, float octaves, float gainDb, float rate)
{
    float w = 2.0f * kPi * Clamp(hz, 20.0f, rate * 0.49f) / rate, s = sinf(w), c = cosf(w);
    float alpha = s * sinhf(logf(2.0f) / 2.0f * Clamp(octaves, 0.1f, 5.0f) * w / s);
    float A = powf(10.0f, gainDb / 40.0f);
    Normalise(*this, 1 + alpha / A, 1 + alpha * A, -2 * c, 1 - alpha * A, -2 * c, 1 - alpha / A);
}

void Biquad::SetLowShelf(float hz, float gainDb, float rate)
{
    float w = 2.0f * kPi * Clamp(hz, 20.0f, rate * 0.49f) / rate, s = sinf(w), c = cosf(w);
    float A = powf(10.0f, gainDb / 40.0f), alpha = s / 2.0f * sqrtf(2.0f), k = 2.0f * sqrtf(A) * alpha;
    Normalise(*this, (A + 1) + (A - 1) * c + k, A * ((A + 1) - (A - 1) * c + k), 2 * A * ((A - 1) - (A + 1) * c),
              A * ((A + 1) - (A - 1) * c - k), -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - k);
}

void Biquad::Process(float * lr, int frames)
{
    for (int ch = 0; ch < 2; ch++)
    {
        float z1 = z[ch][0], z2 = z[ch][1];
        for (int i = 0; i < frames; i++)
        {
            float x = lr[i * 2 + ch];
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            lr[i * 2 + ch] = y;
        }
        // Denormals and blow-ups stop here rather than in the mix.
        z[ch][0] = fabsf(z1) < 1e-20f || !(fabsf(z1) < 1e6f) ? 0.0f : z1;
        z[ch][1] = fabsf(z2) < 1e-20f || !(fabsf(z2) < 1e6f) ? 0.0f : z2;
    }
}

// ---- the room reverb ----

namespace {
// Delay line lengths at 48 kHz, mutually prime, about 23 to 41 ms.
const int kLineLengths[Reverb::kLines] = {1123, 1291, 1429, 1543, 1663, 1777, 1879, 1987};
const int kDiffuserLengths[Reverb::kDiffusers] = {142, 107, 379, 277};
// Early reflections after EarlyDelay: when (ms), and how loud on each side.
const float kTapMs[Reverb::kTaps] = {0.0f, 4.3f, 9.1f, 14.7f, 21.3f, 28.9f};
const float kTapLeft[Reverb::kTaps] = {0.84f, 0.32f, 0.59f, 0.28f, 0.42f, 0.17f};
const float kTapRight[Reverb::kTaps] = {0.30f, 0.70f, 0.25f, 0.50f, 0.20f, 0.35f};
// EarlyDelay goes to 300 ms, LateDelay to 100 ms, and the taps take 30 more.
const float kPreDelaySeconds = 0.45f;
}  // namespace

// The energy on one side of the tail for a unit impulse: a quarter of a second of it run
// through a scratch copy of this reverb, and the rest added from the decay time (60 dB over
// the decay, which overstates high frequencies a little).
float Reverb::TailEnergy(float decaySeconds, float rate)
{
    Reverb probe = *this;
    probe.pre = NewBuffer(preSize * 2);
    for (int i = 0; i < kLines; i++)
    {
        probe.line[i] = NewBuffer(lineMax[i]);
        probe.lp[i] = 0;
    }
    for (int i = 0; i < kDiffusers; i++)
    {
        probe.diffuser[i] = NewBuffer(diffuserLen[i]);
    }
    probe.preAt = 0;
    probe.lateTap = 0;          // the tail alone: its pre-delay would only move it later
    probe.early = 0;
    probe.late = 1;
    probe.wet = 1;
    probe.quiet = 0;
    probe.shelf = Biquad();
    probe.cut = OnePole();
    const int kBlock = 512;
    int frames = static_cast<int>(rate * 0.25f) / kBlock * kBlock;
    float in[kBlock * 2] = {}, out[kBlock * 2];
    double energy = 0;
    for (int done = 0; done < frames; done += kBlock)
    {
        in[0] = in[1] = done == 0 ? 1.0f : 0.0f;
        memset(out, 0, sizeof(out));
        probe.Process(in, out, kBlock);
        for (int f = 0; f < kBlock; f++)
        {
            energy += static_cast<double>(out[f * 2]) * out[f * 2] + static_cast<double>(out[f * 2 + 1]) * out[f * 2 + 1];
        }
    }
    probe.Free();
    double remaining = pow(10.0, -6.0 * (frames / rate) / decaySeconds);
    energy = energy / 2 / (1.0 - remaining);
    return static_cast<float>(energy > 0.01 ? energy : 0.01);
}

void Reverb::Set(const ReverbParams & p, float rate)
{
    float scale = rate / 48000.0f;
    if (!pre)
    {
        preSize = static_cast<int>(kPreDelaySeconds * rate) + 1;
        pre = NewBuffer(preSize * 2);
        for (int i = 0; i < kLines; i++)
        {
            lineMax[i] = static_cast<int>(kLineLengths[i] * scale * 1.0f) + 2;
            line[i] = NewBuffer(lineMax[i]);
        }
        for (int i = 0; i < kDiffusers; i++)
        {
            diffuserLen[i] = static_cast<int>(kDiffuserLengths[i] * scale) + 1;
            diffuser[i] = NewBuffer(diffuserLen[i]);
        }
    }
    float decay = Clamp(p.decayTime, 100.0f, 20000.0f) / 1000.0f;
    float hfRatio = Clamp(p.hfDecayRatio, 10.0f, 100.0f) / 100.0f;
    // Density shortens the lines a little: sparser echoes in a less dense room.
    float density = 0.6f + 0.4f * Clamp(p.density, 0.0f, 100.0f) / 100.0f;
    float energy = 0;
    for (int i = 0; i < kLines; i++)
    {
        len[i] = static_cast<int>(kLineLengths[i] * scale * density);
        len[i] = len[i] < 16 ? 16 : len[i] > lineMax[i] ? lineMax[i] : len[i];
        at[i] %= len[i];
        // Down 60 dB over the decay time, and over decay x HFDecayRatio at HFReference.
        float seconds = len[i] / rate;
        gain[i] = powf(10.0f, -3.0f * seconds / decay);
        float hfGain = powf(10.0f, -3.0f * seconds / (decay * hfRatio));
        damp[i] = PoleForRatio(hfGain / gain[i], Clamp(p.hfReference, 20.0f, 20000.0f), rate);
    }
    energy = TailEnergy(decay, rate);
    diffuserGain = 0.65f * Clamp(p.diffusion, 0.0f, 100.0f) / 100.0f;
    int earlyAt = static_cast<int>(Clamp(p.earlyDelay, 0.0f, 300.0f) / 1000.0f * rate);
    float tapEnergyLeft = 0, tapEnergyRight = 0;
    for (int i = 0; i < kTaps; i++)
    {
        tap[i] = earlyAt + static_cast<int>(kTapMs[i] / 1000.0f * rate);
        tapLeft[i] = kTapLeft[i];
        tapRight[i] = kTapRight[i];
        tapEnergyLeft += kTapLeft[i] * kTapLeft[i];
        tapEnergyRight += kTapRight[i] * kTapRight[i];
    }
    for (int i = 0; i < kTaps; i++)
    {
        tapLeft[i] /= sqrtf(tapEnergyLeft);
        tapRight[i] /= sqrtf(tapEnergyRight);
    }
    lateTap = earlyAt + static_cast<int>(Clamp(p.lateDelay, 0.0f, 100.0f) / 1000.0f * rate);
    if (lateTap >= preSize)
    {
        lateTap = preSize - 1;
    }
    // Scale the tail back to the energy of the impulse that made it, so that WetLevel alone
    // sets the level, as FMOD's does.
    float mix = Clamp(p.earlyLateMix, 0.0f, 100.0f) / 100.0f;
    early = sqrtf(1.0f - mix);
    late = sqrtf(mix / (energy > 1e-6f ? energy : 1e-6f));
    wet = DbToGain(p.wetLevel);
    shelf.SetLowShelf(Clamp(p.lowShelfFrequency, 20.0f, 1000.0f), Clamp(p.lowShelfGain, -36.0f, 12.0f), rate);
    cut.SetCutoff(Clamp(p.highCut, 20.0f, 20000.0f), rate);
}

void Reverb::Clear()
{
    if (!pre)
    {
        return;
    }
    memset(pre, 0, sizeof(float) * preSize * 2);
    for (int i = 0; i < kLines; i++)
    {
        memset(line[i], 0, sizeof(float) * lineMax[i]);
        lp[i] = 0;
    }
    for (int i = 0; i < kDiffusers; i++)
    {
        memset(diffuser[i], 0, sizeof(float) * diffuserLen[i]);
    }
    shelf.z[0][0] = shelf.z[0][1] = shelf.z[1][0] = shelf.z[1][1] = 0;
    cut.zl = cut.zr = 0;
}

void Reverb::Free()
{
    d3_host_free(pre);
    for (int i = 0; i < kLines; i++)
    {
        d3_host_free(line[i]);
    }
    for (int i = 0; i < kDiffusers; i++)
    {
        d3_host_free(diffuser[i]);
    }
    *this = Reverb();
}

void Reverb::Process(const float * in, float * out, int frames)
{
    if (!pre || wet <= 0.0f)
    {
        return;
    }
    bool any = false;
    for (int i = 0; i < frames * 2 && !any; i++)
    {
        any = in[i] != 0.0f;
    }
    // Five seconds after the last sound sent, the tail has died away (decay is at most 20 s,
    // but anything that long is sent to all the time). Stop working, and start clean.
    if (!any)
    {
        if (quiet > 48000 * 5)
        {
            return;
        }
        quiet += frames;
        if (quiet > 48000 * 5)
        {
            Clear();
            return;
        }
    }
    else
    {
        quiet = 0;
    }
    float wetBuffer[512 * 2];
    for (int done = 0; done < frames;)
    {
        int n = frames - done < 512 ? frames - done : 512;
        for (int f = 0; f < n; f++)
        {
            const float * x = in + (done + f) * 2;
            pre[preAt * 2] = x[0];
            pre[preAt * 2 + 1] = x[1];
            float el = 0, er = 0;
            for (int t = 0; t < kTaps; t++)
            {
                int k = preAt - tap[t];
                k += k < 0 ? preSize : 0;
                el += pre[k * 2] * tapLeft[t];
                er += pre[k * 2 + 1] * tapRight[t];
            }
            int k = preAt - lateTap;
            k += k < 0 ? preSize : 0;
            float input = (pre[k * 2] + pre[k * 2 + 1]) * 0.5f;
            if (++preAt == preSize)
            {
                preAt = 0;
            }
            // Diffusion: all-passes smear the input into a cloud before it reaches the tail.
            for (int d = 0; d < kDiffusers; d++)
            {
                float delayed = diffuser[d][diffuserAt[d]];
                float v = input + diffuserGain * delayed;
                diffuser[d][diffuserAt[d]] = v;
                input = delayed - diffuserGain * v;
                if (++diffuserAt[d] == diffuserLen[d])
                {
                    diffuserAt[d] = 0;
                }
            }
            float o[kLines], sum = 0;
            for (int i = 0; i < kLines; i++)
            {
                float v = line[i][at[i]];
                lp[i] = v + damp[i] * (lp[i] - v);
                o[i] = lp[i] * gain[i];
                sum += o[i];
            }
            sum *= 2.0f / kLines;           // Householder: o - 2/N sum(o) keeps energy
            float ll = 0, rr = 0;
            for (int i = 0; i < kLines; i++)
            {
                float sign = (i & 2) ? -1.0f : 1.0f;
                line[i][at[i]] = o[i] - sum + sign * input;
                if (++at[i] == len[i])
                {
                    at[i] = 0;
                }
                if (i & 1)
                {
                    rr += o[i] * sign;
                }
                else
                {
                    ll += o[i] * sign;
                }
            }
            wetBuffer[f * 2] = el * early + ll * late;
            wetBuffer[f * 2 + 1] = er * early + rr * late;
        }
        shelf.Process(wetBuffer, n);
        cut.Process(wetBuffer, n);
        for (int f = 0; f < n * 2; f++)
        {
            out[done * 2 + f] += wetBuffer[f] * wet;
        }
        done += n;
    }
    for (int i = 0; i < kLines; i++)
    {
        lp[i] = fabsf(lp[i]) < 1e-20f ? 0.0f : lp[i];
    }
}

// ---- FMOD's effect types ----

namespace {
enum {
    kLowpass = 3, kHighpass = 5, kEcho = 6, kFlange = 8, kDistortion = 9, kParamEq = 12, kChorus = 14,
    kCompressor = 18, kSfxReverb = 19, kLowpassSimple = 20,
};

// Room for the longest delay each effect reads, in seconds.
float DelaySeconds(int type, const float * p)
{
    switch (type)
    {
    case kEcho: return Clamp(p[0], 1.0f, 5000.0f) / 1000.0f;
    case kChorus: return 0.05f;
    case kFlange: return 0.02f;
    default: return 0.0f;
    }
}
}  // namespace

void Effect::Init(int fmodType)
{
    Free();
    type = fmodType;
    memset(p, 0, sizeof(p));
    // FMOD's defaults, which stand for every parameter the game does not set.
    switch (type)
    {
    case kLowpass: case kHighpass: p[0] = 5000; p[1] = 1; break;
    case kLowpassSimple: p[0] = 5000; break;
    case kEcho: p[0] = 500; p[1] = 50; p[2] = 0; p[3] = 0; break;
    case kFlange: p[0] = 50; p[1] = 1; p[2] = 0.1f; break;
    case kDistortion: p[0] = 0.5f; break;
    case kParamEq: p[0] = 8000; p[1] = 1; p[2] = 0; break;
    case kChorus: p[0] = 50; p[1] = 0.8f; p[2] = 3; break;
    case kCompressor: p[0] = 0; p[1] = 2.5f; p[2] = 20; p[3] = 100; p[4] = 0; break;
    case kSfxReverb:
    {
        static const float defaults[13] = {1500, 20, 40, 5000, 50, 100, 100, 250, 0, 20000, 50, -6, 0};
        memcpy(p, defaults, sizeof(defaults));
        break;
    }
    default: break;
    }
    changed = true;
}

void Effect::SetParameter(int index, float value)
{
    if (index >= 0 && index < 13 && p[index] != value)
    {
        p[index] = value;
        changed = true;
    }
}

void Effect::Reset()
{
    if (delay)
    {
        memset(delay, 0, sizeof(float) * delaySize * 2);
    }
    if (reverb)
    {
        reverb->Clear();
    }
    memset(filter.z, 0, sizeof(filter.z));
    simple.zl = simple.zr = 0;
    phase = envelope = 0;
}

void Effect::Free()
{
    d3_host_free(delay);
    delay = nullptr;
    delaySize = delayAt = 0;
    if (reverb)
    {
        reverb->Free();
        d3_host_free(reverb);
        reverb = nullptr;
    }
    filter = Biquad();
    simple = OnePole();
    phase = envelope = 0;
}

void Effect::Process(float * lr, int frames, float rate)
{
    if (changed)
    {
        changed = false;
        switch (type)
        {
        case kLowpass: filter.SetLowpass(Clamp(p[0], 10, 22000), Clamp(p[1], 1, 10), rate); break;
        case kHighpass: filter.SetHighpass(Clamp(p[0], 1, 22000), Clamp(p[1], 1, 10), rate); break;
        case kLowpassSimple: simple.SetCutoff(Clamp(p[0], 1, 22000), rate); break;
        case kParamEq: filter.SetPeak(p[0], p[1], Clamp(p[2], -30, 30), rate); break;
        case kSfxReverb:
        {
            if (!reverb)
            {
                reverb = static_cast<Reverb *>(d3_host_calloc(1, sizeof(Reverb)));
                *reverb = Reverb();
            }
            ReverbParams r = {p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11]};
            reverb->Set(r, rate);
            break;
        }
        default: break;
        }
        int need = static_cast<int>(DelaySeconds(type, p) * rate) + 2;
        if (need > 2 && need > delaySize)
        {
            float * grown = NewBuffer(need * 2);
            d3_host_free(delay);
            delay = grown;
            delaySize = need;
            delayAt = 0;
        }
    }
    switch (type)
    {
    case kLowpass: case kHighpass: case kParamEq:
        filter.Process(lr, frames);
        break;
    case kLowpassSimple:
        simple.Process(lr, frames);
        break;
    case kDistortion:
    {
        float k = Clamp(p[0], 0.0f, 0.99f);
        k = 2.0f * k / (1.0f - k);
        for (int i = 0; i < frames * 2; i++)
        {
            lr[i] = (1.0f + k) * lr[i] / (1.0f + k * fabsf(lr[i]));
        }
        break;
    }
    case kEcho:
    {
        int length = static_cast<int>(Clamp(p[0], 1.0f, 5000.0f) / 1000.0f * rate);
        length = length < 1 ? 1 : length >= delaySize ? delaySize - 1 : length;
        float feedback = Clamp(p[1], 0.0f, 100.0f) / 100.0f, dry = DbToGain(Clamp(p[2], -80, 10)), wetGain = DbToGain(Clamp(p[3], -80, 10));
        for (int i = 0; i < frames; i++)
        {
            int k = delayAt - length;
            k += k < 0 ? delaySize : 0;
            for (int ch = 0; ch < 2; ch++)
            {
                float x = lr[i * 2 + ch], d = delay[k * 2 + ch];
                delay[delayAt * 2 + ch] = x + d * feedback;
                lr[i * 2 + ch] = x * dry + d * wetGain;
            }
            if (++delayAt == delaySize)
            {
                delayAt = 0;
            }
        }
        break;
    }
    case kChorus: case kFlange:
    {
        // A delay swept by a slow sine, the two sides a quarter turn apart.
        bool chorus = type == kChorus;
        float mix = Clamp(p[0], 0.0f, 100.0f) / 100.0f;
        float rateHz = Clamp(chorus ? p[1] : p[2], 0.0f, 20.0f);
        float base = chorus ? 0.020f * rate : 0.0005f * rate;
        float sweep = chorus ? Clamp(p[2], 0.0f, 100.0f) / 100.0f * 0.025f * rate : Clamp(p[1], 0.01f, 1.0f) * 0.010f * rate;
        float step = 2.0f * kPi * rateHz / rate;
        for (int i = 0; i < frames; i++)
        {
            for (int ch = 0; ch < 2; ch++)
            {
                delay[delayAt * 2 + ch] = lr[i * 2 + ch];
                float d = base + sweep * 0.5f * (1.0f + sinf(phase + ch * kPi * 0.5f));
                float back = delayAt - d;
                back += back < 0 ? delaySize : 0;
                int k0 = static_cast<int>(back), k1 = k0 + 1 == delaySize ? 0 : k0 + 1;
                float t = back - k0;
                float v = delay[k0 * 2 + ch] * (1 - t) + delay[k1 * 2 + ch] * t;
                lr[i * 2 + ch] = lr[i * 2 + ch] * (1.0f - mix) + v * mix;
            }
            phase += step;
            phase -= phase > 2.0f * kPi ? 2.0f * kPi : 0.0f;
            if (++delayAt == delaySize)
            {
                delayAt = 0;
            }
        }
        break;
    }
    case kCompressor:
    {
        float threshold = DbToGain(Clamp(p[0], -60.0f, 0.0f)), ratio = Clamp(p[1], 1.0f, 50.0f);
        float attack = expf(-1.0f / (Clamp(p[2], 0.1f, 500.0f) / 1000.0f * rate));
        float release = expf(-1.0f / (Clamp(p[3], 10.0f, 5000.0f) / 1000.0f * rate));
        float makeup = DbToGain(Clamp(p[4], 0.0f, 30.0f));
        for (int i = 0; i < frames; i++)
        {
            float level = fabsf(lr[i * 2]) > fabsf(lr[i * 2 + 1]) ? fabsf(lr[i * 2]) : fabsf(lr[i * 2 + 1]);
            float a = level > envelope ? attack : release;
            envelope = level + a * (envelope - level);
            float g = makeup;
            if (envelope > threshold)
            {
                g *= powf(envelope / threshold, 1.0f / ratio - 1.0f);
            }
            lr[i * 2] *= g;
            lr[i * 2 + 1] *= g;
        }
        envelope = envelope < 1e-20f ? 0.0f : envelope;
        break;
    }
    case kSfxReverb:
    {
        float wetOut[512 * 2];
        float dry = DbToGain(Clamp(p[12], -80.0f, 20.0f));
        for (int done = 0; done < frames;)
        {
            int n = frames - done < 512 ? frames - done : 512;
            memset(wetOut, 0, sizeof(float) * n * 2);
            reverb->Process(lr + done * 2, wetOut, n);
            for (int i = 0; i < n * 2; i++)
            {
                lr[done * 2 + i] = lr[done * 2 + i] * dry + wetOut[i];
            }
            done += n;
        }
        break;
    }
    default:
        break;
    }
}

}  // namespace d3fx

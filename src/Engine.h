// Skipstone DSP: 16 individually editable taps, ping-pong routing, doubler.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace skip
{
constexpr int numTaps = 16;
constexpr double maxDelaySeconds = 70.0;

enum Pan { panAuto = 0, panLeft = 1, panRight = 2 };
enum DoubleTarget { dblEchoes = 0, dblDry = 1, dblBoth = 2 };

struct Settings
{
    double delaySeconds = 0.5;
    int count = 6;
    float decay = 0.65f;                     // 0..1 knob
    std::array<bool, numTaps> on {};
    std::array<float, numTaps> offsetDb {};  // per-tap trim over the decay curve
    std::array<int, numTaps> pan {};
    bool pingPong = false;
    float width = 1.0f, mix = 0.35f, outputDb = 0.0f;
    float damp = 0.25f, lowCutHz = 20.0f, highCutHz = 20000.0f;
    float drive = 0.0f, wobble = 0.0f, duck = 0.0f;
    bool doubler = false;
    float dblAmount = 0.6f, dblDetune = 0.4f, dblMs = 18.0f;
    int dblTarget = dblEchoes;
};

inline float decayFactor (float knob) { return 0.35f + 0.65f * knob; }

/** Linear gain tap k would have before its on/off switch (never above unity). */
inline float tapGain (float decayKnob, int k, float offsetDb)
{
    const float g = std::pow (decayFactor (decayKnob), (float) k) * std::pow (10.0f, offsetDb / 20.0f);
    return std::min (g, 1.0f);
}

/** Pan position -1..1. A tap's own L/R wins; global ping-pong alternates by slot
    so that switching a tap off leaves the others on their side. */
inline float tapPan (int k, int pan, bool pingPong, float width)
{
    if (pan == panLeft)  return -1.0f;
    if (pan == panRight) return 1.0f;
    if (pingPong)        return (k % 2 == 0 ? -width : width);
    return 0.0f;
}

class Doubler
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& b : buf) b.assign ((size_t) (0.1 * sr) + 8, 0.0f);
        pos = 0; p1 = 0.0; p2 = 0.37; amt = 0.0f; ms = 18.0f;
    }

    void process (float& l, float& r, float amount, float detune, float timeMs)
    {
        amt += (amount - amt) * 0.0015f;
        ms  += (timeMs - ms) * 0.0005f;
        buf[0][(size_t) pos] = l;
        buf[1][(size_t) pos] = r;

        const double depth = 0.00005 + detune * 0.0028;
        constexpr double twoPi = 6.283185307179586;
        // LFO rates chosen so the two voices never lock together
        const double d1 = (ms * 0.001 * 0.75 + depth * (1.0 + std::sin (p1 * twoPi))) * sr;
        const double d2 = (ms * 0.001 * 1.30 + depth * (1.0 + std::sin (p2 * twoPi))) * sr;
        p1 += 0.53 / sr; if (p1 >= 1.0) p1 -= 1.0;
        p2 += 0.71 / sr; if (p2 >= 1.0) p2 -= 1.0;

        if (amt > 1.0e-4f)
        {
            const float v1 = read (0, d1), v2 = read (1, d2);
            const float norm = 1.0f / (1.0f + 0.45f * amt);
            l = (l + amt * v1) * norm;
            r = (r + amt * v2) * norm;
        }
        if (++pos >= (int) buf[0].size()) pos = 0;
    }

private:
    float read (int ch, double delay) const
    {
        const auto n = (int) buf[(size_t) ch].size();
        double rp = pos - delay;
        while (rp < 0) rp += n;
        const int i = (int) rp;
        const float f = (float) (rp - i);
        const float a = buf[(size_t) ch][(size_t) (i % n)], b = buf[(size_t) ch][(size_t) ((i + 1) % n)];
        return a + (b - a) * f;
    }

    std::array<std::vector<float>, 2> buf;
    double sr = 48000.0, p1 = 0.0, p2 = 0.0;
    float amt = 0.0f, ms = 18.0f;
    int pos = 0;
};

class Engine
{
public:
    std::array<std::atomic<float>, numTaps> meters {};

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        size = (int) (maxDelaySeconds * sr) + 8;
        for (auto& b : line) b.assign ((size_t) size, 0.0f);
        wetDoubler.prepare (sr);
        dryDoubler.prepare (sr);
        reset();
    }

    void reset()
    {
        for (auto& b : line) std::fill (b.begin(), b.end(), 0.0f);
        write = 0; written = 0; primed = false;
        fade = 1.0; duckEnv = 0.0f; lfo1 = lfo2 = 0.0;
        for (auto& t : taps) t = {};
        for (auto& m : meters) m.store (0.0f);
    }

    void process (float* left, float* right, int numSamples, const Settings& s)
    {
        if (size == 0) return;

        const double target = std::max (1.0, s.delaySeconds * sr);
        const float smooth = coeff (0.012);
        const float attack = coeff (0.004), release = coeff (0.25);

        std::array<float, numTaps> gainT {}, panT {}, lpA {}, peak {};
        const float hpA = onePole (s.lowCutHz);
        for (int k = 0; k < numTaps; ++k)
        {
            gainT[(size_t) k] = (k < s.count && s.on[(size_t) k]) ? tapGain (s.decay, k, s.offsetDb[(size_t) k]) : 0.0f;
            panT[(size_t) k] = tapPan (k, s.pan[(size_t) k], s.pingPong, s.width);
            const float cut = std::max (350.0f, s.highCutHz * std::pow (1.0f - 0.4f * s.damp, (float) k));
            lpA[(size_t) k] = onePole (cut);
        }

        const float wetT = std::min (1.0f, 2.0f * s.mix);
        const float dryT = std::min (1.0f, 2.0f * (1.0f - s.mix));
        const float outT = std::pow (10.0f, s.outputDb / 20.0f);
        const float dblT = s.doubler ? s.dblAmount : 0.0f;
        const float wetDbl = s.dblTarget != dblDry ? dblT : 0.0f;
        const float dryDbl = s.dblTarget != dblEchoes ? dblT : 0.0f;
        const float driveG = 1.0f + 7.0f * s.drive;
        const float driveMix = std::min (1.0f, 4.0f * s.drive);
        const float driveNorm = 1.0f / std::sqrt (driveG);

        if (! primed)
        {
            dA = dB = target; fade = 1.0;
            wet = wetT; dry = dryT; out = outT;
            for (int k = 0; k < numTaps; ++k)
            {
                taps[(size_t) k].gain = gainT[(size_t) k];
                taps[(size_t) k].pan = panT[(size_t) k];
            }
            primed = true;
        }

        for (int n = 0; n < numSamples; ++n)
        {
            const float inL = left[n], inR = right[n];
            line[0][(size_t) write] = std::isfinite (inL) ? inL : 0.0f;
            line[1][(size_t) write] = std::isfinite (inR) ? inR : 0.0f;
            if (written < size) ++written;

            // a delay-time change crossfades between read positions (no pitch sweep)
            if (fade >= 1.0 && std::abs (target - dB) > 0.5) { dA = dB; dB = target; fade = 0.0; }
            if (fade < 1.0) fade = std::min (1.0, fade + 1.0 / (0.06 * sr));

            const double wob = s.wobble * sr * (0.0035 * (1.0 + std::sin (lfo1)) + 0.00025 * (1.0 + std::sin (lfo2)));
            lfo1 += 6.283185307179586 * 0.6 / sr; if (lfo1 > 6.283185307179586) lfo1 -= 6.283185307179586;
            lfo2 += 6.283185307179586 * 6.3 / sr; if (lfo2 > 6.283185307179586) lfo2 -= 6.283185307179586;

            float sumL = 0.0f, sumR = 0.0f;
            for (int k = 0; k < numTaps; ++k)
            {
                auto& t = taps[(size_t) k];
                t.gain += (gainT[(size_t) k] - t.gain) * smooth;
                if (t.gain < 1.0e-6f && gainT[(size_t) k] == 0.0f)
                {
                    t.gain = 0.0f;
                    t.pan = panT[(size_t) k];
                    t.lpL = t.lpR = t.hpL = t.hpR = 0.0f;
                    continue;
                }
                t.pan += (panT[(size_t) k] - t.pan) * smooth;

                const double mul = k + 1;
                float l = 0.0f, r = 0.0f;
                read (mul * dB + wob, (float) fade, l, r);
                if (fade < 1.0)
                    read (mul * dA + wob, (float) (1.0 - fade), l, r);

                t.hpL += hpA * (l - t.hpL); l -= t.hpL;
                t.hpR += hpA * (r - t.hpR); r -= t.hpR;
                t.lpL += lpA[(size_t) k] * (l - t.lpL); l = t.lpL;
                t.lpR += lpA[(size_t) k] * (r - t.lpR); r = t.lpR;

                l *= t.gain; r *= t.gain;
                const float a = std::abs (t.pan);
                if (a > 1.0e-4f)
                {
                    const float m = 0.5f * (l + r) * 1.41421356f * a;
                    l = l * (1.0f - a) + (t.pan < 0.0f ? m : 0.0f);
                    r = r * (1.0f - a) + (t.pan > 0.0f ? m : 0.0f);
                }
                sumL += l; sumR += r;
                peak[(size_t) k] = std::max (peak[(size_t) k], std::max (std::abs (l), std::abs (r)));
            }

            if (driveMix > 0.0f)
            {
                sumL += driveMix * (std::tanh (sumL * driveG) * driveNorm - sumL);
                sumR += driveMix * (std::tanh (sumR * driveG) * driveNorm - sumR);
            }

            const float level = std::max (std::abs (inL), std::abs (inR));
            duckEnv += (level - duckEnv) * (level > duckEnv ? attack : release);
            const float ducking = 1.0f / (1.0f + s.duck * duckEnv * 14.0f);

            wetDoubler.process (sumL, sumR, wetDbl, s.dblDetune, s.dblMs);
            float dL = inL, dR = inR;
            dryDoubler.process (dL, dR, dryDbl, s.dblDetune, s.dblMs);

            wet += (wetT - wet) * smooth;
            dry += (dryT - dry) * smooth;
            out += (outT - out) * smooth;
            left[n]  = (dL * dry + sumL * wet * ducking) * out;
            right[n] = (dR * dry + sumR * wet * ducking) * out;

            if (++write >= size) write = 0;
        }

        for (int k = 0; k < numTaps; ++k)
            if (peak[(size_t) k] > meters[(size_t) k].load())
                meters[(size_t) k].store (peak[(size_t) k]);
    }

private:
    struct Tap { float gain = 0, pan = 0, lpL = 0, lpR = 0, hpL = 0, hpR = 0; };

    float coeff (double seconds) const { return (float) (1.0 - std::exp (-1.0 / (seconds * sr))); }

    float onePole (float hz) const
    {
        if (hz >= 19900.0f) return 1.0f;
        return (float) (1.0 - std::exp (-6.283185307179586 * std::min ((double) hz, sr * 0.45) / sr));
    }

    void read (double delay, float g, float& l, float& r) const
    {
        if (delay > written - 1) return;    // nothing recorded that far back yet
        double rp = write - delay;
        if (rp < 0) rp += size;
        const int i = (int) rp;
        const float f = (float) (rp - i);
        const size_t a = (size_t) (i >= size ? i - size : i);
        const size_t b = (size_t) (a + 1 >= (size_t) size ? 0 : a + 1);
        l += g * (line[0][a] + (line[0][b] - line[0][a]) * f);
        r += g * (line[1][a] + (line[1][b] - line[1][a]) * f);
    }

    std::array<std::vector<float>, 2> line;
    std::array<Tap, numTaps> taps {};
    Doubler wetDoubler, dryDoubler;
    double sr = 48000.0, dA = 1.0, dB = 1.0, fade = 1.0, lfo1 = 0.0, lfo2 = 0.0;
    float wet = 0.7f, dry = 1.0f, out = 1.0f, duckEnv = 0.0f;
    int size = 0, write = 0, written = 0;
    bool primed = false;
};
}

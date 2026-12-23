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
    bool swell = false;    // echoes keep their volume and melt into a wash
    float washLength = 0.65f, washAmount = 0.7f;
    bool bounce = false;   // echoes speed up, like a stone skipping before it sinks
    bool reverse = false;  // echoes play backwards
    bool climb = false;    // every echo jumps higher...
    bool invert = false;   // ...or lower
};

inline float decayFactor (float knob) { return 0.35f + 0.65f * knob; }

/** Linear gain tap k would have before its on/off switch (never above unity). */
inline float tapGain (float decayKnob, int k, float offsetDb, bool swell = false)
{
    // swell: no decay curve, every echo at full height (its own trim still applies)
    const float curve = swell ? 1.0f : std::pow (decayFactor (decayKnob), (float) k);
    const float g = curve * std::pow (10.0f, offsetDb / 20.0f);
    return std::min (g, 1.0f);
}

/** How long the swell wash hangs (RT60), set by the LENGTH knob. */
inline float washSeconds (float knob) { return 2.0f + 12.0f * knob * knob; }

/** When echo k lands, in multiples of the delay time. */
inline double tapMultiple (int k, bool bounce)
{
    // each gap is 0.8 of the one before it
    return bounce ? (1.0 - std::pow (0.8, (double) k + 1.0)) / 0.2 : (double) k + 1.0;
}

/** CLIMB: root, fifth, octave, then keeps arpeggiating over two octaves. */
inline int climbSemitones (int k)
{
    static constexpr int steps[] = { 0, 7, 12, 19, 24 };
    return k < 5 ? steps[k] : steps[2 + (k - 2) % 3];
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

/** Lush stereo tail: allpass smear into an 8-line modulated feedback network. */
class Wash
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        static constexpr double lineMs[lines] = { 39.1, 47.3, 53.9, 61.7, 71.3, 79.9, 89.3, 101.9 };
        static constexpr double apMs[2][stages] = { { 5.3, 8.9, 14.1, 22.7 }, { 6.1, 10.3, 15.7, 24.1 } };
        for (int i = 0; i < lines; ++i)
        {
            length[i] = lineMs[i] * 0.001 * sr;
            line[i].assign ((size_t) length[i] + 256, 0.0f);
        }
        for (int c = 0; c < 2; ++c)
            for (int j = 0; j < stages; ++j)
                ap[c][j].assign ((size_t) (apMs[c][j] * 0.001 * sr) + 1, 0.0f);
        reset();
    }

    void reset()
    {
        for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f);
        for (auto& c : ap) for (auto& a : c) std::fill (a.begin(), a.end(), 0.0f);
        pos = {}; apPos = {}; lp = {}; hp = {};
        phase = 0.0;
    }

    void setDecay (float rt60)
    {
        for (int i = 0; i < lines; ++i)
            gain[i] = (float) std::pow (10.0, -3.0 * length[i] / (rt60 * sr));
    }

    void process (float inL, float inR, float& outL, float& outR)
    {
        const float in[2] = { diffuse (0, inL), diffuse (1, inR) };
        phase += 6.283185307179586 * 0.31 / sr;
        if (phase > 6.283185307179586) phase -= 6.283185307179586;

        std::array<float, lines> v {};
        float sum = 0.0f;
        const float lpA = (float) (1.0 - std::exp (-6.283185307179586 * 8500.0 / sr));
        const float hpA = (float) (1.0 - std::exp (-6.283185307179586 * 140.0 / sr));
        for (int i = 0; i < lines; ++i)
        {
            const int n = (int) line[i].size();
            // slow, out-of-step modulation: the chorus-like shimmer in the tail
            const double mod = 0.00045 * sr * (1.0 + std::sin (phase + i * 0.785398));
            double rp = pos[i] - (length[i] + mod);
            while (rp < 0) rp += n;
            const int a = (int) rp;
            const float f = (float) (rp - a);
            const float x = line[i][(size_t) a] + (line[i][(size_t) ((a + 1) % n)] - line[i][(size_t) a]) * f;
            lp[i] += lpA * (x - lp[i]);
            hp[i] += hpA * (lp[i] - hp[i]);
            v[(size_t) i] = (lp[i] - hp[i]) * gain[i];
            sum += v[(size_t) i];
        }

        outL = soften ((v[0] - v[2] + v[4] - v[6]) * 1.35f);
        outR = soften ((v[1] - v[3] + v[5] - v[7]) * 1.35f);

        const float mirror = sum * (2.0f / lines);   // Householder: energy preserving
        for (int i = 0; i < lines; ++i)
        {
            line[i][(size_t) pos[i]] = v[(size_t) i] - mirror + in[i & 1] * 0.5f;
            if (++pos[i] >= (int) line[i].size()) pos[i] = 0;
        }
    }

private:
    static constexpr int lines = 8, stages = 4;

    // transparent at normal levels, rounds off a wash that piles up under held notes
    static float soften (float x) { return x / std::sqrt (1.0f + 0.35f * x * x); }

    float diffuse (int c, float x)
    {
        for (int j = 0; j < stages; ++j)
        {
            auto& b = ap[c][j];
            const float held = b[(size_t) apPos[c][j]];
            const float y = held - 0.65f * x;
            b[(size_t) apPos[c][j]] = x + 0.65f * y;
            if (++apPos[c][j] >= (int) b.size()) apPos[c][j] = 0;
            x = y;
        }
        return x;
    }

    std::array<std::vector<float>, lines> line;
    std::array<std::array<std::vector<float>, stages>, 2> ap;
    std::array<std::array<int, stages>, 2> apPos {};
    std::array<int, lines> pos {};
    std::array<float, lines> lp {}, hp {}, gain {};
    std::array<double, lines> length {};
    double sr = 48000.0, phase = 0.0;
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
        wash.prepare (sr);
        reset();
    }

    void reset()
    {
        for (auto& b : line) std::fill (b.begin(), b.end(), 0.0f);
        write = 0; written = 0; primed = false;
        fade = 1.0; duckEnv = 0.0f; lfo1 = lfo2 = 0.0;
        revMix = 0.0f; revPhase = 0.0;
        wash.reset();
        washTail = 0;
        for (auto& t : taps) t = {};
        for (auto& m : meters) m.store (0.0f);
    }

    void process (float* left, float* right, int numSamples, const Settings& s)
    {
        if (size == 0) return;

        const double target = std::max (1.0, s.delaySeconds * sr);
        const float smooth = coeff (0.012);
        const float attack = coeff (0.004), release = coeff (0.25);

        std::array<float, numTaps> gainT {}, panT {}, lpA {}, shareT {}, peak {};
        // turning swell off lets the wash already ringing die away on its own
        const float rt60 = washSeconds (s.washLength);
        if (s.swell) washTail = (int) (rt60 * 1.3 * sr);
        const bool washing = washTail > 0;
        if (washing)
        {
            wash.setDecay (rt60);
            washTail = std::max (0, washTail - numSamples);
        }
        const float damping = s.swell ? 0.5f * s.damp : s.damp;
        // many full-volume echoes feeding a long tail would pile up: trim the send
        const float sendNorm = 1.05f / std::sqrt (std::max (1.0f, (float) s.count / 4.0f));
        const float hpA = onePole (s.lowCutHz);
        for (int k = 0; k < numTaps; ++k)
        {
            gainT[(size_t) k] = (k < s.count && s.on[(size_t) k]) ? tapGain (s.decay, k, s.offsetDb[(size_t) k], s.swell) : 0.0f;
            // the further out an echo is, the more of it dissolves into the wash
            const float far = (float) std::min (k, s.count - 1) / (float) std::max (1, s.count - 1);
            shareT[(size_t) k] = s.swell ? std::min (1.0f, (0.2f + 0.8f * far) * s.washAmount / 0.7f) : 0.0f;
            panT[(size_t) k] = tapPan (k, s.pan[(size_t) k], s.pingPong, s.width);
            const float cut = std::max (350.0f, s.highCutHz * std::pow (1.0f - 0.4f * damping, (float) k));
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
            bounceA = bounceB = s.bounce;
            revMix = s.reverse ? 1.0f : 0.0f;
            wet = wetT; dry = dryT; out = outT;
            for (int k = 0; k < numTaps; ++k)
            {
                taps[(size_t) k].gain = gainT[(size_t) k];
                taps[(size_t) k].pan = panT[(size_t) k];
                taps[(size_t) k].share = shareT[(size_t) k];
                taps[(size_t) k].shiftMix = s.climb && climbSemitones (k) != 0 ? 1.0f : 0.0f;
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
            if (fade >= 1.0 && (std::abs (target - dB) > 0.5 || s.bounce != bounceB))
            {
                dA = dB; dB = target;
                bounceA = bounceB; bounceB = s.bounce;
                fade = 0.0;
            }
            if (fade < 1.0) fade = std::min (1.0, fade + 1.0 / (0.06 * sr));

            const double wob = s.wobble * sr * (0.0035 * (1.0 + std::sin (lfo1)) + 0.00025 * (1.0 + std::sin (lfo2)));
            lfo1 += 6.283185307179586 * 0.6 / sr; if (lfo1 > 6.283185307179586) lfo1 -= 6.283185307179586;
            lfo2 += 6.283185307179586 * 6.3 / sr; if (lfo2 > 6.283185307179586) lfo2 -= 6.283185307179586;

            // reverse: two half-offset read heads running backwards over one delay period
            revMix += ((s.reverse ? 1.0f : 0.0f) - revMix) * smooth;
            const double revLen = std::clamp (dB, 0.06 * sr, 1.5 * sr);
            revPhase += 1.0 / revLen;
            if (revPhase >= 1.0) revPhase -= 1.0;
            const double revPhase2 = revPhase < 0.5 ? revPhase + 0.5 : revPhase - 0.5;
            const float revWin = s.reverse || revMix > 0.001f ? window (revPhase) : 0.0f;
            const double grain = 0.06 * sr;

            float sumL = 0.0f, sumR = 0.0f, sendL = 0.0f, sendR = 0.0f;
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

                float l = 0.0f, r = 0.0f;

                // pitch climb: the read offset sweeps, two grains cover each other's wrap
                const int semis = climbSemitones (k) * (s.invert ? -1 : 1);
                t.shiftMix += ((s.climb && semis != 0 ? 1.0f : 0.0f) - t.shiftMix) * smooth;
                const bool shifting = t.shiftMix > 0.001f;
                float shiftWin = 0.0f;
                double u2 = 0.0;
                if (shifting)
                {
                    const double ratio = std::pow (2.0, semis / 12.0);
                    // backwards heads need the sweep mirrored to land on the same pitch
                    t.shift += (s.reverse ? ratio - 1.0 : 1.0 - ratio) / grain;
                    t.shift -= std::floor (t.shift);
                    u2 = t.shift < 0.5 ? t.shift + 0.5 : t.shift - 0.5;
                    shiftWin = window (t.shift);
                }

                auto voice = [&] (double delay, float g)
                {
                    if (! shifting)
                    {
                        read (delay, g, l, r);
                        return;
                    }
                    if (t.shiftMix < 0.999f)
                        read (delay, g * (1.0f - t.shiftMix), l, r);
                    read (delay + t.shift * grain, g * t.shiftMix * shiftWin, l, r);
                    read (delay + u2 * grain, g * t.shiftMix * (1.0f - shiftWin), l, r);
                };
                auto head = [&] (double base, float g)
                {
                    if (revMix < 0.999f)
                        voice (base + wob, g * (1.0f - revMix));
                    if (revMix > 0.001f)
                    {
                        voice (std::max (1.0, base - revLen + 2.0 * revPhase * revLen) + wob, g * revMix * revWin);
                        voice (std::max (1.0, base - revLen + 2.0 * revPhase2 * revLen) + wob, g * revMix * (1.0f - revWin));
                    }
                };
                head (tapMultiple (k, bounceB) * dB, (float) fade);
                if (fade < 1.0)
                    head (tapMultiple (k, bounceA) * dA, (float) (1.0 - fade));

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
                t.share += (shareT[(size_t) k] - t.share) * smooth;
                sendL += l * t.share; sendR += r * t.share;
                sumL += l * (1.0f - 0.3f * t.share); sumR += r * (1.0f - 0.3f * t.share);
                peak[(size_t) k] = std::max (peak[(size_t) k], std::max (std::abs (l), std::abs (r)));
            }

            if (washing)
            {
                float washL = 0.0f, washR = 0.0f;
                wash.process (sendL * sendNorm, sendR * sendNorm, washL, washR);
                sumL += washL; sumR += washR;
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
    struct Tap { float gain = 0, pan = 0, share = 0, lpL = 0, lpR = 0, hpL = 0, hpR = 0, shiftMix = 0; double shift = 0; };

    /** sin^2 grain window: two half a cycle apart always sum to one. */
    static float window (double phase)
    {
        const float x = (float) std::sin (3.141592653589793 * phase);
        return x * x;
    }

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
    Wash wash;
    int washTail = 0;
    bool bounceA = false, bounceB = false;
    float revMix = 0.0f;
    double revPhase = 0.0;
    double sr = 48000.0, dA = 1.0, dB = 1.0, fade = 1.0, lfo1 = 0.0, lfo2 = 0.0;
    float wet = 0.7f, dry = 1.0f, out = 1.0f, duckEnv = 0.0f;
    int size = 0, write = 0, written = 0;
    bool primed = false;
};
}

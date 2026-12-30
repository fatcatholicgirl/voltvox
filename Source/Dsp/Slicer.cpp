// VoltVox — transient / onset detection ("auto chop") and chop pattern generation.
// Pure C++17, no dependencies. Self-contained radix-2 FFT (no FFTW / JUCE).
//
// detectOnsets(): Hann-windowed STFT (1024 / hop 256) of the mono mix, magnitude spectrum,
// half-wave rectified spectral flux, adaptive threshold = local mean over ~0.5 s *
// (1 + (1 - sensitivity) * k), local-maximum peak picking with a minimum gap. Onsets in the
// first 30 ms are ignored and the result is capped at 512 entries.
//
// buildAutoChopPattern(): snaps each detected onset to the nearest 1/16 step of a 16-step
// pattern and places style-dependent ops on those steps.

#include "Slicer.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace vv
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

// Iterative in-place radix-2 Cooley-Tukey FFT. `n` must be a power of two; for any other
// size it returns quietly (callers zero-pad to a power of two).
void fftRadix2 (float* re, float* im, int n) noexcept
{
    if (re == nullptr || im == nullptr || n <= 1)
        return;
    if ((n & (n - 1)) != 0)
        return;                                     // not a power of two

    for (int i = 1, j = 0; i < n; ++i)              // bit reversal permutation
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
        {
            std::swap (re[i], re[j]);
            std::swap (im[i], im[j]);
        }
    }

    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * kPi / (double) len;
        const float wr = (float) std::cos (ang);
        const float wi = (float) std::sin (ang);
        for (int i = 0; i < n; i += len)
        {
            float cr = 1.0f, ci = 0.0f;
            const int half = len >> 1;
            for (int k = 0; k < half; ++k)
            {
                const int u = i + k, v = i + k + half;
                const float vr = re[v] * cr - im[v] * ci;
                const float vi = re[v] * ci + im[v] * cr;
                re[v] = re[u] - vr;
                im[v] = im[u] - vi;
                re[u] += vr;
                im[u] += vi;
                const float ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

inline int wrapIndex (int i, int n) noexcept
{
    return ((i % n) + n) % n;
}

inline float clampf (float v, float lo, float hi) noexcept
{
    return v < lo ? lo : (v > hi ? hi : v);
}
}

int numAutoChopStyles()
{
    return 6;
}

const char* autoChopStyleName (int styleIndex)
{
    switch (wrapIndex (styleIndex, numAutoChopStyles()))
    {
        case 0: return "Stutter Chops";
        case 1: return "Gate Chops";
        case 2: return "Reverse Hits";
        case 3: return "Pitch Up Bounce";
        case 4: return "Tape Stop Out";
        case 5: return "Glitch Chaos";
        default: return "Stutter Chops";
    }
}

SliceResult detectOnsets (const float* const* data, int numChannels, int numSamples,
                          double sampleRate, float sensitivity, int minGapMs)
{
    SliceResult result;
    if (data == nullptr || numChannels <= 0 || numSamples <= 0)
        return result;
    if (! (sampleRate > 0.0) || ! std::isfinite (sampleRate))
        return result;

    // ---- mono mix + peak level
    std::vector<float> mono ((size_t) numSamples, 0.0f);
    float peak = 0.0f;
    int channelsUsed = 0;
    for (int c = 0; c < numChannels; ++c)
    {
        const float* ch = data[c];
        if (ch == nullptr)
            continue;
        ++channelsUsed;
        for (int i = 0; i < numSamples; ++i)
        {
            const float v = ch[i];
            const float a = std::fabs (v);
            if (a > peak) peak = a;
            mono[(size_t) i] += v;
        }
    }
    result.peakLevel = peak;
    if (channelsUsed == 0)
        return result;
    if (channelsUsed > 1)
    {
        const float inv = 1.0f / (float) channelsUsed;
        for (int i = 0; i < numSamples; ++i)
            mono[(size_t) i] *= inv;
    }

    constexpr int kFrame = 1024;
    constexpr int kHop   = 256;
    if (numSamples < kFrame * 2)
        return result;                                  // too short for a meaningful analysis

    // ---- Hann window
    std::vector<float> window ((size_t) kFrame);
    for (int i = 0; i < kFrame; ++i)
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * (double) i / (double) (kFrame - 1)));

    const int numFrames = 1 + (numSamples - kFrame) / kHop;
    const int numBins   = kFrame / 2 + 1;

    std::vector<float> flux ((size_t) numFrames, 0.0f);
    std::vector<float> prevMag ((size_t) numBins, 0.0f);
    std::vector<float> mag ((size_t) numBins, 0.0f);
    std::vector<float> re ((size_t) kFrame, 0.0f);
    std::vector<float> im ((size_t) kFrame, 0.0f);

    for (int f = 0; f < numFrames; ++f)
    {
        const int start = f * kHop;
        for (int i = 0; i < kFrame; ++i)
        {
            re[(size_t) i] = mono[(size_t) (start + i)] * window[(size_t) i];
            im[(size_t) i] = 0.0f;
        }
        fftRadix2 (re.data(), im.data(), kFrame);

        float summed = 0.0f;
        for (int b = 0; b < numBins; ++b)
        {
            const float m = std::sqrt (re[(size_t) b] * re[(size_t) b] + im[(size_t) b] * im[(size_t) b]);
            mag[(size_t) b] = m;
            const float d = m - prevMag[(size_t) b];
            if (d > 0.0f)
                summed += d;                            // half-wave rectified flux
        }
        flux[(size_t) f] = summed;
        prevMag.swap (mag);
    }

    // ---- adaptive threshold from the local flux mean (~0.5 s window)
    int halfWin = (int) std::lround (0.25 * sampleRate / (double) kHop);
    if (halfWin < 2) halfWin = 2;
    if (halfWin > numFrames) halfWin = numFrames;

    const float sens = clampf (sensitivity, 0.0f, 1.0f);
    const float factor = 1.0f + (1.0f - sens) * 2.0f;

    std::vector<double> prefix ((size_t) numFrames + 1, 0.0);
    for (int f = 0; f < numFrames; ++f)
        prefix[(size_t) f + 1] = prefix[(size_t) f] + (double) flux[(size_t) f];

    const int minGapSamples = std::max (1, (int) std::lround ((double) minGapMs * 0.001 * sampleRate));
    const int skipSamples    = (int) std::lround (0.030 * sampleRate);   // ignore the first 30 ms
    constexpr int kMaxOnsets = 512;

    int lastOnset = -minGapSamples - 1;
    for (int f = 1; f + 1 < numFrames; ++f)
    {
        const float v = flux[(size_t) f];
        if (v <= 0.0f)
            continue;
        if (! (v >= flux[(size_t) f - 1] && v >= flux[(size_t) f + 1]))
            continue;                                    // local maximum only

        const int lo = std::max (0, f - halfWin);
        const int hi = std::min (numFrames - 1, f + halfWin);
        const double mean = (prefix[(size_t) hi + 1] - prefix[(size_t) lo]) / (double) (hi - lo + 1);
        const float threshold = (float) (mean * (double) factor);
        if (! (v > threshold))
            continue;

        const int sample = f * kHop + kFrame / 2;        // flux peak frame -> centre of the frame
        if (sample < skipSamples)
            continue;
        if (sample - lastOnset < minGapSamples)
            continue;

        result.onsets.push_back (sample);
        lastOnset = sample;
        if ((int) result.onsets.size() >= kMaxOnsets)
            break;
    }

    return result;
}

ChopPattern buildAutoChopPattern (const std::vector<int>& onsets, int numSamples, double sampleRate,
                                  float bpm, int styleIndex)
{
    ChopPattern p;
    p.stepsPerBeat   = 4;         // 1/16 grid
    p.stutterBeats   = 0.25f;     // one 16th
    p.pitchSemitones = 5.0f;
    p.gateDuty       = 0.5f;
    p.enabled        = true;
    p.sync           = true;
    for (int i = 0; i < ChopPattern::kSteps; ++i)
        p.steps[i] = StepOp::Off;

    const int style = wrapIndex (styleIndex, numAutoChopStyles());
    const double safeBpm = (std::isfinite (bpm) && bpm > 1.0f) ? (double) bpm : 120.0;
    const double safeSr  = (std::isfinite (sampleRate) && sampleRate > 1.0) ? sampleRate : 48000.0;
    double stepDurSamples = (60.0 / safeBpm) / (double) p.stepsPerBeat * safeSr;   // one 1/16 note
    if (! (stepDurSamples > 1.0)) stepDurSamples = 1.0;

    // Snap every onset to the nearest 1/16 step of the pattern timeline.
    std::vector<int> marks;
    marks.reserve (onsets.size());
    for (int o : onsets)
    {
        if (o < 0) continue;
        if (numSamples > 0 && o > numSamples) continue;
        long long s = std::llround ((double) o / stepDurSamples);
        marks.push_back (wrapIndex ((int) (s % ChopPattern::kSteps), ChopPattern::kSteps));
    }

    bool onStep[ChopPattern::kSteps] = { false };
    for (int s : marks)
        onStep[s] = true;

    switch (style)
    {
        case 0: // Stutter Chops: Off between, Stutter on every onset step
            for (int i = 0; i < ChopPattern::kSteps; ++i) p.steps[i] = StepOp::Off;
            for (int s : marks) p.steps[s] = StepOp::Stutter;
            break;

        case 1: // Gate Chops: Off between, Gate on every onset step
            for (int i = 0; i < ChopPattern::kSteps; ++i) p.steps[i] = StepOp::Off;
            for (int s : marks) p.steps[s] = StepOp::Gate;
            break;

        case 2: // Reverse Hits: Play elsewhere, Reverse on every onset step
            for (int i = 0; i < ChopPattern::kSteps; ++i) p.steps[i] = StepOp::Play;
            for (int s : marks) p.steps[s] = StepOp::Reverse;
            break;

        case 3: // Pitch Up Bounce: PitchUp on onset steps, Stutter on alternating free steps
            for (int i = 0; i < ChopPattern::kSteps; ++i) p.steps[i] = StepOp::Play;
            for (int s : marks) p.steps[s] = StepOp::PitchUp;
            for (int i = 0; i < ChopPattern::kSteps; ++i)
                if (! onStep[i] && (i & 1))
                    p.steps[i] = StepOp::Stutter;
            break;

        case 4: // Tape Stop Out: Play until the last third, TapeStop from the step before the last onset
        {
            for (int i = 0; i < ChopPattern::kSteps; ++i) p.steps[i] = StepOp::Play;
            int lastOnsetStep = -1;
            for (int s : marks)
                if (s > lastOnsetStep) lastOnsetStep = s;
            int tapeStart = 11;                     // start of the last third of the pattern
            if (lastOnsetStep > 11)
                tapeStart = std::min (ChopPattern::kSteps - 1, lastOnsetStep - 1);
            for (int i = tapeStart; i < ChopPattern::kSteps; ++i)
                p.steps[i] = StepOp::TapeStop;
            break;
        }

        case 5: // Glitch Chaos: Stutter / StutterReverse / Bitcrush / Reverse cycle on onsets
        {
            static const StepOp cycle[4] = { StepOp::Stutter, StepOp::StutterReverse,
                                             StepOp::Bitcrush, StepOp::Reverse };
            for (int i = 0; i < ChopPattern::kSteps; ++i) p.steps[i] = StepOp::Off;
            for (size_t k = 0; k < marks.size(); ++k)
                p.steps[marks[k]] = cycle[k & 3];
            break;
        }

        default:
            for (int i = 0; i < ChopPattern::kSteps; ++i) p.steps[i] = StepOp::Play;
            break;
    }

    return p;
}
}

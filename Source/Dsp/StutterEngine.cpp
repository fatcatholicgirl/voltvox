// VoltVox — FL "Gross Beat / Fruity Slicer" style chop + stutter engine.
// Pure C++17, no dependencies, realtime safe (prepare() allocates, process() never does).
//
// Design
// ------
// * A ring buffer keeps the last `maxBufferSeconds` of the incoming stream (mono or stereo),
//   always written, even while bypassed, so enabling the engine mid-stream works.
// * The 16-step pattern is driven by the transport beat position (or a free-running clock
//   when ChopPattern::sync == false). Each step change anchors the current ring write
//   position; every op then reads relative to that anchor.
// * All reads go through readRing(), which linearly interpolates and clamps the read offset
//   to the valid history, so a read can never look ahead of the write head or before the
//   oldest sample in the ring.
// * A ~32 sample fade is applied whenever the op changes, to hide read-position jumps.

#include "StutterEngine.h"
#include <algorithm>
#include <cmath>

namespace vv
{
namespace
{
constexpr int    kFadeSamples = 32;    // step transition fade length
constexpr double kMinWindow   = 8.0;   // smallest legal stutter window (samples)
constexpr double kMinStepLen  = 8.0;

inline double clampd (double v, double lo, double hi) noexcept
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// ---------------------------------------------------------------- presets

const char* const kPresetNames[] = {
    "Stutter 1/8",
    "Stutter 1/16",
    "Gate 1/16",
    "Tape Stop",
    "Backspin",
    "Reverse Swell",
    "Pitch Bounce",
    "Glitch Chaos",
    "Chopped Break",
    "Bitcrush Stutter"
};
constexpr int kNumPresets = (int) (sizeof (kPresetNames) / sizeof (kPresetNames[0]));

inline int wrapIndex (int i, int n) noexcept
{
    return ((i % n) + n) % n;
}
} // namespace

const char* stepOpName (StepOp op)
{
    switch (op)
    {
        case StepOp::Off:           return "off";
        case StepOp::Play:          return "play";
        case StepOp::Stutter:       return "stutter";
        case StepOp::StutterReverse:return "stutter-rev";
        case StepOp::Reverse:       return "reverse";
        case StepOp::TapeStop:      return "tape-stop";
        case StepOp::Backspin:      return "backspin";
        case StepOp::PitchUp:       return "pitch-up";
        case StepOp::PitchDown:     return "pitch-down";
        case StepOp::Bitcrush:      return "bitcrush";
        case StepOp::Gate:          return "gate";
        default:                    return "off";
    }
}

int ChopPattern::numPresets()
{
    return kNumPresets;
}

const char* ChopPattern::presetName (int presetIndex)
{
    return kPresetNames[wrapIndex (presetIndex, kNumPresets)];
}

ChopPattern ChopPattern::makePreset (int presetIndex)
{
    ChopPattern p;
    p.stepsPerBeat  = 4;
    p.stutterBeats  = 0.25f;
    p.pitchSemitones = 5.0f;
    p.gateDuty      = 0.5f;
    p.enabled       = true;
    p.sync          = true;

    auto fill = [&p] (StepOp op) { for (int i = 0; i < kSteps; ++i) p.steps[i] = op; };

    switch (wrapIndex (presetIndex, kNumPresets))
    {
        case 0: // Stutter 1/8 — straight for the first half of the bar, then an 1/8 stutter
            p.stutterBeats = 0.5f;
            for (int i = 0; i < kSteps; ++i)
                p.steps[i] = (i >= 8) ? StepOp::Stutter : StepOp::Play;
            break;

        case 1: // Stutter 1/16 — classic last-beat 16th stutter
            p.stutterBeats = 0.25f;
            for (int i = 0; i < kSteps; ++i)
                p.steps[i] = (i >= 12) ? StepOp::Stutter : StepOp::Play;
            break;

        case 2: // Gate 1/16 — trance-style 16th gate
            p.gateDuty = 0.5f;
            fill (StepOp::Gate);
            break;

        case 3: // Tape Stop — play, then dive to a stop at the end of the bar
            for (int i = 0; i < kSteps; ++i)
                p.steps[i] = (i >= 12) ? StepOp::TapeStop : StepOp::Play;
            break;

        case 4: // Backspin — vinyl backspin on the last beat
            for (int i = 0; i < kSteps; ++i)
                p.steps[i] = (i >= 12) ? StepOp::Backspin : StepOp::Play;
            break;

        case 5: // Reverse Swell — backwards loop, then one reverse hit
            for (int i = 0; i < kSteps; ++i)
            {
                if (i < 8)       p.steps[i] = StepOp::Play;
                else if (i < 14) p.steps[i] = StepOp::StutterReverse;
                else             p.steps[i] = StepOp::Reverse;
            }
            break;

        case 6: // Pitch Bounce — alternating up/down pitch steps
            p.pitchSemitones = 5.0f;
            for (int i = 0; i < kSteps; ++i)
                p.steps[i] = (((i / 2) & 1) == 0) ? StepOp::PitchUp : StepOp::PitchDown;
            break;

        case 7: // Glitch Chaos — musical blend, reset to Play at the top of every bar
        {
            p.stutterBeats = 0.125f;
            const StepOp seq[kSteps] = {
                StepOp::Play, StepOp::Stutter, StepOp::Off, StepOp::Bitcrush,
                StepOp::StutterReverse, StepOp::Play, StepOp::Reverse, StepOp::Stutter,
                StepOp::Off, StepOp::TapeStop, StepOp::Stutter, StepOp::Bitcrush,
                StepOp::Reverse, StepOp::Play, StepOp::StutterReverse, StepOp::Off
            };
            for (int i = 0; i < kSteps; ++i) p.steps[i] = seq[i];
            break;
        }

        case 8: // Chopped Break — play, gate, reverse, stutter
        {
            const StepOp seq[kSteps] = {
                StepOp::Play, StepOp::Play, StepOp::Play, StepOp::Play,
                StepOp::Gate, StepOp::Gate, StepOp::Play, StepOp::Gate,
                StepOp::Reverse, StepOp::Off, StepOp::Reverse, StepOp::Off,
                StepOp::Stutter, StepOp::Stutter, StepOp::Off, StepOp::Play
            };
            for (int i = 0; i < kSteps; ++i) p.steps[i] = seq[i];
            break;
        }

        case 9: // Bitcrush Stutter — crushed stutters
        {
            const StepOp seq[kSteps] = {
                StepOp::Play, StepOp::Play, StepOp::Bitcrush, StepOp::Bitcrush,
                StepOp::Stutter, StepOp::Stutter, StepOp::Bitcrush, StepOp::Play,
                StepOp::Play, StepOp::Play, StepOp::Bitcrush, StepOp::Bitcrush,
                StepOp::Stutter, StepOp::StutterReverse, StepOp::Bitcrush, StepOp::Off
            };
            for (int i = 0; i < kSteps; ++i) p.steps[i] = seq[i];
            break;
        }

        default:
            fill (StepOp::Play);
            break;
    }
    return p;
}

// ---------------------------------------------------------------- StutterEngine

double StutterEngine::clampWindow (double w) const noexcept
{
    if (! (w >= kMinWindow)) w = kMinWindow;              // also catches NaN
    const double maxWin = std::max (kMinWindow, (double) ringSize - 4.0);
    if (w > maxWin) w = maxWin;
    return w;
}

void StutterEngine::prepare (double sampleRate, int numChannels, int maxBufferSeconds)
{
    sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
             ? sampleRate : 48000.0;
    numCh = (numChannels < 1) ? 1 : (numChannels > 2 ? 2 : numChannels);

    const int secs = (maxBufferSeconds < 1) ? 1 : (maxBufferSeconds > 60 ? 60 : maxBufferSeconds);
    ringSize = (int) (sr * (double) secs) + 8;
    if (ringSize < 64) ringSize = 64;

    ring.assign ((size_t) numCh, std::vector<float> ((size_t) ringSize, 0.0f));
    reset();
}

void StutterEngine::reset()
{
    for (auto& ch : ring)
        std::fill (ch.begin(), ch.end(), 0.0f);

    writePos = 0;
    filled = 0;
    unwrappedWrite = 0.0;

    lastStep = -1;
    stepStartWrite = 0.0;
    stepLengthSamples = 0.0;
    stepProgress = 0.0;
    windowSamples = 0.0;
    phase = 0.0;
    crushRate = 1.0;
    crushEnv = 0.0f;
    lastCrush[0] = lastCrush[1] = 0.0f;
    crushCounter = 0;

    currentOp = StepOp::Play;
    fadeGain = 1.0;
    fadeLeft = 0;
    freeStepPos = 0.0;
}

inline float StutterEngine::readRing (int channel, double offsetFromWrite) const noexcept
{
    if (ringSize <= 0 || channel < 0 || channel >= (int) ring.size())
        return 0.0f;
    if (filled <= 0)
        return 0.0f;

    const int avail = (filled < ringSize) ? filled : ringSize;
    const double maxOff = (double) (avail - 1);

    if (! (offsetFromWrite >= 0.0)) offsetFromWrite = 0.0;   // catches NaN and negative (future) reads
    if (offsetFromWrite > maxOff) offsetFromWrite = maxOff;  // never older than the ring start

    const double i0d = std::floor (offsetFromWrite);
    const int    i0  = (int) i0d;
    const float  frac = (float) (offsetFromWrite - i0d);

    int idx0 = writePos - 1 - i0;
    while (idx0 < 0) idx0 += ringSize;
    while (idx0 >= ringSize) idx0 -= ringSize;

    const float s0 = ring[(size_t) channel][(size_t) idx0];
    if (frac <= 0.0f)
        return s0;

    float s1 = s0;
    if (i0 + 1 <= (int) maxOff)
    {
        int idx1 = idx0 - 1;
        if (idx1 < 0) idx1 += ringSize;
        s1 = ring[(size_t) channel][(size_t) idx1];
    }
    return s0 + (s1 - s0) * frac;
}

void StutterEngine::onStepChange (int stepIndex, const ChopPattern& pat) noexcept
{
    const int si = wrapIndex (stepIndex, ChopPattern::kSteps);

    stepStartWrite = unwrappedWrite - 1.0;   // anchor = absolute index of this sample
    stepProgress = 0.0;
    phase = 0.0;
    crushCounter = 0;
    windowSamples = clampWindow ((double) pat.stutterBeats * samplesPerBeatNow);

    const StepOp newOp = pat.steps[si];
    if (newOp != currentOp)
        fadeLeft = kFadeSamples;             // hide the read-position jump
    currentOp = newOp;

    if (newOp == StepOp::PitchUp)
    {
        // A rate > 1 would otherwise run past the write head (into not-yet-recorded audio).
        // Start that far behind the anchor so the read lands exactly on the live input at the
        // end of the step: offset stays >= 0 for the whole step.
        double r = std::pow (2.0, clampd ((double) pat.pitchSemitones, -36.0, 36.0) / 12.0);
        if (! (r > 1.0)) r = 1.0;
        phase = -(r - 1.0) * stepLengthSamples;
    }
}

void StutterEngine::process (float* const* io, int numChannels, int numSamples,
                             double beatPosAtBlockStart, double bpm, const ChopPattern& pat)
{
    if (io == nullptr || numSamples <= 0)
        return;
    if (ringSize <= 0 || ring.empty())
        return;                                   // not prepared: leave input untouched

    int nCh = numChannels;
    if (nCh > (int) ring.size()) nCh = (int) ring.size();
    for (int c = 0; c < nCh; ++c)
        if (io[c] == nullptr) { nCh = c; break; }

    const bool active = (! bypass) && pat.enabled && nCh > 0;

    if (! active)
    {
        // Bypass: pass the input through untouched but keep recording into the ring so the
        // engine can be switched on mid-stream. lastStep = -1 makes the next active block
        // anchor at its first sample.
        for (int n = 0; n < numSamples; ++n)
        {
            for (int c = 0; c < nCh; ++c)
                ring[(size_t) c][(size_t) writePos] = io[c][n];
            if (++writePos >= ringSize) writePos = 0;
            if (filled < ringSize) ++filled;
            unwrappedWrite += 1.0;
        }
        lastStep = -1;
        stepProgress = 0.0;
        phase = 0.0;
        crushCounter = 0;
        currentOp = StepOp::Play;
        fadeLeft = 0;
        fadeGain = 1.0;
        return;
    }

    const double safeBpm = (std::isfinite (bpm) && bpm > 1.0) ? bpm : 120.0;
    const double spb = (pat.stepsPerBeat > 0) ? (double) pat.stepsPerBeat : 4.0;

    samplesPerBeatNow = sr * 60.0 / safeBpm;             // samples per quarter note
    const double beatsPerSample = 1.0 / samplesPerBeatNow;
    stepLengthSamples = std::max (kMinStepLen, samplesPerBeatNow / spb);
    windowSamples = clampWindow ((double) pat.stutterBeats * samplesPerBeatNow);

    double pitchRatio = std::pow (2.0, clampd ((double) pat.pitchSemitones, -36.0, 36.0) / 12.0);
    if (! std::isfinite (pitchRatio) || pitchRatio <= 0.0) pitchRatio = 1.0;
    const double pitchRateUp   = (pitchRatio > 1.0) ? pitchRatio : 1.0 / std::max (pitchRatio, 1e-6);
    const double pitchRateDown = 1.0 / pitchRateUp;

    const double gateOpenLen = clampd ((double) pat.gateDuty, 0.0, 1.0) * stepLengthSamples;
    const double stepPosInc  = spb * beatsPerSample;     // step-grid units per sample

    double stepPos;
    if (pat.sync)
    {
        const double b = std::isfinite (beatPosAtBlockStart) ? beatPosAtBlockStart : 0.0;
        stepPos = std::fmod (b * spb, 16.0);
        if (! std::isfinite (stepPos)) stepPos = 0.0;
        if (stepPos < 0.0) stepPos += 16.0;
    }
    else
    {
        stepPos = freeStepPos;
        if (! (stepPos >= 0.0 && stepPos < 16.0)) stepPos = 0.0;
    }

    for (int n = 0; n < numSamples; ++n)
    {
        // 1. record the input
        for (int c = 0; c < nCh; ++c)
            ring[(size_t) c][(size_t) writePos] = io[c][n];
        if (++writePos >= ringSize) writePos = 0;
        if (filled < ringSize) ++filled;
        unwrappedWrite += 1.0;

        // 2. step grid
        const int stepIdx = (int) stepPos;
        if (stepIdx != lastStep)
        {
            lastStep = stepIdx;
            onStepChange (stepIdx, pat);
        }

        // 3. warped read
        const double head = unwrappedWrite - 1.0;   // absolute index of the most recent sample
        const double prog = stepProgress;
        double off = 0.0;
        double gain = 1.0;
        bool   silent = false;

        switch (currentOp)
        {
            case StepOp::Off:
                silent = true;
                break;

            case StepOp::Play:
                off = 0.0;
                break;

            case StepOp::Gate:
            {
                constexpr double kGateRelease = 16.0;
                if (prog < gateOpenLen)
                    gain = 1.0;
                else if (prog < gateOpenLen + kGateRelease)
                    gain = 1.0 - (prog - gateOpenLen) / kGateRelease;
                else
                    silent = true;
                off = 0.0;
                break;
            }

            case StepOp::Stutter:
            {
                // window [anchor - window + 1, anchor], looped forwards
                const double p = (stepStartWrite - windowSamples + 1.0) + phase;
                off = head - p;
                phase += 1.0;
                if (phase >= windowSamples) phase -= windowSamples;
                break;
            }

            case StepOp::StutterReverse:
            {
                // same window, looped backwards
                const double p = stepStartWrite - phase;
                off = head - p;
                phase += 1.0;
                if (phase >= windowSamples) phase -= windowSamples;
                break;
            }

            case StepOp::Reverse:
            {
                // one backwards pass through the window, then silence for the rest of the step
                if (phase >= windowSamples)
                {
                    silent = true;
                    break;
                }
                const double p = stepStartWrite - phase;
                off = head - p;
                phase += 1.0;
                break;
            }

            case StepOp::TapeStop:
            {
                if (prog >= stepLengthSamples)
                {
                    silent = true;
                    break;
                }
                const double rate = std::max (0.0, 1.0 - prog / stepLengthSamples);
                const double p = stepStartWrite + phase;
                off = head - p;
                phase += rate;
                break;
            }

            case StepOp::Backspin:
            {
                const double rate = -2.0 * std::max (0.0, 1.0 - prog / stepLengthSamples);
                const double p = stepStartWrite + phase;
                off = head - p;
                phase += rate;
                break;
            }

            case StepOp::PitchUp:
            case StepOp::PitchDown:
            {
                const double rate = (currentOp == StepOp::PitchUp) ? pitchRateUp : pitchRateDown;
                const double p = stepStartWrite + phase;
                off = head - p;
                phase += rate;
                break;
            }

            case StepOp::Bitcrush:
            {
                // sample & hold (4 samples) + 5 bit quantisation of the incoming audio
                if (crushCounter == 0)
                {
                    for (int c = 0; c < nCh; ++c)
                        lastCrush[c & 1] = std::floor (io[c][n] * 16.0f + 0.5f) / 16.0f;
                }
                crushCounter = (crushCounter + 1) & 3;
                break;
            }

            default:
                silent = true;
                break;
        }

        // 4. transition fade
        if (fadeLeft > 0)
        {
            fadeGain = (double) (kFadeSamples - fadeLeft) / (double) kFadeSamples;
            --fadeLeft;
        }
        else
        {
            fadeGain = 1.0;
        }
        gain *= fadeGain;

        // 5. write the result (channels above nCh keep their input = passthrough)
        if (silent)
        {
            for (int c = 0; c < nCh; ++c) io[c][n] = 0.0f;
        }
        else if (currentOp == StepOp::Bitcrush)
        {
            for (int c = 0; c < nCh; ++c)
                io[c][n] = (float) ((double) lastCrush[c & 1] * gain);
        }
        else
        {
            for (int c = 0; c < nCh; ++c)
                io[c][n] = (float) ((double) readRing (c, off) * gain);
        }

        stepProgress += 1.0;

        stepPos += stepPosInc;
        if (stepPos >= 16.0)
        {
            stepPos -= 16.0;
            if (stepPos >= 16.0) stepPos = std::fmod (stepPos, 16.0);
        }
        else if (stepPos < 0.0)
        {
            stepPos += 16.0;
            if (stepPos < 0.0) stepPos = 0.0;
        }
    }

    if (pat.sync)
    {
        freeStepPos += stepPosInc * (double) numSamples;
        if (freeStepPos >= 16.0 || freeStepPos < 0.0)
        {
            freeStepPos = std::fmod (freeStepPos, 16.0);
            if (freeStepPos < 0.0) freeStepPos += 16.0;
        }
    }
    else
    {
        freeStepPos = stepPos;
    }
}
} // namespace vv

// VoltVox — tests for the chop/stutter engine and the onset slicer.
// Build:
//   clang++ -std=c++17 -O2 -o /tmp/test_chop tests/test_chop.cpp \
//           Source/Dsp/StutterEngine.cpp Source/Dsp/Slicer.cpp && /tmp/test_chop

#include "../Source/Dsp/StutterEngine.h"
#include "../Source/Dsp/Slicer.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using namespace vv;

static int gChecks = 0;
static int gFails  = 0;

static void check (bool cond, const char* name, const std::string& detail = std::string())
{
    ++gChecks;
    if (cond)
        std::printf ("ok:   %s\n", name);
    else
    {
        ++gFails;
        std::printf ("FAIL: %s %s\n", name, detail.c_str());
    }
}

static bool allFinite (const std::vector<float>& v)
{
    for (float x : v)
        if (! std::isfinite (x))
            return false;
    return true;
}

// ---------------------------------------------------------------- helpers

struct PatternRun
{
    std::vector<float> outL, outR;   // full output of an enabled run
    std::vector<float> inL, inR;
};

// Feeds `total` samples of `gen` into the engine: first `prime` samples with the pattern
// disabled (fills the ring, passthrough), then the rest with the pattern enabled starting at
// transport beat 0.
template <typename Gen>
static PatternRun runEngine (StutterEngine& eng, ChopPattern pat, int prime, int total,
                             int blockSize, double bpm, Gen gen)
{
    PatternRun r;
    r.outL.resize ((size_t) total);
    r.outR.resize ((size_t) total);
    r.inL.resize ((size_t) total);
    r.inR.resize ((size_t) total);

    std::vector<float> bl ((size_t) blockSize), br ((size_t) blockSize);
    float* io[2] = { bl.data(), br.data() };

    for (int pos = 0; pos < total; pos += blockSize)
    {
        const int n = std::min (blockSize, total - pos);
        for (int i = 0; i < n; ++i)
        {
            const float v = gen (pos + i);
            bl[(size_t) i] = v;
            br[(size_t) i] = v * 0.75f;
            r.inL[(size_t) (pos + i)] = bl[(size_t) i];
            r.inR[(size_t) (pos + i)] = br[(size_t) i];
        }
        const bool enabled = (pos >= prime);
        pat.enabled = enabled;
        const double beat = enabled ? (double) (pos - prime) * (bpm / (60.0 * 48000.0)) : 0.0;
        eng.process (io, 2, n, beat, bpm, pat);
        for (int i = 0; i < n; ++i)
        {
            r.outL[(size_t) (pos + i)] = bl[(size_t) i];
            r.outR[(size_t) (pos + i)] = br[(size_t) i];
        }
    }
    return r;
}

// ---------------------------------------------------------------- (1) Stutter periodicity

static void testStutterPeriodic()
{
    const double sr   = 48000.0;
    const double bpm  = 120.0;
    // samplesPerBeat = 24000; stepsPerBeat = 1 -> step = 24000; stutterBeats = 0.25 -> 6000
    const int window = 6000;
    const int step   = 24000;

    StutterEngine eng;
    eng.prepare (sr, 2, 2);

    ChopPattern pat;
    pat.stepsPerBeat = 1;
    pat.stutterBeats = 0.25f;
    pat.enabled = true;
    for (int i = 0; i < ChopPattern::kSteps; ++i) pat.steps[i] = StepOp::Stutter;

    auto gen = [] (int n) { return (float) ((n % 4093) / 4093.0 * 2.0 - 1.0); };

    const int prime = step;          // 1 full step of history
    const int total = prime + 2 * step;
    PatternRun r = runEngine (eng, pat, prime, total, 128, bpm, gen);

    double maxErrStep1 = 0.0, maxErrStep2 = 0.0;
    for (int i = window; i < step - window; ++i)             // within enabled step 0
    {
        const float a = r.outL[(size_t) (prime + i)];
        const float b = r.outL[(size_t) (prime + i + window)];
        maxErrStep1 = std::max (maxErrStep1, (double) std::fabs (a - b));
    }
    for (int i = step + window; i < 2 * step - window; ++i)  // within enabled step 1
    {
        const float a = r.outL[(size_t) (prime + i)];
        const float b = r.outL[(size_t) (prime + i + window)];
        maxErrStep2 = std::max (maxErrStep2, (double) std::fabs (a - b));
    }

    check (maxErrStep1 < 1e-6, "1) Stutter loop periodic (step 0), period = 6000",
           "maxErr=" + std::to_string (maxErrStep1));
    check (maxErrStep2 < 1e-6, "1) Stutter loop periodic (step 1), period = 6000",
           "maxErr=" + std::to_string (maxErrStep2));

    // the looped block must actually contain the source audio (not silence)
    float energy = 0.0f;
    for (int i = window; i < 2 * window; ++i)
        energy += std::fabs (r.outL[(size_t) (prime + i)]);
    check (energy > 100.0f, "1) Stutter loop carries the source signal",
           "energy=" + std::to_string (energy));
}

// ---------------------------------------------------------------- (2) Off = silence

static void testOff()
{
    StutterEngine eng;
    eng.prepare (48000, 2, 1);
    ChopPattern pat;
    pat.enabled = true;
    for (int i = 0; i < ChopPattern::kSteps; ++i) pat.steps[i] = StepOp::Off;

    std::mt19937 rng (7);
    std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
    PatternRun r = runEngine (eng, pat, 0, 20000, 256, 120.0,
                              [&] (int) { return dist (rng); });

    float peak = 0.0f;
    for (float v : r.outL) peak = std::max (peak, std::fabs (v));
    for (float v : r.outR) peak = std::max (peak, std::fabs (v));
    check (peak == 0.0f, "2) Off yields exact zeros", "peak=" + std::to_string (peak));
}

// ---------------------------------------------------------------- (3) Play = bit-identical

static void testPlayPassthrough()
{
    StutterEngine eng;
    eng.prepare (48000, 2, 1);
    ChopPattern pat;
    pat.stepsPerBeat = 4;
    pat.enabled = true;
    for (int i = 0; i < ChopPattern::kSteps; ++i) pat.steps[i] = StepOp::Play;

    std::mt19937 rng (11);
    std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
    // crosses several step boundaries (step = 6000 samples at 120 bpm / 1/16) and blocks
    PatternRun r = runEngine (eng, pat, 0, 30000, 97, 120.0,
                              [&] (int) { return dist (rng); });

    int mismatches = 0;
    for (int i = 0; i < 30000; ++i)
    {
        if (std::memcmp (&r.outL[(size_t) i], &r.inL[(size_t) i], sizeof (float)) != 0) ++mismatches;
        if (std::memcmp (&r.outR[(size_t) i], &r.inR[(size_t) i], sizeof (float)) != 0) ++mismatches;
    }
    check (mismatches == 0, "3) Play is bit-identical passthrough",
           "mismatches=" + std::to_string (mismatches));
}

// ---------------------------------------------------------------- (4) TapeStop

static int zeroCrossings (const std::vector<float>& v, int from, int to)
{
    int zc = 0;
    for (int i = from + 1; i < to; ++i)
        if ((v[(size_t) i - 1] >= 0.0f) != (v[(size_t) i] >= 0.0f))
            ++zc;
    return zc;
}

static void testTapeStop()
{
    const double sr = 48000.0;
    const double bpm = 60.0;
    // step = 60/60 / 1 = 1 s = 48000 samples, rate 1 -> 0 over the step
    const int step = 48000;

    StutterEngine eng;
    eng.prepare (sr, 2, 2);
    ChopPattern pat;
    pat.stepsPerBeat = 1;
    pat.enabled = true;
    for (int i = 0; i < ChopPattern::kSteps; ++i) pat.steps[i] = StepOp::TapeStop;

    auto gen = [] (int n) { return (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 440.0 * (double) n / 48000.0)); };

    const int prime = step;
    PatternRun r = runEngine (eng, pat, prime, prime + step, 256, bpm, gen);

    const int base = prime;
    const int z0 = zeroCrossings (r.outL, base,      base + step / 4);
    const int z1 = zeroCrossings (r.outL, base + step / 4, base + step / 2);
    const int z2 = zeroCrossings (r.outL, base + step / 2, base + 3 * step / 4);
    const int z3 = zeroCrossings (r.outL, base + 3 * step / 4, base + step);

    const int firstHalf  = z0 + z1;
    const int secondHalf = z2 + z3;

    std::printf ("      TapeStop zero-crossings per quarter: %d %d %d %d\n", z0, z1, z2, z3);
    check (z0 > z1 && z1 > z2 && z2 > z3, "4) TapeStop zero-crossing rate decreases monotonically");
    check (secondHalf < firstHalf, "4) TapeStop second half ZCR < first half ZCR",
           "first=" + std::to_string (firstHalf) + " second=" + std::to_string (secondHalf));
    check (z3 > 0, "4) TapeStop still produces signal at the end of the step");
}

// ---------------------------------------------------------------- (5) Backspin

static void testBackspin()
{
    const double sr = 48000.0;
    const double bpm = 60.0;
    const int step = 48000;

    StutterEngine eng;
    eng.prepare (sr, 2, 2);
    ChopPattern pat;
    pat.stepsPerBeat = 1;
    pat.enabled = true;
    for (int i = 0; i < ChopPattern::kSteps; ++i) pat.steps[i] = StepOp::Backspin;

    auto gen = [] (int n) { return (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 440.0 * (double) n / 48000.0)); };
    const int prime = 2 * step;
    PatternRun r = runEngine (eng, pat, prime, prime + step, 256, bpm, gen);

    double rms = 0.0;
    float  inPeak = 0.0f, outPeak = 0.0f;
    for (int i = prime; i < prime + step; ++i)
    {
        rms += (double) r.outL[(size_t) i] * (double) r.outL[(size_t) i];
        outPeak = std::max (outPeak, std::fabs (r.outL[(size_t) i]));
    }
    rms = std::sqrt (rms / (double) step);
    for (int i = 0; i < prime + step; ++i)
        inPeak = std::max (inPeak, std::fabs (r.inL[(size_t) i]));

    check (allFinite (r.outL) && allFinite (r.outR), "5) Backspin output is finite");
    check (rms > 0.01, "5) Backspin produces non-zero output", "rms=" + std::to_string (rms));
    check (outPeak <= inPeak + 1e-3f, "5) Backspin stays within the input amplitude range (no pre-ring garbage)",
           "out=" + std::to_string (outPeak) + " in=" + std::to_string (inPeak));

    // Small ring: the backspin must clamp at the ring start instead of reading stale memory.
    StutterEngine small;
    small.prepare (sr, 2, 1);                 // ~1 s ring
    ChopPattern pat2 = pat;
    pat2.stepsPerBeat = 1;
    std::vector<float> bl (4096), br (4096);
    float* io[2] = { bl.data(), br.data() };
    small.process (io, 2, 0, 0.0, bpm, pat2);          // no-op call must be safe
    // feed only 8000 samples (less than the backspin depth), pattern enabled from the start
    for (int pos = 0; pos < 8000; pos += 256)
    {
        const int n = std::min (256, 8000 - pos);
        for (int i = 0; i < n; ++i) { bl[(size_t) i] = gen (pos + i); br[(size_t) i] = bl[(size_t) i]; }
        small.process (io, 2, n, (double) pos * (bpm / (60.0 * sr)), bpm, pat2);
        if (! allFinite (bl)) { check (false, "5) small-ring backspin produced non-finite values"); return; }
        for (int i = 0; i < n; ++i)
            if (std::fabs (bl[(size_t) i]) > 0.6f)
            {
                check (false, "5) small-ring backspin read before the ring start",
                       "value=" + std::to_string (bl[(size_t) i]));
                return;
            }
    }
    check (true, "5) small-ring backspin clamps safely at the ring start");
}

// ---------------------------------------------------------------- (6) no NaN / Inf, all ops

static void testAllOpsFinite()
{
    std::mt19937 rng (1234);
    std::uniform_real_distribution<float> dist (-1.5f, 1.5f);

    bool ok = true;
    std::string firstBad;

    for (int ch = 1; ch <= 2; ++ch)
    {
        StutterEngine eng;
        eng.prepare (ch == 1 ? 44100.0 : 48000.0, ch, 2);

        for (int opIdx = 0; opIdx < (int) StepOp::NUM_OPS && ok; ++opIdx)
        {
            for (int spb : { 1, 2, 4, 8 })
            {
                ChopPattern pat;
                pat.stepsPerBeat = spb;
                pat.stutterBeats = (opIdx % 2) ? 0.125f : 2.0f;     // also window > step length
                pat.pitchSemitones = 12.0f;
                pat.gateDuty = 0.4f;
                pat.enabled = true;
                pat.sync = (opIdx % 3) != 0;
                for (int i = 0; i < ChopPattern::kSteps; ++i)
                    pat.steps[i] = (StepOp) opIdx;

                const int block = 200;
                std::vector<float> bl ((size_t) block), br ((size_t) block);
                float* io[2] = { bl.data(), ch == 2 ? br.data() : nullptr };

                double beat = 0.0;
                for (int b = 0; b < 400 && ok; ++b)
                {
                    for (int i = 0; i < block; ++i)
                    {
                        bl[(size_t) i] = dist (rng);
                        br[(size_t) i] = dist (rng);
                    }
                    const double bpm = (b % 7 == 0) ? 173.0 : ((b % 5 == 0) ? 90.0 : 120.0);
                    pat.stepsPerBeat = ((b % 11) == 0) ? 8 : spb;
                    if (b % 13 == 0) eng.setBypass (true); else eng.setBypass (false);
                    if (b % 17 == 0) pat.enabled = false; else pat.enabled = true;

                    eng.process (io, ch, block, beat, bpm, pat);

                    for (int i = 0; i < block; ++i)
                    {
                        if (! std::isfinite (bl[(size_t) i])) { ok = false; firstBad = std::string ("ch=") + std::to_string (ch) + " op=" + stepOpName ((StepOp) opIdx); break; }
                        if (ch == 2 && ! std::isfinite (br[(size_t) i])) { ok = false; firstBad = std::string ("ch=2 op=") + stepOpName ((StepOp) opIdx); break; }
                    }
                    beat += (double) block * (bpm / (60.0 * (ch == 1 ? 44100.0 : 48000.0)));
                }
            }
        }
    }
    check (ok, "6) no NaN/Inf across all ops (mono + stereo, changing bpm/stepsPerBeat/bypass)", firstBad);

    // extreme / degenerate cases
    StutterEngine eng;
    eng.prepare (48000, 2, 1);
    ChopPattern pat;
    pat.enabled = true;
    pat.stutterBeats = 1e9f;
    pat.pitchSemitones = 0.0f;
    pat.stepsPerBeat = 0;            // degenerate -> falls back to 4
    pat.gateDuty = 5.0f;
    for (int i = 0; i < ChopPattern::kSteps; ++i) pat.steps[i] = (StepOp) (i % (int) StepOp::NUM_OPS);
    std::vector<float> bl (512, 0.3f), br (512, -0.3f);
    float* io[2] = { bl.data(), br.data() };
    eng.process (io, 2, 512, 1e12, 0.0, pat);          // crazy beat / bpm
    check (allFinite (bl) && allFinite (br), "6) degenerate params (huge window, bpm=0, stepsPerBeat=0) stay finite");

    // sample rate changes via prepare() mid-life must not crash
    eng.prepare (96000, 2, 1);
    eng.process (io, 2, 512, 0.0, 120.0, pat);
    eng.prepare (22050, 1, 1);
    float* ioMono[1] = { bl.data() };
    eng.process (ioMono, 1, 512, 0.0, 120.0, pat);
    check (allFinite (bl), "6) sample rate / channel count change via prepare() is safe");
}

// ---------------------------------------------------------------- (7) onset detection

static std::vector<float> makeClicks (double sr, int numClicks, double spacingSec, double startSec)
{
    const int total = (int) ((startSec + spacingSec * (numClicks - 1) + 0.4) * sr);
    std::vector<float> x ((size_t) total, 0.0f);
    const int burstLen = (int) (0.100 * sr);
    for (int k = 0; k < numClicks; ++k)
    {
        const int start = (int) ((startSec + spacingSec * k) * sr);
        for (int i = 0; i < burstLen && start + i < total; ++i)
        {
            const double env = std::exp (-(double) i / (0.025 * sr));
            x[(size_t) (start + i)] += (float) (0.8 * env * std::sin (2.0 * 3.14159265358979 * 1000.0 * (double) i / sr));
        }
    }
    return x;
}

static void testOnsetDetection (std::vector<int>& outOnsets, double sr)
{
    const int numClicks = 6;
    const double spacing = 0.25, start = 0.10;
    std::vector<float> x = makeClicks (sr, numClicks, spacing, start);
    const float* chans[1] = { x.data() };

    SliceResult res = detectOnsets (chans, 1, (int) x.size(), sr, 0.5f, 45);

    float peak = 0.0f;
    for (float v : x) peak = std::max (peak, std::fabs (v));
    check (std::fabs (res.peakLevel - peak) < 1e-4f, "7) peakLevel = max abs sample",
           "got=" + std::to_string (res.peakLevel) + " want=" + std::to_string (peak));

    std::printf ("      detected onsets:");
    for (int o : res.onsets) std::printf (" %.4f", (double) o / sr);
    std::printf ("\n");

    check ((int) res.onsets.size() == numClicks, "7) 6 onsets detected",
           "got " + std::to_string (res.onsets.size()));

    bool ascending = true;
    for (size_t i = 1; i < res.onsets.size(); ++i)
        if (res.onsets[i] <= res.onsets[i - 1]) ascending = false;
    check (ascending, "7) onsets sorted ascending");

    const double tol = 0.015 * sr;
    bool accurate = ((int) res.onsets.size() == numClicks);
    double worst = 0.0;
    if (accurate)
    {
        for (int k = 0; k < numClicks; ++k)
        {
            const double want = (start + spacing * k) * sr;
            const double err  = std::fabs ((double) res.onsets[(size_t) k] - want);
            worst = std::max (worst, err);
            if (err > tol) accurate = false;
        }
    }
    check (accurate, "7) all 6 onsets within +-15 ms", "worst err=" + std::to_string (worst / sr * 1000.0) + " ms");

    outOnsets = res.onsets;
}

// ---------------------------------------------------------------- (8) auto chop pattern

static void testAutoChopPattern (const std::vector<int>& onsets)
{
    const float bpm = 120.0f;
    const double sr = 48000.0;
    const double stepSamples = (60.0 / bpm) / 4.0 * sr;    // one 1/16 at 120 bpm = 6000 samples

    ChopPattern pat = buildAutoChopPattern (onsets, 3 * 48000, sr, bpm, 0);

    check (pat.enabled, "8) generated pattern is enabled");
    check (pat.stepsPerBeat == 4, "8) generated pattern uses a 1/16 grid");
    check (std::fabs (pat.stutterBeats - 0.25f) < 1e-6f, "8) stutterBeats defaults to 0.25");
    check (std::fabs (pat.gateDuty - 0.5f) < 1e-6f, "8) gateDuty defaults to 0.5");

    bool allStutter = ! onsets.empty();
    std::string detail;
    for (int o : onsets)
    {
        int s = (int) std::llround ((double) o / stepSamples);
        s = ((s % 16) + 16) % 16;
        if (pat.steps[s] != StepOp::Stutter)
        {
            allStutter = false;
            detail += " step " + std::to_string (s) + "=" + stepOpName (pat.steps[s]);
        }
    }
    check (allStutter, "8) Stutter set on every onset step (style 0)", detail);

    // non-onset steps stay Off for style 0
    bool offElsewhere = true;
    for (int i = 0; i < ChopPattern::kSteps; ++i)
    {
        bool isOnset = false;
        for (int o : onsets)
        {
            int s = (int) std::llround ((double) o / stepSamples);
            s = ((s % 16) + 16) % 16;
            if (s == i) isOnset = true;
        }
        if (! isOnset && pat.steps[i] != StepOp::Off) offElsewhere = false;
    }
    check (offElsewhere, "8) non-onset steps are Off for 'Stutter Chops'");

    // styles
    check (numAutoChopStyles() == 6, "8) numAutoChopStyles() == 6");
    const char* want[6] = { "Stutter Chops", "Gate Chops", "Reverse Hits",
                            "Pitch Up Bounce", "Tape Stop Out", "Glitch Chaos" };
    bool namesOk = true;
    for (int i = 0; i < 6; ++i)
        if (std::string (autoChopStyleName (i)) != want[i]) namesOk = false;
    check (namesOk, "8) autoChopStyleName matches the spec");

    // every style builds a pattern with onset steps populated and stays finite
    bool stylesOk = true;
    for (int s = 0; s < numAutoChopStyles(); ++s)
    {
        ChopPattern q = buildAutoChopPattern (onsets, 3 * 48000, sr, bpm, s);
        int nonOff = 0;
        for (int i = 0; i < ChopPattern::kSteps; ++i)
            if (q.steps[i] != StepOp::Off && q.steps[i] != StepOp::Play) ++nonOff;
        if (q.enabled != true || nonOff == 0) stylesOk = false;

        // run it through the engine
        StutterEngine eng;
        eng.prepare (48000, 2, 2);
        std::vector<float> bl (512, 0.25f), br (512, 0.25f);
        float* io[2] = { bl.data(), br.data() };
        for (int b = 0; b < 200; ++b)
            eng.process (io, 2, 512, (double) b * 512.0 * (bpm / (60.0 * 48000.0)), bpm, q);
        if (! allFinite (bl) || ! allFinite (br)) stylesOk = false;
    }
    check (stylesOk, "8) all auto-chop styles produce usable, finite patterns");

    // empty onset list must not crash
    ChopPattern empty = buildAutoChopPattern ({}, 48000, sr, bpm, 4);
    check (empty.enabled, "8) empty onset list is handled");
}

// ---------------------------------------------------------------- presets / names

static void testPresetsAndNames()
{
    check (ChopPattern::numPresets() >= 8, "presets: at least 8 built-in patterns",
           "count=" + std::to_string (ChopPattern::numPresets()));

    bool namesOk = true, distinct = true;
    std::vector<std::string> seen;
    for (int i = 0; i < ChopPattern::numPresets(); ++i)
    {
        const char* n = ChopPattern::presetName (i);
        if (n == nullptr || n[0] == '\0') namesOk = false;
        else
        {
            for (const auto& s : seen) if (s == n) distinct = false;
            seen.push_back (n);
        }
    }
    check (namesOk, "presets: every preset has a name");
    check (distinct, "presets: names are unique");
    check (std::string (ChopPattern::presetName (0)) == "Stutter 1/8" &&
           std::string (ChopPattern::presetName (1)) == "Stutter 1/16" &&
           std::string (ChopPattern::presetName (2)) == "Gate 1/16" &&
           std::string (ChopPattern::presetName (3)) == "Tape Stop" &&
           std::string (ChopPattern::presetName (4)) == "Backspin" &&
           std::string (ChopPattern::presetName (5)) == "Reverse Swell" &&
           std::string (ChopPattern::presetName (6)) == "Pitch Bounce" &&
           std::string (ChopPattern::presetName (7)) == "Glitch Chaos",
           "presets: the 8 documented preset names are exact");

    bool presetsUsable = true;
    for (int i = 0; i < ChopPattern::numPresets(); ++i)
    {
        ChopPattern p = ChopPattern::makePreset (i);
        if (! p.enabled) presetsUsable = false;
        StutterEngine eng;
        eng.prepare (48000, 2, 2);
        std::vector<float> bl (256), br (256);
        float* io[2] = { bl.data(), br.data() };
        for (int b = 0; b < 400; ++b)
        {
            for (int k = 0; k < 256; ++k) { bl[(size_t) k] = 0.4f * std::sin ((float) (b * 256 + k) * 0.05f); br[(size_t) k] = bl[(size_t) k]; }
            eng.process (io, 2, 256, (double) b * 256.0 * (120.0 / (60.0 * 48000.0)), 120.0, p);
            if (! allFinite (bl) || ! allFinite (br)) presetsUsable = false;
        }
    }
    check (presetsUsable, "presets: every preset runs clean through the engine");

    // out of range indices must not crash
    ChopPattern wrapped = ChopPattern::makePreset (ChopPattern::numPresets() + 3);
    check (wrapped.enabled, "presets: out-of-range index is wrapped safely");
    check (ChopPattern::presetName (-1) != nullptr, "presets: negative index is wrapped safely");

    // op names
    const char* expected[(int) StepOp::NUM_OPS] = {
        "off", "play", "stutter", "stutter-rev", "reverse", "tape-stop",
        "backspin", "pitch-up", "pitch-down", "bitcrush", "gate"
    };
    bool opNamesOk = true;
    for (int i = 0; i < (int) StepOp::NUM_OPS; ++i)
        if (std::string (stepOpName ((StepOp) i)) != expected[i]) opNamesOk = false;
    check (opNamesOk, "stepOpName returns the documented lowercase names");
}

// ---------------------------------------------------------------- (9) performance

static void testRealtimePerformance()
{
    const double sr = 48000.0;
    const double bpm = 128.0;
    const int    total = (int) (10.0 * sr);      // 10 s stereo
    const int    block = 512;

    StutterEngine eng;
    eng.prepare (sr, 2, 12);
    ChopPattern pat = ChopPattern::makePreset (7);      // Glitch Chaos (busy)
    pat.enabled = true;

    std::vector<float> bl ((size_t) block), br ((size_t) block);
    float* io[2] = { bl.data(), br.data() };
    for (int i = 0; i < block; ++i) { bl[(size_t) i] = std::sin ((float) i * 0.1f) * 0.5f; br[(size_t) i] = bl[(size_t) i]; }

    auto t0 = std::chrono::high_resolution_clock::now();
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = std::min (block, total - pos);
        eng.process (io, 2, n, (double) pos * (bpm / (60.0 * sr)), bpm, pat);
    }
    auto t1 = std::chrono::high_resolution_clock::now();
    const double secs = std::chrono::duration<double> (t1 - t0).count();
    const double factor = 10.0 / (secs > 0.0 ? secs : 1e-9);

    std::printf ("      10 s stereo @48k processed in %.2f ms (%.0fx realtime)\n", secs * 1000.0, factor);
    check (factor >= 20.0, "9) 10 s stereo busy pattern is >= 20x realtime",
           std::to_string (factor) + "x");
}

// ---------------------------------------------------------------- extra checks

static void testMonoAndSync()
{
    // mono
    StutterEngine eng;
    eng.prepare (48000, 1, 1);
    ChopPattern pat = ChopPattern::makePreset (3);   // Tape Stop
    std::vector<float> b (256);
    float* io[1] = { b.data() };
    bool ok = true;
    for (int i = 0; i < 800; ++i)
    {
        for (int k = 0; k < 256; ++k) b[(size_t) k] = (float) (0.5 * std::sin ((double) (i * 256 + k) * 0.07));
        eng.process (io, 1, 256, (double) i * 256.0 * (120.0 / (60.0 * 48000.0)), 120.0, pat);
        if (! allFinite (b)) ok = false;
    }
    check (ok, "mono: engine processes a single channel cleanly");

    // free-running (sync = false) advances on its own
    StutterEngine freeEng;
    freeEng.prepare (48000, 2, 1);
    ChopPattern freePat = ChopPattern::makePreset (2);   // Gate 1/16
    freePat.sync = false;
    std::vector<float> bl (64, 1.0f), br (64, 1.0f);
    float* io2[2] = { bl.data(), br.data() };
    float minOut = 1.0f, maxOut = 0.0f;
    for (int i = 0; i < 400; ++i)
    {
        bl.assign (64, 1.0f); br.assign (64, 1.0f);
        freeEng.process (io2, 2, 64, 0.0, 120.0, freePat);      // constant transport beat
        for (int k = 0; k < 64; ++k) { minOut = std::min (minOut, bl[(size_t) k]); maxOut = std::max (maxOut, bl[(size_t) k]); }
    }
    check (minOut < 0.01f && maxOut > 0.9f, "sync=false: pattern free-runs on its own clock",
           "min=" + std::to_string (minOut) + " max=" + std::to_string (maxOut));

    // bypass keeps the ring fed and passes audio untouched
    StutterEngine bp;
    bp.prepare (48000, 2, 1);
    ChopPattern off = ChopPattern::makePreset (0);
    std::vector<float> x (2048);
    for (int k = 0; k < 2048; ++k) x[(size_t) k] = (float) (0.5 * std::sin ((double) k * 0.2));
    std::vector<float> bl2 = x, br2 = x;
    float* io3[2] = { bl2.data(), br2.data() };
    bp.setBypass (true);
    bp.process (io3, 2, 2048, 0.0, 120.0, off);                // bypassed, pattern enabled
    bool exact = (bl2 == x && br2 == x);
    bp.setBypass (false);
    // now the ring holds 2048 samples -> a 240 sample stutter window must replay them
    ChopPattern stut;
    stut.enabled = true;
    stut.stepsPerBeat = 4;
    stut.stutterBeats = 0.01f;                                 // 240 samples at 120 bpm
    for (int i = 0; i < ChopPattern::kSteps; ++i) stut.steps[i] = StepOp::Stutter;
    std::vector<float> bl3 (512, 0.0f), br3 (512, 0.0f);
    float* io4[2] = { bl3.data(), br3.data() };
    bp.process (io4, 2, 512, 0.0, 120.0, stut);
    bool hasSignal = false;
    for (int k = 64; k < 512; ++k) if (std::fabs (bl3[(size_t) k]) > 1e-4f) hasSignal = true;
    check (exact, "bypass: input passes through untouched");
    check (hasSignal, "bypass: ring is still written while bypassed (enable mid-stream works)");
}

int main()
{
    std::printf ("=== VoltVox chop / slicer tests ===\n");

    testStutterPeriodic();
    testOff();
    testPlayPassthrough();
    testTapeStop();
    testBackspin();
    testAllOpsFinite();

    std::vector<int> onsets;
    testOnsetDetection (onsets, 48000.0);
    testAutoChopPattern (onsets);
    testPresetsAndNames();
    testRealtimePerformance();
    testMonoAndSync();

    std::printf ("=== %d checks, %d failures ===\n", gChecks, gFails);
    return gFails == 0 ? 0 : 1;
}

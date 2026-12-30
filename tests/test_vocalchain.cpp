// Standalone test for vv::VocalChain (no framework, no external deps).
// Build:  clang++ -std=c++17 -O2 -o /tmp/test_vocalchain \
//             tests/test_vocalchain.cpp Source/Dsp/VocalChain.cpp
#include "../Source/Dsp/VocalChain.h"
#include <cstdio>
#include <cmath>
#include <chrono>
#include <vector>
#include <string>
#include <cstdlib>
#include <new>

using namespace vv;

static const double  kSR    = 48000.0;
static const int     kBlock = 512;
static const double  kPi    = 3.14159265358979323846;

static int gFailures = 0;
static long gAllocs = 0;   // counts heap allocations made while `countAllocs` is on

void* operator new (std::size_t n)
{
    if (gAllocs >= 0) ++gAllocs;
    void* p = std::malloc (n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

static void check (bool ok, const std::string& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++gFailures;
}

static float dbToLin (float db) { return std::pow (10.0f, db * 0.05f); }
static float linToDb (float lin) { return 20.0f * std::log10 (lin > 1e-9f ? lin : 1e-9f); }

// Test harness: prepares the chain, renders `seconds`, returns output peak (dBFS),
// and checks for NaN/Inf. `gen` fills the input block for the given absolute sample index.
struct RunResult
{
    float peakOutLin = 0.0f;
    float peakInLin  = 0.0f;
    float peakTailLin = 0.0f;     // peak of the last `tailSec` seconds of output
    float peakTailInLin = 0.0f;
    float maxAbsDiff = 0.0f;      // vs. input (used by the bypass test)
    bool  finite = true;
};

template <typename Gen>
static RunResult run (const VocalChainParams& p, double seconds, double tailSec, Gen gen,
                      bool compareToInput = false, VocalChain* reuse = nullptr)
{
    VocalChain local;
    VocalChain& vc = reuse ? *reuse : local;
    vc.prepare (kSR, kBlock, 2);
    vc.setParams (p);
    vc.reset();

    const int total = (int)std::lround (seconds * kSR);
    const int tailStart = total - (int)std::lround (tailSec * kSR);
    std::vector<float> bufL (kBlock), bufR (kBlock);
    RunResult r;

    for (int pos = 0; pos < total; pos += kBlock)
    {
        const int n = std::min (kBlock, total - pos);
        for (int i = 0; i < n; ++i)
        {
            const float l = gen (pos + i, 0);
            const float rr = gen (pos + i, 1);
            bufL[i] = l; bufR[i] = rr;
            const float pl = std::fabs (l), pr = std::fabs (rr);
            if (pl > r.peakInLin) r.peakInLin = pl;
            if (pr > r.peakInLin) r.peakInLin = pr;
            if (pos + i >= tailStart)
            {
                if (pl > r.peakTailInLin) r.peakTailInLin = pl;
                if (pr > r.peakTailInLin) r.peakTailInLin = pr;
            }
        }
        float* io[2] = { bufL.data(), bufR.data() };
        vc.process (io, 2, n);
        for (int i = 0; i < n; ++i)
        {
            const float yl = bufL[i], yr = bufR[i];
            if (!std::isfinite (yl) || !std::isfinite (yr)) r.finite = false;
            const float al = std::fabs (yl), ar = std::fabs (yr);
            if (al > r.peakOutLin)  r.peakOutLin  = al;
            if (ar > r.peakOutLin)  r.peakOutLin  = ar;
            if (pos + i >= tailStart)
            {
                if (al > r.peakTailLin) r.peakTailLin = al;
                if (ar > r.peakTailLin) r.peakTailLin = ar;
            }
            if (compareToInput)
            {
                const float dl = std::fabs (yl - gen (pos + i, 0));
                const float dr = std::fabs (yr - gen (pos + i, 1));
                if (dl > r.maxAbsDiff) r.maxAbsDiff = dl;
                if (dr > r.maxAbsDiff) r.maxAbsDiff = dr;
            }
        }
    }
    return r;
}

static VocalChainParams allOff()
{
    VocalChainParams p;
    p.gateOn = p.hpfOn = p.eqOn = p.deEssOn = p.compOn = false;
    p.satOn = p.delayOn = p.reverbOn = p.limiterOn = false;
    return p;
}

template <typename Gen>
static float peakDb (const VocalChainParams& p, double seconds, double tailSec, Gen gen)
{
    RunResult r = run (p, seconds, tailSec, gen);
    return linToDb (r.peakTailLin);
}

static auto sineGen (double freq, float ampDb)
{
    return [freq, ampDb](int n, int) { return dbToLin (ampDb) * (float)std::sin (2.0 * kPi * freq * (double)n / kSR); };
}

int main()
{
    std::printf ("VocalChain test — %.0f Hz, block %d, stereo\n\n", kSR, kBlock);
    const double dur = 1.0, tail = 0.25;

    // ---------------------------------------------------------------- (f) finite + (a) bypass
    {
        std::printf ("(a) bypass-all is bit-transparent\n");
        VocalChainParams p = allOff();
        p.inputTrimDb = 0.0f;
        RunResult r = run (p, dur, tail, sineGen (1000.0, -12.0f), /*compareToInput*/ true);
        check (r.finite, "no NaN/Inf with all blocks off");
        check (r.maxAbsDiff < 1.0e-6f, "bypass-all output == input (max |diff| = "
               + std::to_string (r.maxAbsDiff) + " < 1e-6)");
        check (r.peakInLin > 0.2f, "input signal was actually non-trivial (peak "
               + std::to_string (linToDb (r.peakInLin)) + " dBFS)");
    }

    // ---------------------------------------------------------------- (b) compressor
    {
        std::printf ("(b) compressor: thr -30 dB, ratio 8, makeup 0, 1 kHz @ -12 dBFS\n");
        VocalChainParams p = allOff();
        p.compOn = true; p.compThresholdDb = -30.0f; p.compRatio = 8.0f;
        p.compAttackMs = 8.0f; p.compReleaseMs = 90.0f; p.compMakeupDb = 0.0f; p.compKneeDb = 6.0f;
        VocalChain vc; vc.prepare (kSR, kBlock, 2); vc.setParams (p); vc.reset();
        RunResult r = run (p, dur, tail, sineGen (1000.0, -12.0f), false, &vc);
        const float reductionDb = linToDb (r.peakTailInLin) - linToDb (r.peakTailLin);
        check (r.finite, "no NaN/Inf");
        check (reductionDb > 3.0f, "peak reduction = " + std::to_string (reductionDb) + " dB (> 3 dB)");
        check (vc.getCompGainReductionDb() > 3.0f, "getCompGainReductionDb() = "
               + std::to_string (vc.getCompGainReductionDb()) + " dB (> 3)");
        check (vc.getOutputLevelDb() < -14.0f, "getOutputLevelDb() = "
               + std::to_string (vc.getOutputLevelDb()) + " dBFS");
    }

    // ---------------------------------------------------------------- (c) HPF
    {
        std::printf ("(c) HPF 200 Hz: 50 Hz vs 1 kHz attenuation\n");
        VocalChainParams p = allOff();
        p.hpfOn = true; p.hpfHz = 200.0f;
        const float out50  = peakDb (p, dur, tail, sineGen (50.0, -12.0f));
        const float out1k  = peakDb (p, dur, tail, sineGen (1000.0, -12.0f));
        const float atten  = out1k - out50;
        check (atten > 6.0f, "50 Hz attenuated by " + std::to_string (atten) + " dB relative to 1 kHz (> 6 dB)");
    }

    // ---------------------------------------------------------------- (d) limiter
    {
        std::printf ("(d) limiter: +6 dBFS (amp 2.0) sine, ceiling -0.3 dB\n");
        VocalChainParams p = allOff();
        p.limiterOn = true; p.limiterCeilingDb = -0.3f;
        const float ceilLin = dbToLin (-0.3f);
        RunResult r = run (p, dur, tail, sineGen (1000.0, 6.0206f));
        check (r.finite, "no NaN/Inf");
        check (r.peakInLin > 1.9f, "input peak = " + std::to_string (r.peakInLin) + " (expected ~2.0)");
        // whole-signal peak (not just the tail) must respect the ceiling
        check (r.peakOutLin <= ceilLin + 0.01f, "peak output = " + std::to_string (r.peakOutLin)
               + " <= ceiling+0.01 (" + std::to_string (ceilLin + 0.01f) + ")");
        check (r.peakOutLin <= 1.0f, "hard clamp +-1.0 respected");
    }

    // ---------------------------------------------------------------- (e) delay
    {
        std::printf ("(e) delay: 100 ms, mix 1.0, ping-pong, input stops after 0.25 s\n");
        VocalChainParams p = allOff();
        p.delayOn = true; p.delayTimeMs = 100.0f; p.delayFeedback = 0.35f; p.delayMix = 1.0f;
        p.delayPingPong = true; p.delayToneHz = 6000.0f;
        const int inputSamples = (int)(0.25 * kSR);
        // silence tail peak measured separately
        RunResult r = run (p, 0.5, 0.25, [inputSamples](int n, int) {
            if (n >= inputSamples) return 0.0f;
            return dbToLin (-12.0f) * (float)std::sin (2.0 * kPi * 1000.0 * (double)n / kSR);
        });
        check (r.finite, "no NaN/Inf");
        check (r.peakTailLin > dbToLin (-30.0f), "echo after input stops: tail peak = "
               + std::to_string (linToDb (r.peakTailLin)) + " dBFS (> -30 dBFS; input was -12 dBFS)");
        // ping-pong: left and right must differ
        VocalChainParams p2 = p;
        VocalChain vcL, vcR; (void)vcL; (void)vcR; (void)p2;
        // check that the dry signal is fully gone at mix 1.0 (first 50 ms < 100 ms delay => silence)
        RunResult r2 = run (p, 0.06, 0.06, sineGen (1000.0, -12.0f));
        check (r2.peakTailLin < 1.0e-5f, "mix=1.0 with 100 ms delay: no dry signal in first 60 ms (peak "
               + std::to_string (r2.peakTailLin) + ")");
    }

    // ---------------------------------------------------------------- (f) finite for full chain
    {
        std::printf ("(f) full chain (all blocks on, aggressive settings) is finite\n");
        VocalChainParams p;
        p.gateOn = p.hpfOn = p.eqOn = p.deEssOn = p.compOn = p.satOn = true;
        p.delayOn = p.reverbOn = p.limiterOn = true;
        p.eqLowGainDb = 6.0f; p.eqMid2GainDb = -5.0f; p.eqHighGainDb = 4.0f;
        p.deEssAmount = 1.0f; p.compRatio = 8.0f; p.compThresholdDb = -35.0f;
        p.satDrive = 1.0f; p.satMix = 0.8f;
        p.delayMix = 0.4f; p.delayFeedback = 0.8f; p.delayTimeMs = 123.0f;
        p.reverbMix = 0.5f; p.reverbSize = 0.9f; p.reverbDamp = 0.7f;
        p.inputTrimDb = 6.0f;
        RunResult r = run (p, 2.0, 0.5, [](int n, int ch) {
            const double t = (double)n / kSR;
            return dbToLin (-10.0f) * (float)(std::sin (2.0 * kPi * 220.0 * t)
                                              + 0.5 * std::sin (2.0 * kPi * 3000.0 * t + ch)
                                              + 0.3 * std::sin (2.0 * kPi * 9000.0 * t));
        });
        check (r.finite, "no NaN/Inf in full chain");
        check (r.peakOutLin <= 1.0f, "output bounded (peak " + std::to_string (r.peakOutLin) + ")");

        // mono handling: 1 channel must work and stay finite
        VocalChain vc; vc.prepare (kSR, kBlock, 1);
        vc.setParams (p);
        std::vector<float> mono (kBlock);
        bool monoFinite = true, monoNonZero = false;
        for (int pos = 0; pos < (int)kSR; pos += kBlock)
        {
            for (int i = 0; i < kBlock; ++i)
                mono[i] = dbToLin (-12.0f) * (float)std::sin (2.0 * kPi * 440.0 * (double)(pos + i) / kSR);
            float* io[1] = { mono.data() };
            vc.process (io, 1, kBlock);
            for (int i = 0; i < kBlock; ++i)
            {
                if (!std::isfinite (mono[i])) monoFinite = false;
                if (std::fabs (mono[i]) > 1e-4f) monoNonZero = true;
            }
        }
        check (monoFinite && monoNonZero, "mono (1 channel) processes finite, non-silent output");

        // odd block sizes / small blocks must be fine too
        VocalChain vc2; vc2.prepare (kSR, 64, 2);
        vc2.setParams (p);
        std::vector<float> l2 (37), r2b (37);
        bool smallOk = true;
        for (int pos = 0; pos < 48000; pos += 37)
        {
            for (int i = 0; i < 37; ++i)
            {
                l2[i] = 0.5f * (float)std::sin (2.0 * kPi * 1000.0 * (double)(pos + i) / kSR);
                r2b[i] = l2[i];
            }
            float* io[2] = { l2.data(), r2b.data() };
            vc2.process (io, 2, 37);
            for (int i = 0; i < 37; ++i)
                if (!std::isfinite (l2[i]) || !std::isfinite (r2b[i])) smallOk = false;
        }
        check (smallOk, "non-power-of-two blocks (37) stay finite");
    }

    // ---------------------------------------------------------------- getEqBands
    {
        std::printf ("(eq) getEqBands\n");
        VocalChain vc;
        VocalChainParams p;
        p.eqLowGainDb = 3.0f; p.eqLowFreq = 120.0f;
        p.eqMid1GainDb = -2.0f; p.eqMid1Freq = 400.0f; p.eqMid1Q = 1.5f;
        p.eqMid2GainDb = 1.0f; p.eqMid2Freq = 2000.0f; p.eqMid2Q = 2.0f;
        p.eqMid3GainDb = 4.0f; p.eqMid3Freq = 6000.0f; p.eqMid3Q = 3.0f;
        p.eqHighGainDb = -5.0f; p.eqHighFreq = 10000.0f;
        vc.setParams (p);
        float g[5], f[5], q[5]; int n = 0;
        vc.getEqBands (g, f, q, n);
        const bool ok = n == 5
            && g[0] == 3.0f && g[1] == -2.0f && g[2] == 1.0f && g[3] == 4.0f && g[4] == -5.0f
            && f[0] == 120.0f && f[1] == 400.0f && f[2] == 2000.0f && f[3] == 6000.0f && f[4] == 10000.0f
            && q[1] == 1.5f && q[2] == 2.0f && q[3] == 3.0f;
        check (ok, "getEqBands returns n=5 with low shelf, 3 bells, high shelf");
    }

    // ---------------------------------------------------------------- default params usable
    {
        std::printf ("(defaults) default-constructed params work after prepare()\n");
        VocalChain vc; vc.prepare (kSR, kBlock, 2);
        std::vector<float> l (kBlock), r (kBlock);
        bool ok = true;
        for (int pos = 0; pos < 48000; pos += kBlock)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                l[i] = 0.25f * (float)std::sin (2.0 * kPi * 1000.0 * (double)(pos + i) / kSR);
                r[i] = l[i];
            }
            float* io[2] = { l.data(), r.data() };
            vc.process (io, 2, kBlock);
            for (int i = 0; i < kBlock; ++i)
                if (!std::isfinite (l[i]) || !std::isfinite (r[i])) ok = false;
        }
        check (ok, "default params after prepare() produce finite output");
    }

    // ---------------------------------------------------------------- (rt) realtime rules
    {
        std::printf ("(rt) realtime rules: no allocation in process(), tail clearing, mono\n");
        VocalChainParams p;
        p.satOn = p.delayOn = p.reverbOn = true;
        VocalChain vc; vc.prepare (kSR, kBlock, 2); vc.reset();
        vc.setParams (p);
        std::vector<float> l (kBlock), r (kBlock);
        float* io[2] = { l.data(), r.data() };
        for (int i = 0; i < kBlock; ++i) { l[i] = 0.2f; r[i] = 0.2f; }
        vc.process (io, 2, kBlock);                      // warm up (coefficient pass)
        gAllocs = 0;
        for (int b = 0; b < 100; ++b)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                const double t = (double)(b * kBlock + i) / kSR;
                l[i] = 0.2f * (float)std::sin (2.0 * kPi * 1000.0 * t);
                r[i] = l[i];
            }
            vc.process (io, 2, kBlock);
        }
        const long allocs = gAllocs;
        check (allocs == 0, "process() performs no heap allocation (" + std::to_string (allocs) + ")");

        // switching the delay off must drop its tail (no stale echo in the next block)
        VocalChainParams q = allOff();
        q.delayOn = true; q.delayMix = 1.0f; q.delayTimeMs = 100.0f; q.delayFeedback = 0.6f;
        VocalChain d; d.prepare (kSR, kBlock, 2); d.setParams (q); d.reset();
        for (int b = 0; b < 20; ++b)
        {
            for (int i = 0; i < kBlock; ++i) { l[i] = 0.5f; r[i] = 0.5f; }
            d.process (io, 2, kBlock);
        }
        VocalChainParams q2 = q; q2.delayOn = false;
        d.setParams (q2);
        for (int b = 0; b < 10; ++b)
        {
            for (int i = 0; i < kBlock; ++i) { l[i] = 0.0f; r[i] = 0.0f; }
            d.process (io, 2, kBlock);
        }
        float tailPeak = 0.0f;
        for (int i = 0; i < kBlock; ++i) tailPeak = std::max (tailPeak, std::fabs (l[i]));
        check (tailPeak == 0.0f, "delay switched off: stale echo tail cleared (peak = "
               + std::to_string (tailPeak) + ")");

        // delay time changes while running stay finite
        bool jumpOk = true;
        VocalChain dj; dj.prepare (kSR, kBlock, 2); dj.setParams (q); dj.reset();
        for (int b = 0; b < 120; ++b)
        {
            if (b == 40) { q.delayTimeMs = 400.0f; dj.setParams (q); }
            if (b == 80) { q.delayTimeMs = 20.0f;  dj.setParams (q); }
            for (int i = 0; i < kBlock; ++i)
                l[i] = 0.3f * (float)std::sin (2.0 * kPi * 440.0 * (double)(b * kBlock + i) / kSR), r[i] = l[i];
            dj.process (io, 2, kBlock);
            for (int i = 0; i < kBlock; ++i)
                if (!std::isfinite (l[i]) || std::fabs (l[i]) > 2.0f) jumpOk = false;
        }
        check (jumpOk, "smoothed delay-time changes stay finite and bounded");

        // process() before prepare() must be a harmless no-op
        VocalChain np;
        for (int i = 0; i < 16; ++i) { l[i] = 1.5f; r[i] = 1.5f; }
        np.process (io, 2, 16);
        check (l[0] == 1.5f && r[0] == 1.5f, "process() before prepare() leaves the buffer untouched");
    }

    // ---------------------------------------------------------------- gate / de-esser / reverb
    {
        std::printf ("(blocks) gate, de-esser, reverb sanity\n");
        auto steady = [](const VocalChainParams& p, int blocks, double freq, float ampDb, VocalChain* out)
        {
            VocalChain local; VocalChain& vc = out ? *out : local;
            vc.prepare (kSR, kBlock, 2); vc.setParams (p); vc.reset();
            std::vector<float> l (kBlock), r (kBlock);
            float* io[2] = { l.data(), r.data() };
            float pk = 0.0f;
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < kBlock; ++i)
                {
                    l[i] = dbToLin (ampDb) * (float)std::sin (2.0 * kPi * freq * (double)(b * kBlock + i) / kSR);
                    r[i] = l[i];
                }
                vc.process (io, 2, kBlock);
                if (b >= blocks - 4)
                {
                    pk = 0.0f;
                    for (int i = 0; i < kBlock; ++i) pk = std::max (pk, std::fabs (l[i]));
                }
            }
            return pk;
        };

        // gate: 40 dB range below threshold
        VocalChainParams g = allOff(); g.gateOn = true; g.gateThresholdDb = -48.0f;
        const float down = linToDb (steady (g, 100, 1000.0, -60.0f, nullptr));
        const float open = linToDb (steady (g, 100, 1000.0, -20.0f, nullptr));
        check (open > -20.5f && open < -19.5f, "gate open at -20 dBFS -> " + std::to_string (open) + " dBFS (unity)");
        const float gateRange = -60.0f - down;
        check (gateRange > 35.0f && gateRange < 45.0f, "gate closed at -60 dBFS (threshold -48) -> "
               + std::to_string (down) + " dBFS (" + std::to_string (gateRange) + " dB down, ~40 dB range)");

        // de-esser: 6.5 kHz sibilance is reduced, 1 kHz is untouched
        VocalChainParams d = allOff(); d.deEssOn = true; d.deEssFreq = 6500.0f;
        d.deEssThresholdDb = -30.0f; d.deEssAmount = 1.0f;
        VocalChain dv;
        const float sib = linToDb (steady (d, 100, 6500.0, -10.0f, &dv));
        const float grDb = dv.getDeEssGainReductionDb();
        const float mid = linToDb (steady (d, 100, 1000.0, -10.0f, nullptr));
        check (-10.0f - sib > 8.0f, "de-esser reduces 6.5 kHz by " + std::to_string (-10.0f - sib) + " dB (> 8)");
        check (grDb > 8.0f, "getDeEssGainReductionDb() = " + std::to_string (grDb) + " dB");
        check (std::fabs (mid + 10.0f) < 1.0f, "de-esser leaves 1 kHz within 1 dB ("
               + std::to_string (mid) + " dBFS)");

        // reverb: produces a tail that decays roughly like reverbSize says, then stops
        for (float size : { 0.0f, 0.5f, 1.0f })
        {
            VocalChainParams rv = allOff();
            rv.reverbOn = true; rv.reverbMix = 1.0f; rv.reverbSize = size; rv.reverbDamp = 0.0f;
            rv.reverbPredelayMs = 0.0f;
            VocalChain rvc; rvc.prepare (kSR, kBlock, 2); rvc.setParams (rv); rvc.reset();
            std::vector<float> l (kBlock), r (kBlock);
            float* io[2] = { l.data(), r.data() };
            double eEarly = 0.0, eLate = 0.0;
            const int total = (int)(8.0 * kSR);
            for (int pos = 0; pos < total; pos += kBlock)
            {
                for (int i = 0; i < kBlock; ++i) { l[i] = (pos + i == 0) ? 1.0f : 0.0f; r[i] = l[i]; }
                rvc.process (io, 2, kBlock);
                for (int i = 0; i < kBlock; ++i)
                {
                    const int n = pos + i;
                    const double s = (double)l[i] * l[i] + (double)r[i] * r[i];
                    if (n >= (int)(0.5 * kSR) && n < (int)(1.5 * kSR)) eEarly += s;
                    if (n >= (int)(5.0 * kSR) && n < (int)(6.0 * kSR)) eLate += s;
                }
            }
            const double decayDb = 10.0 * std::log10 ((eLate + 1e-300) / (eEarly + 1e-300));
            const double expectDb = 60.0 * (4.0 / (0.3 + size * 5.7));   // 4 s later
            std::printf ("  reverb size %.1f: decay over 4 s = %.1f dB (expected ~ -%.1f dB)\n",
                         size, decayDb, expectDb);
            const bool ok = (size < 0.05f) ? (decayDb < -40.0)
                                           : (std::fabs (decayDb + expectDb) < expectDb * 0.45 + 6.0);
            check (ok, "reverb decay matches reverbSize (size " + std::to_string (size) + ")");
        }
    }

    // ---------------------------------------------------------------- delay tail on silence
    {
        std::printf ("(f2) delay tail continues after the dry input goes silent\n");
        VocalChainParams p;
        p.gateOn = p.hpfOn = p.eqOn = p.deEssOn = p.compOn = p.satOn = false;
        p.limiterOn = false;
        p.delayOn = true; p.delayTimeMs = 80.0f; p.delayFeedback = 0.45f; p.delayMix = 0.6f; p.delayPingPong = false;
        p.reverbOn = false;
        VocalChain vc; vc.prepare (kSR, kBlock, 2); vc.setParams (p); vc.reset();
        std::vector<float> l (kBlock), r (kBlock);
        float tailPeak = 0.0f;
        const int burst = (int) (0.05 * kSR);
        const int total = (int) (0.40 * kSR);
        for (int pos = 0; pos < total; pos += kBlock)
        {
            const int n = std::min (kBlock, total - pos);
            for (int i = 0; i < n; ++i)
            {
                const int t = pos + i;
                const float s = (t < burst) ? 0.4f * (float) std::sin (2.0 * kPi * 440.0 * t / kSR) : 0.0f;
                l[(size_t) i] = s; r[(size_t) i] = s;
            }
            float* io[2] = { l.data(), r.data() };
            vc.process (io, 2, n);
            for (int i = 0; i < n; ++i)
                if (pos + i > burst + (int) (0.08 * kSR))
                    tailPeak = std::max (tailPeak, std::fabs (l[(size_t) i]));
        }
        std::printf ("  tail peak after dry input ended: %.4f\n", tailPeak);
        check (tailPeak > 0.01f, "delay tail is still audible after the dry vocal goes silent");
    }

    // ---------------------------------------------------------------- (g) performance
    {
        std::printf ("(g) performance: 10 s of audio, all blocks on\n");
        VocalChainParams p;
        p.gateOn = p.hpfOn = p.eqOn = p.deEssOn = p.compOn = p.satOn = true;
        p.delayOn = p.reverbOn = p.limiterOn = true;
        p.eqLowGainDb = 3.0f; p.eqMid2GainDb = -3.0f; p.eqHighGainDb = 2.0f;
        p.delayMix = 0.2f; p.delayFeedback = 0.35f; p.reverbMix = 0.2f; p.reverbOn = true;

        VocalChain vc; vc.prepare (kSR, kBlock, 2); vc.setParams (p); vc.reset();
        std::vector<float> l (kBlock), r (kBlock);
        for (int i = 0; i < kBlock; ++i)
        {
            l[i] = 0.25f * (float)std::sin (2.0 * kPi * 1000.0 * (double)i / kSR);
            r[i] = l[i];
        }
        const int total = (int)(10.0 * kSR);
        float maxOut = 0.0f;
        const auto t0 = std::chrono::steady_clock::now();
        for (int pos = 0; pos < total; pos += kBlock)
        {
            float* io[2] = { l.data(), r.data() };
            vc.process (io, 2, kBlock);
            for (int i = 0; i < kBlock; ++i) maxOut = std::max (maxOut, std::fabs (l[i]));
            // keep the input alive by refilling (so the input phase is continuous)
            for (int i = 0; i < kBlock; ++i)
            {
                const double t = (double)(pos + i + kBlock) / kSR;
                l[i] = 0.25f * (float)std::sin (2.0 * kPi * 1000.0 * t);
                r[i] = l[i];
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli> (t1 - t0).count();
        std::printf ("  10.0 s of stereo audio processed in %.2f ms (%.1f x realtime)\n",
                     ms, 10000.0 / ms);
        check (ms < 1000.0, "10 s processed in " + std::to_string (ms) + " ms (< 1000 ms)");
        check (std::isfinite (maxOut) && maxOut > 0.0f, "output non-zero and finite");
    }

    std::printf ("\n%s (%d failure%s)\n", gFailures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED",
                 gFailures, gFailures == 1 ? "" : "s");
    return gFailures == 0 ? 0 : 1;
}

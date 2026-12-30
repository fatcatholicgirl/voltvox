// VoltVox — built-in low-CPU vocal chain (pure C++, no dependencies).
// Signal order per channel:
//   input trim -> gate -> HPF -> 5-band EQ -> de-esser -> compressor -> saturator
//   -> stereo tempo delay -> reverb -> limiter -> hard clamp
//
// Realtime rules: everything is allocated in prepare(); process() never allocates.
// All coefficients are derived once per block (updateFilters) and never per sample;
// cheap gains (input trim, makeup, dry/wet mixes, drive, limiter ceiling) and the
// delay time are smoothed per sample to avoid zipper noise.

#include "VocalChain.h"
#include <algorithm>
#include <cstdlib>

namespace vv
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

inline float  clampf (float v, float lo, float hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
inline double clampd (double v, double lo, double hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
inline float  dbToLin (float db) noexcept { return (float)std::pow (10.0, (double)db * 0.05); }
inline float  linToDb (float lin) noexcept { return 20.0f * std::log10 (lin > 1e-9f ? lin : 1e-9f); }
// one-pole smoothing coefficient for a time constant in seconds
inline float  tauCoef (double tauSec, double sr) noexcept
{
    return tauSec <= 0.0 ? 1.0f : (float)(1.0 - std::exp (-1.0 / (tauSec * sr)));
}
// flush tiny values to zero (keeps silent tails out of the denormal range)
inline float  flushDenorm (float v) noexcept
{
    return (v > -1.0e-25f && v < 1.0e-25f) ? 0.0f : v;
}

// Freeverb-ish delay lengths (samples at 44.1 kHz)
const int kCombTune[4] = { 1116, 1188, 1277, 1356 };
const int kApTune[2]   = { 556, 441 };

struct Rbq { double b0, b1, b2, a1, a2; };
} // namespace

//===========================================================================================
//  prepare / reset
//===========================================================================================
void VocalChain::clearDelayState()
{
    std::fill (delayBufL.begin(), delayBufL.end(), 0.0f);
    std::fill (delayBufR.begin(), delayBufR.end(), 0.0f);
    delayWrite = 0;
    delayToneL.reset();
    delayToneR.reset();
}

void VocalChain::clearReverbState()
{
    for (int k = 0; k < 4; ++k)
    {
        std::fill (combBufL[k].begin(), combBufL[k].end(), 0.0f);
        std::fill (combBufR[k].begin(), combBufR[k].end(), 0.0f);
        combPosL[k] = combPosR[k] = 0;
        combFiltL[k] = combFiltR[k] = 0.0f;
    }
    for (int k = 0; k < 2; ++k)
    {
        std::fill (apBufL[k].begin(), apBufL[k].end(), 0.0f);
        std::fill (apBufR[k].begin(), apBufR[k].end(), 0.0f);
        apPosL[k] = apPosR[k] = 0;
    }
    std::fill (preDelayL.begin(), preDelayL.end(), 0.0f);
    std::fill (preDelayR.begin(), preDelayR.end(), 0.0f);
    preDelayPos = 0;
    reverbDampL.reset();
    reverbDampR.reset();
}

void VocalChain::resetBlockStates (bool delayWasOn, bool reverbWasOn)
{
    (void)delayWasOn; (void)reverbWasOn;

    for (size_t c = 0; c < gateEnv.size(); ++c)
    {
        gateEnv[c] = 0.0f;
        gateGain[c] = 1.0f;
        compEnv[c] = 0.0f;
        deEssEnv[c] = 0.0f;
        deEssGainState[c] = 1.0f;
    }
    for (size_t c = 0; c < hpf.size(); ++c)
    {
        hpf[c].reset(); eqLow[c].reset(); eqM1[c].reset(); eqM2[c].reset(); eqM3[c].reset(); eqHigh[c].reset();
        deEssBP[c].reset(); deEssLow[c].reset();
    }
    satLpL = satLpR = 0.0f;
    limiterEnv = 1.0f;
    limiterPeakEnv = 0.0f;
    clearDelayState();
    clearReverbState();
    smoothedDelaySamples = 0.0f;
}

void VocalChain::prepare (double sr, int maxBlockSize, int numChannels)
{
    if (!(sr > 1000.0)) sr = 48000.0;
    sampleRate = sr;
    maxBlock   = std::max (1, maxBlockSize);
    channels   = std::max (1, std::min (2, numChannels));
    params     = pendingParams.load();
    paramsDirty.store (false, std::memory_order_relaxed);

    // Always allocate for the maximum channel count (2) so numChannels may vary per call.
    const int nAlloc = 2;

    hpf.assign    (nAlloc, Biquad());
    eqLow.assign  (nAlloc, Biquad());
    eqM1.assign   (nAlloc, Biquad());
    eqM2.assign   (nAlloc, Biquad());
    eqM3.assign   (nAlloc, Biquad());
    eqHigh.assign (nAlloc, Biquad());
    deEssBP.assign(nAlloc, Biquad());
    deEssLow.assign(nAlloc, Biquad());
    gateEnv.assign (nAlloc, 0.0f);
    gateGain.assign(nAlloc, 1.0f);
    compEnv.assign (nAlloc, 0.0f);
    deEssEnv.assign(nAlloc, 0.0f);
    deEssGainState.assign(nAlloc, 1.0f);

    // delay: max 2.0 s (+ guard samples for fractional interpolation)
    const int delayLen = (int)std::ceil (2.0 * sr) + 8;
    delayBufL.assign ((size_t)delayLen, 0.0f);
    delayBufR.assign ((size_t)delayLen, 0.0f);
    delayWrite = 0;
    delayLenSamples = delayLen;

    // reverb: comb / allpass buffers scaled from the 44.1 kHz tunings, right side spread
    const double scale = sr / 44100.0;
    const int spread = std::max (1, (int)std::lround (23.0 * scale));
    for (int k = 0; k < 4; ++k)
    {
        const int len = std::max (8, (int)std::lround ((double)kCombTune[k] * scale));
        combBufL[k].assign ((size_t)len, 0.0f);
        combBufR[k].assign ((size_t)(len + spread), 0.0f);
    }
    for (int k = 0; k < 2; ++k)
    {
        const int len = std::max (8, (int)std::lround ((double)kApTune[k] * scale));
        apBufL[k].assign ((size_t)len, 0.0f);
        apBufR[k].assign ((size_t)(len + spread), 0.0f);
    }
    const int preLen = std::max (8, (int)std::ceil (0.25 * sr) + 4);
    preDelayL.assign ((size_t)preLen, 0.0f);
    preDelayR.assign ((size_t)preLen, 0.0f);

    resetBlockStates (false, false);

    seedSmoothers();

    updateFilters (sr);
    srLastUpdated = sr;
    prevParams = params;
    firstBlock = true;
    prepared = true;
}

// Seed the smoothed parameter values to their current targets (no ramp-in transient).
void VocalChain::seedSmoothers()
{
    inTrimSm       = dbToLin (clampf (params.inputTrimDb, -60.0f, 24.0f));
    compMakeupDbSm = params.compMakeupDb;
    satMixSm       = params.satOn   ? clampf (params.satMix, 0.0f, 1.0f) : 0.0f;
    satDriveSm     = std::pow (10.0f, 18.0f * clampf (params.satDrive, 0.0f, 1.0f) * 0.05f);
    deEssMinGainSm = dbToLin (-12.0f * clampf (params.deEssAmount, 0.0f, 1.0f));
    delayMixSm     = params.delayOn  ? clampf (params.delayMix, 0.0f, 1.0f)  : 0.0f;
    reverbMixSm    = params.reverbOn ? clampf (params.reverbMix, 0.0f, 1.0f) : 0.0f;
    limCeilSm      = dbToLin (clampf (params.limiterCeilingDb, -60.0f, 0.0f));
    smoothedDelaySamples = clampf (params.delayTimeMs * 0.001f * (float)sampleRate, 1.0f,
                                   (float)std::max (1, (int)delayBufL.size() - 4));
}

void VocalChain::reset()
{
    resetBlockStates (params.delayOn, params.reverbOn);
    seedSmoothers();
    compGR.store (0.0f, std::memory_order_relaxed);
    deEssGR.store (0.0f, std::memory_order_relaxed);
    outLevelDb.store (-120.0f, std::memory_order_relaxed);
}

void VocalChain::setParams (const VocalChainParams& p)
{
    pendingParams.store (p);
    paramsDirty.store (true, std::memory_order_release);
}

//===========================================================================================
//  Coefficients (once per block / on parameter or sample-rate change)
//===========================================================================================
void VocalChain::updateFilters (double sr)
{
    if (!(sr > 1000.0)) sr = 1000.0;
    const double maxF = sr * 0.45;

    auto applyRbq = [](Biquad& bq, const Rbq& r) noexcept
    {
        bq.b0 = (float)r.b0; bq.b1 = (float)r.b1; bq.b2 = (float)r.b2;
        bq.a1 = (float)r.a1; bq.a2 = (float)r.a2;
    };

    auto hpRbq = [sr, maxF](double f, double q) -> Rbq
    {
        f = clampd (f, 10.0, maxF);
        q = clampd (q, 0.1, 20.0);
        const double w0 = 2.0 * kPi * f / sr;
        const double cs = std::cos (w0), sn = std::sin (w0);
        const double alpha = sn / (2.0 * q);
        const double b0 = (1.0 + cs) * 0.5, b1 = -(1.0 + cs), b2 = (1.0 + cs) * 0.5;
        const double a0 = 1.0 + alpha, a1 = -2.0 * cs, a2 = 1.0 - alpha;
        const double inv = 1.0 / a0;
        return { b0 * inv, b1 * inv, b2 * inv, a1 * inv, a2 * inv };
    };

    auto peakRbq = [sr, maxF](double f, double gainDb, double q) -> Rbq
    {
        f = clampd (f, 10.0, maxF);
        q = clampd (q, 0.1, 20.0);
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * f / sr;
        const double cs = std::cos (w0), sn = std::sin (w0);
        const double alpha = sn / (2.0 * q);
        const double b0 = 1.0 + alpha * A, b1 = -2.0 * cs, b2 = 1.0 - alpha * A;
        const double a0 = 1.0 + alpha / A, a1 = -2.0 * cs, a2 = 1.0 - alpha / A;
        const double inv = 1.0 / a0;
        return { b0 * inv, b1 * inv, b2 * inv, a1 * inv, a2 * inv };
    };

    auto lowShelfRbq = [sr, maxF](double f, double gainDb) -> Rbq
    {
        f = clampd (f, 10.0, maxF);
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * f / sr;
        const double cs = std::cos (w0), sn = std::sin (w0);
        const double sqA = std::sqrt (A);
        const double alpha = sn * 0.5 * std::sqrt (2.0);   // S = 1
        const double b0 =  A * ((A + 1.0) - (A - 1.0) * cs + 2.0 * sqA * alpha);
        const double b1 =  2.0 * A * ((A - 1.0) - (A + 1.0) * cs);
        const double b2 =  A * ((A + 1.0) - (A - 1.0) * cs - 2.0 * sqA * alpha);
        const double a0 =  (A + 1.0) + (A - 1.0) * cs + 2.0 * sqA * alpha;
        const double a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cs);
        const double a2 =  (A + 1.0) + (A - 1.0) * cs - 2.0 * sqA * alpha;
        const double inv = 1.0 / a0;
        return { b0 * inv, b1 * inv, b2 * inv, a1 * inv, a2 * inv };
    };

    auto highShelfRbq = [sr, maxF](double f, double gainDb) -> Rbq
    {
        f = clampd (f, 10.0, maxF);
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * f / sr;
        const double cs = std::cos (w0), sn = std::sin (w0);
        const double sqA = std::sqrt (A);
        const double alpha = sn * 0.5 * std::sqrt (2.0);   // S = 1
        const double b0 =  A * ((A + 1.0) + (A - 1.0) * cs + 2.0 * sqA * alpha);
        const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cs);
        const double b2 =  A * ((A + 1.0) + (A - 1.0) * cs - 2.0 * sqA * alpha);
        const double a0 =  (A + 1.0) - (A - 1.0) * cs + 2.0 * sqA * alpha;
        const double a1 =  2.0 * ((A - 1.0) - (A + 1.0) * cs);
        const double a2 =  (A + 1.0) - (A - 1.0) * cs - 2.0 * sqA * alpha;
        const double inv = 1.0 / a0;
        return { b0 * inv, b1 * inv, b2 * inv, a1 * inv, a2 * inv };
    };

    auto bpRbq = [sr, maxF](double f, double q) -> Rbq
    {
        f = clampd (f, 10.0, maxF);
        q = clampd (q, 0.1, 20.0);
        const double w0 = 2.0 * kPi * f / sr;
        const double cs = std::cos (w0), sn = std::sin (w0);
        const double alpha = sn / (2.0 * q);
        const double a0 = 1.0 + alpha, a1 = -2.0 * cs, a2 = 1.0 - alpha;
        const double inv = 1.0 / a0;
        return { alpha * inv, 0.0, -alpha * inv, a1 * inv, a2 * inv };
    };

    // 1-pole lowpass written into the transposed direct form II biquad
    auto onePole = [sr](Biquad& bq, double fc) noexcept
    {
        fc = clampd (fc, 1.0, sr * 0.45);
        const double c = 1.0 - std::exp (-2.0 * kPi * fc / sr);
        bq.b0 = (float)c; bq.b1 = 0.0f; bq.b2 = 0.0f;
        bq.a1 = (float)(-(1.0 - c)); bq.a2 = 0.0f;
    };

    // ---- envelope / smoothing time constants ----
    gateAttCoef  = tauCoef (0.005,  sr);
    gateRelCoef  = tauCoef (0.080,  sr);
    const double cAttMs = clampd (params.compAttackMs,  0.05, 1000.0);
    const double cRelMs = clampd (params.compReleaseMs, 1.0,  4000.0);
    compAttCoef  = tauCoef (cAttMs * 0.001, sr);
    compRelCoef  = tauCoef (cRelMs * 0.001, sr);
    deEssAttCoef = tauCoef (0.001, sr);
    deEssRelCoef = tauCoef (0.050, sr);
    limAttCoef   = tauCoef (0.0015, sr);
    limRelCoef   = tauCoef (0.080, sr);
    limEnvDecay  = (float)std::exp (-1.0 / (0.080 * sr));
    rampCoef     = tauCoef (0.010, sr);
    delayTimeCoef = tauCoef (0.040, sr);

    gateThreshLin  = dbToLin (clampf (params.gateThresholdDb, -120.0f, 0.0f));
    deEssThreshLin = dbToLin (clampf (params.deEssThresholdDb, -80.0f, 0.0f));

    for (int c = 0; c < 2; ++c)
    {
        applyRbq (hpf[c], hpRbq (params.hpfHz, 0.70710678));

        const float lowG  = params.eqLowGainDb;
        const float m1G   = params.eqMid1GainDb;
        const float m2G   = params.eqMid2GainDb;
        const float m3G   = params.eqMid3GainDb;
        const float highG = params.eqHighGainDb;

        if (std::fabs (lowG) < 1.0e-4f)  { eqLow[c].setIdentity();  eqLow[c].reset();  }
        else applyRbq (eqLow[c], lowShelfRbq (params.eqLowFreq, clampd (lowG, -24.0, 24.0)));

        if (std::fabs (m1G) < 1.0e-4f)   { eqM1[c].setIdentity();   eqM1[c].reset();   }
        else applyRbq (eqM1[c], peakRbq (params.eqMid1Freq, clampd (m1G, -24.0, 24.0), params.eqMid1Q));

        if (std::fabs (m2G) < 1.0e-4f)   { eqM2[c].setIdentity();   eqM2[c].reset();   }
        else applyRbq (eqM2[c], peakRbq (params.eqMid2Freq, clampd (m2G, -24.0, 24.0), params.eqMid2Q));

        if (std::fabs (m3G) < 1.0e-4f)   { eqM3[c].setIdentity();   eqM3[c].reset();   }
        else applyRbq (eqM3[c], peakRbq (params.eqMid3Freq, clampd (m3G, -24.0, 24.0), params.eqMid3Q));

        if (std::fabs (highG) < 1.0e-4f) { eqHigh[c].setIdentity(); eqHigh[c].reset(); }
        else applyRbq (eqHigh[c], highShelfRbq (params.eqHighFreq, clampd (highG, -24.0, 24.0)));

        // de-esser detector: bandpass at deEssFreq (Q 1.4) followed by a lowpass at the same
        // frequency for extra low rejection
        applyRbq (deEssBP[c], bpRbq (params.deEssFreq, 1.4));
        onePole (deEssLow[c], params.deEssFreq);
    }

    onePole (delayToneL, clampd (params.delayToneHz, 200.0, sr * 0.45));
    onePole (delayToneR, clampd (params.delayToneHz, 200.0, sr * 0.45));

    // saturator anti-alias 1-pole lowpass (just below Nyquist)
    {
        const double fc = sr * 0.42;
        const double c = 1.0 - std::exp (-2.0 * kPi * fc / sr);
        satLpCoef = (float)c;
    }

    // ---- reverb: decay time from reverbSize, HF damping from reverbDamp ----
    {
        const double size = clampd (params.reverbSize, 0.0, 1.0);
        // 0.3 s .. 6.0 s decay; the 1.35 factor compensates for the energy lost in the
        // damping lowpass of the comb feedback loops (measured broadband RT60).
        const double t60  = (0.3 + size * 5.7) * 1.35;
        double gSum = 0.0;
        for (int k = 0; k < 4; ++k)
        {
            const double len = (double)combBufL[k].size();
            double g = std::pow (10.0, -3.0 * len / (t60 * sr));   // RT60 from the comb length
            g = clampd (g, 0.0, 0.985);
            combFb[k] = (float)g;
            gSum += g;
        }
        // Normalize so the wet signal of a continuous, broadband input is about as loud as
        // the input (4 combs add incoherently: amplitude gain ~ 2 / sqrt(1 - g^2)).
        const double gBar = gSum / 4.0;
        const double wetGain = 2.0 / std::sqrt (std::max (1.0e-3, 1.0 - gBar * gBar));
        revInputScale = (float)(0.7 / wetGain);

        const double damp = clampd (params.reverbDamp, 0.0, 1.0);
        const double fc = 1200.0 + (1.0 - damp) * (18000.0 - 1200.0);   // 18 kHz .. 1.2 kHz
        const double c = 1.0 - std::exp (-2.0 * kPi * clampd (fc, 50.0, sr * 0.45) / sr);
        revDampAlpha = (float)(1.0 - c);
        onePole (reverbDampL, clampd (fc, 50.0, sr * 0.45));
        onePole (reverbDampR, clampd (fc, 50.0, sr * 0.45));

        const double pre = clampd (params.reverbPredelayMs * 0.001 * sr, 0.0,
                                   (double)(preDelayL.size() > 1 ? preDelayL.size() - 2 : 0));
        preDelaySamples = (int)pre;
    }
}

//===========================================================================================
//  Tempo delay (stereo, ping-pong optional, tone LP in the feedback path)
//===========================================================================================
void VocalChain::processDelay (float* const* io, int numChannels, int numSamples, double sr)
{
    if (!params.delayOn) { delayToneL.reset(); delayToneR.reset(); return; }

    const int len = (int)delayBufL.size();
    if (len < 8 || delayBufR.size() != delayBufL.size()) return;

    const float maxDelay = (float)(len - 4);
    const float targetDelay = clampf (params.delayTimeMs * 0.001f * (float)sr, 1.0f, maxDelay);
    const float fb  = clampf (params.delayFeedback, 0.0f, 0.98f);
    const float mixT = clampf (params.delayMix, 0.0f, 1.0f);
    const bool pp = params.delayPingPong;
    const bool stereo = numChannels > 1;

    if (smoothedDelaySamples < 1.0f) smoothedDelaySamples = targetDelay;

    for (int i = 0; i < numSamples; ++i)
    {
        delayMixSm += (mixT - delayMixSm) * rampCoef;
        smoothedDelaySamples += (targetDelay - smoothedDelaySamples) * delayTimeCoef;

        float rp = (float)delayWrite - smoothedDelaySamples;
        if (rp < 0.0f) rp += (float)len;
        if (rp < 0.0f) rp += (float)len;
        int i0 = (int)rp;
        if (i0 >= len) i0 -= len;
        if (i0 < 0) i0 = 0;
        int i1 = i0 + 1; if (i1 >= len) i1 -= len;
        const float frac = rp - (float)i0;

        float tapL = delayBufL[i0] + frac * (delayBufL[i1] - delayBufL[i0]);
        float tapR = delayBufR[i0] + frac * (delayBufR[i1] - delayBufR[i0]);
        if (pp) { const float t = tapL; tapL = tapR; tapR = t; }

        // tone lowpass in the feedback path (and on the wet tap)
        const float wetL = delayToneL.process (tapL);
        const float wetR = delayToneR.process (tapR);

        const float xL = io[0][i];
        const float xR = stereo ? io[1][i] : 0.0f;

        float inL, inR;
        if (pp) { inL = 0.5f * (xL + xR); inR = 0.0f; }
        else    { inL = xL;                inR = stereo ? xR : 0.0f; }

        delayBufL[delayWrite] = flushDenorm (clampf (inL + fb * wetL, -16.0f, 16.0f));
        delayBufR[delayWrite] = flushDenorm (clampf (inR + fb * wetR, -16.0f, 16.0f));
        if (++delayWrite >= len) delayWrite = 0;

        const float m = delayMixSm;
        io[0][i] = xL * (1.0f - m) + wetL * m;
        if (stereo) io[1][i] = xR * (1.0f - m) + wetR * m;
    }
}

//===========================================================================================
//  Reverb (Freeverb-style: 4 combs + 2 allpass per channel, predelay, damped feedback)
//===========================================================================================
void VocalChain::processReverb (float* const* io, int numChannels, int numSamples, double sr)
{
    (void)sr;
    if (!params.reverbOn) { reverbDampL.reset(); reverbDampR.reset(); return; }

    const int preLen = (int)preDelayL.size();
    if (preLen < 4 || combBufL[0].size() < 8) return;

    const float mixT = clampf (params.reverbMix, 0.0f, 1.0f);
    const bool stereo = numChannels > 1;
    const int preD = std::max (0, std::min (preDelaySamples, preLen - 2));

    for (int i = 0; i < numSamples; ++i)
    {
        reverbMixSm += (mixT - reverbMixSm) * rampCoef;

        const float xL = io[0][i];
        const float xR = stereo ? io[1][i] : 0.0f;

        // predelay
        preDelayL[preDelayPos] = xL;
        preDelayR[preDelayPos] = xR;
        int rp = preDelayPos - preD; if (rp < 0) rp += preLen;
        const float pL = (preD == 0) ? xL : preDelayL[rp];
        const float pR = (preD == 0) ? xR : preDelayR[rp];
        if (++preDelayPos >= preLen) preDelayPos = 0;

        const float inL = (pL * 0.75f + pR * 0.25f) * revInputScale;
        const float inR = (pR * 0.75f + pL * 0.25f) * revInputScale;

        float accL = 0.0f, accR = 0.0f;

        for (int k = 0; k < 4; ++k)
        {
            // ---- left ----
            {
                const int len = (int)combBufL[k].size();
                const int pos = combPosL[k];
                const float o = combBufL[k][pos];
                combFiltL[k] = flushDenorm (o + revDampAlpha * (combFiltL[k] - o));
                combBufL[k][pos] = flushDenorm (clampf (inL + combFiltL[k] * combFb[k], -16.0f, 16.0f));
                if (++combPosL[k] >= len) combPosL[k] = 0;
                accL += o;
            }
            // ---- right ----
            if (stereo)
            {
                const int len = (int)combBufR[k].size();
                const int pos = combPosR[k];
                const float o = combBufR[k][pos];
                combFiltR[k] = flushDenorm (o + revDampAlpha * (combFiltR[k] - o));
                combBufR[k][pos] = flushDenorm (clampf (inR + combFiltR[k] * combFb[k], -16.0f, 16.0f));
                if (++combPosR[k] >= len) combPosR[k] = 0;
                accR += o;
            }
        }

        // allpass chain (fixed 0.5 feedback)
        for (int k = 0; k < 2; ++k)
        {
            {
                const int len = (int)apBufL[k].size();
                const int pos = apPosL[k];
                const float bo = apBufL[k][pos];
                apBufL[k][pos] = flushDenorm (accL + bo * 0.5f);
                if (++apPosL[k] >= len) apPosL[k] = 0;
                accL = bo - accL;
            }
            if (stereo)
            {
                const int len = (int)apBufR[k].size();
                const int pos = apPosR[k];
                const float bo = apBufR[k][pos];
                apBufR[k][pos] = flushDenorm (accR + bo * 0.5f);
                if (++apPosR[k] >= len) apPosR[k] = 0;
                accR = bo - accR;
            }
        }

        // extra HF damping on the wet signal
        accL = reverbDampL.process (accL);
        if (stereo) accR = reverbDampR.process (accR);

        const float m = reverbMixSm;
        io[0][i] = xL * (1.0f - m) + accL * m;
        if (stereo) io[1][i] = xR * (1.0f - m) + accR * m;
    }
}

//===========================================================================================
//  Main process
//===========================================================================================
void VocalChain::process (float* const* io, int numChannels, int numSamples)
{
    if (!prepared || io == nullptr || numSamples <= 0) return;
    if (io[0] == nullptr) return;
    const int nc = (numChannels > 1 && io[1] != nullptr) ? 2 : 1;

    // ---- block-start: pick up parameter / sample-rate changes ----
    const bool dirty = paramsDirty.exchange (false, std::memory_order_acquire);
    if (dirty)
        params = pendingParams.load();
    if (dirty || srLastUpdated != sampleRate)
    {
        const bool delayOff  = prevParams.delayOn  && !params.delayOn;
        const bool reverbOff = prevParams.reverbOn && !params.reverbOn;
        if (delayOff)  { clearDelayState(); smoothedDelaySamples = 0.0f; }
        if (reverbOff) { clearReverbState(); }
        updateFilters (sampleRate);
        srLastUpdated = sampleRate;
        prevParams = params;
    }
    if (firstBlock)
    {
        firstBlock = false;
        seedSmoothers();
    }
    const bool gateOn  = params.gateOn;
    const bool hpfOn   = params.hpfOn;
    const bool eqOn    = params.eqOn;
    const bool deEssOn = params.deEssOn;
    const bool compOn  = params.compOn;
    const bool satOn   = params.satOn;
    const bool limOn   = params.limiterOn;

    // ---- per-block target values ----
    const float inTrimT      = dbToLin (clampf (params.inputTrimDb, -60.0f, 24.0f));
    const float compMakeupT  = params.compMakeupDb;
    const float satMixT      = clampf (params.satMix, 0.0f, 1.0f);
    const float satDriveT    = std::pow (10.0f, 18.0f * clampf (params.satDrive, 0.0f, 1.0f) * 0.05f);
    const float limCeilT     = dbToLin (clampf (params.limiterCeilingDb, -60.0f, 0.0f));
    const float deEssMinGain = dbToLin (-12.0f * clampf (params.deEssAmount, 0.0f, 1.0f));

    const float compThresh = params.compThresholdDb;
    const float compKnee   = clampf (params.compKneeDb, 0.0f, 24.0f);
    const float compRatio  = clampf (params.compRatio, 1.0f, 50.0f);
    const float compSlope  = 1.0f - 1.0f / compRatio;
    const float compHalfKnee = 0.5f * compKnee;

    // per-block reset of bypassed blocks (so no stale tails leak and state is clean)
    if (!gateOn)  { for (size_t c = 0; c < gateEnv.size(); ++c) { gateEnv[c] = 0.0f; gateGain[c] = 1.0f; } }
    if (!hpfOn)   { for (size_t c = 0; c < hpf.size(); ++c) hpf[c].reset(); }
    if (!eqOn)    { for (size_t c = 0; c < eqLow.size(); ++c) { eqLow[c].reset(); eqM1[c].reset(); eqM2[c].reset(); eqM3[c].reset(); eqHigh[c].reset(); } }
    if (!deEssOn) { for (size_t c = 0; c < deEssEnv.size(); ++c) { deEssEnv[c] = 0.0f; deEssGainState[c] = 1.0f; deEssBP[c].reset(); deEssLow[c].reset(); } }
    if (!compOn)  { for (size_t c = 0; c < compEnv.size(); ++c) compEnv[c] = 0.0f; }
    if (!satOn)   { satLpL = satLpR = 0.0f; }

    float blockCompGrDb = 0.0f;
    float blockDeEssGrDb = 0.0f;

    // ---- pre-delay chain, per sample ----
    for (int i = 0; i < numSamples; ++i)
    {
        // cheap parameter ramps (shared across channels)
        inTrimSm       += (inTrimT - inTrimSm) * rampCoef;
        compMakeupDbSm += (compMakeupT - compMakeupDbSm) * rampCoef;
        satMixSm       += (satMixT - satMixSm) * rampCoef;
        satDriveSm     += (satDriveT - satDriveSm) * rampCoef;
        limCeilSm      += (limCeilT - limCeilSm) * rampCoef;
        deEssMinGainSm += (deEssMinGain - deEssMinGainSm) * rampCoef;

        for (int c = 0; c < nc; ++c)
        {
            float x = io[c][i];

            // ---- input trim ----
            if (inTrimSm != 1.0f) x *= inTrimSm;

            // ---- noise gate ----
            if (gateOn)
            {
                const float a = std::fabs (x);
                float& env = gateEnv[c];
                env += (a - env) * (a > env ? gateAttCoef : gateRelCoef);
                const float target = (env >= gateThreshLin) ? 1.0f : 0.01f;   // 40 dB range
                float& g = gateGain[c];
                g += (target - g) * (target > g ? gateAttCoef : gateRelCoef);
                if (g > 1.0f - 0.5f * gateRelCoef) g = 1.0f;   // exact unity when fully open
                x *= g;
            }

            // ---- highpass (2nd order, Q 0.707) ----
            if (hpfOn) x = hpf[c].process (x);

            // ---- 5-band EQ (low shelf, 3 bells, high shelf) ----
            if (eqOn)
            {
                x = eqLow[c].process (x);
                x = eqM1[c].process (x);
                x = eqM2[c].process (x);
                x = eqM3[c].process (x);
                x = eqHigh[c].process (x);
            }

            // ---- de-esser ----
            if (deEssOn)
            {
                const float band = deEssLow[c].process (deEssBP[c].process (x));
                const float a = std::fabs (band);
                float& e = deEssEnv[c];
                e += (a - e) * (a > e ? deEssAttCoef : deEssRelCoef);

                float target = 1.0f;
                if (e > deEssThreshLin)
                    target = std::max (deEssThreshLin / (e + 1.0e-12f), deEssMinGainSm);

                float& g = deEssGainState[c];
                if (target < g) g += (target - g) * (deEssAttCoef * 4.0f);   // fast attack
                else            g += (target - g) * deEssRelCoef;            // slow release
                if (g > 1.0f) g = 1.0f;
                x *= g;

                const float grDb = -linToDb (g);
                if (grDb > blockDeEssGrDb) blockDeEssGrDb = grDb;
            }

            // ---- compressor (feed-forward peak detector, soft knee) ----
            if (compOn)
            {
                const float a = std::fabs (x);
                float& e = compEnv[c];
                e += (a - e) * (a > e ? compAttCoef : compRelCoef);

                const float lvl  = linToDb (e);
                const float over = lvl - compThresh;
                float grDb = 0.0f;
                if (over <= -compHalfKnee)      grDb = 0.0f;
                else if (over >= compHalfKnee)  grDb = over * compSlope;
                else if (compKnee > 0.0f)
                {
                    const float t = over + compHalfKnee;
                    grDb = compSlope * (t * t) / (2.0f * compKnee);
                }
                if (grDb < 0.0f) grDb = 0.0f;
                if (grDb > blockCompGrDb) blockCompGrDb = grDb;

                x *= std::pow (10.0f, (compMakeupDbSm - grDb) * 0.05f);
            }

            // ---- saturator (tanh, drive 0..18 dB, compensated, 1-pole LP, dry/wet) ----
            if (satOn)
            {
                const float d = satDriveSm;
                const float comp = (d > 0.05f) ? (1.0f / std::tanh (d)) : (1.0f / d);
                const float y = std::tanh (x * d) * comp;
                float& lp = (c == 0) ? satLpL : satLpR;
                lp += satLpCoef * (y - lp);
                const float m = satMixSm;
                if (m >= 0.9999f)      x = lp;
                else if (m <= 0.0001f) { /* leave x untouched */ }
                else                   x = x * (1.0f - m) + lp * m;
            }

            io[c][i] = x;
        }
    }

    // ---- delay and reverb operate on the whole block (need their own buffers) ----
    processDelay (io, nc, numSamples, sampleRate);
    processReverb (io, nc, numSamples, sampleRate);

    // ---- limiter + final hard clamp, and output peak metering ----
    float peak = 0.0f;
    if (limOn)
    {
        const float ceilLin = limCeilSm;
        for (int i = 0; i < numSamples; ++i)
        {
            float p = 0.0f;
            for (int c = 0; c < nc; ++c) { const float a = std::fabs (io[c][i]); if (a > p) p = a; }

            // instant-attack / 80 ms release envelope detector
            limiterPeakEnv = std::max (p, limiterPeakEnv * limEnvDecay);
            if (limiterPeakEnv < 1.0e-15f) limiterPeakEnv = 0.0f;
            float target = ceilLin / (limiterPeakEnv + 1.0e-12f);
            if (target > 1.0f) target = 1.0f;
            if (target < limiterEnv) limiterEnv += (target - limiterEnv) * limAttCoef;   // 1.5 ms attack
            else                     limiterEnv += (target - limiterEnv) * limRelCoef;   // 80 ms release
            if (limiterEnv > 1.0f) limiterEnv = 1.0f;

            for (int c = 0; c < nc; ++c)
            {
                float x = io[c][i] * limiterEnv;
                // safety: never exceed the ceiling, then hard clamp +-1.0
                if (x >  ceilLin) x =  ceilLin;
                if (x < -ceilLin) x = -ceilLin;
                if (x >  1.0f) x =  1.0f;
                if (x < -1.0f) x = -1.0f;
                io[c][i] = x;
                const float a = std::fabs (x);
                if (a > peak) peak = a;
            }
        }
    }
    else
    {
        limiterEnv = 1.0f;
        limiterPeakEnv = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            for (int c = 0; c < nc; ++c)
            {
                float x = io[c][i];
                if (x >  1.0f) x =  1.0f;
                if (x < -1.0f) x = -1.0f;
                io[c][i] = x;
                const float a = std::fabs (x);
                if (a > peak) peak = a;
            }
        }
    }

    // ---- metering ----
    if (compOn) compGR.store (blockCompGrDb, std::memory_order_relaxed);
    else        compGR.store (0.0f, std::memory_order_relaxed);
    deEssGR.store (deEssOn ? blockDeEssGrDb : 0.0f, std::memory_order_relaxed);
    outLevelDb.store (peak > 1.0e-6f ? linToDb (peak) : -120.0f, std::memory_order_relaxed);
}

//===========================================================================================
//  5-band EQ access
//===========================================================================================
void VocalChain::getEqBands (float* gainsDb, float* freqs, float* qs, int& n) const
{
    n = 5;
    const float shelfQ = 0.70710678f;
    const VocalChainParams p = pendingParams.load();
    if (gainsDb)
    {
        gainsDb[0] = p.eqLowGainDb;
        gainsDb[1] = p.eqMid1GainDb;
        gainsDb[2] = p.eqMid2GainDb;
        gainsDb[3] = p.eqMid3GainDb;
        gainsDb[4] = p.eqHighGainDb;
    }
    if (freqs)
    {
        freqs[0] = p.eqLowFreq;
        freqs[1] = p.eqMid1Freq;
        freqs[2] = p.eqMid2Freq;
        freqs[3] = p.eqMid3Freq;
        freqs[4] = p.eqHighFreq;
    }
    if (qs)
    {
        qs[0] = shelfQ;
        qs[1] = p.eqMid1Q;
        qs[2] = p.eqMid2Q;
        qs[3] = p.eqMid3Q;
        qs[4] = shelfQ;
    }
}

} // namespace vv

// VoltVox — built-in low-CPU vocal chain (pure C++, no dependencies).
// Blocks in signal order: gate -> HPF -> 5-band EQ -> de-esser -> compressor -> saturator
//                         -> tempo delay -> reverb -> limiter
#pragma once
#include <vector>
#include <cmath>
#include <atomic>
#include <cstring>
#include "../Util/SeqLock.h"

namespace vv
{
struct VocalChainParams
{
    // gate
    bool  gateOn = true;
    float gateThresholdDb = -48.0f;
    // high pass
    bool  hpfOn = true;
    float hpfHz = 90.0f;
    // EQ: low shelf, 3 bells, high shelf
    bool  eqOn = true;
    float eqLowGainDb  = 0.0f;   float eqLowFreq  = 110.0f;
    float eqMid1GainDb = 0.0f;   float eqMid1Freq = 350.0f;  float eqMid1Q = 1.0f;
    float eqMid2GainDb = 0.0f;   float eqMid2Freq = 1500.0f; float eqMid2Q = 1.0f;
    float eqMid3GainDb = 0.0f;   float eqMid3Freq = 5500.0f; float eqMid3Q = 1.0f;
    float eqHighGainDb = 0.0f;   float eqHighFreq = 9000.0f;
    // de-esser
    bool  deEssOn = true;
    float deEssFreq = 6500.0f;
    float deEssThresholdDb = -22.0f;
    float deEssAmount = 0.5f;      // 0..1 max reduction ~12 dB
    // compressor
    bool  compOn = true;
    float compThresholdDb = -20.0f;
    float compRatio = 3.0f;
    float compAttackMs = 8.0f;
    float compReleaseMs = 90.0f;
    float compMakeupDb = 0.0f;
    float compKneeDb = 6.0f;
    // saturator
    bool  satOn = false;
    float satDrive = 0.3f;         // 0..1
    float satMix = 1.0f;
    // delay
    bool  delayOn = false;
    float delayTimeMs = 300.0f;
    float delayFeedback = 0.35f;
    float delayMix = 0.2f;
    float delayToneHz = 6000.0f;
    bool  delayPingPong = true;
    // reverb
    bool  reverbOn = false;
    float reverbSize = 0.55f;      // 0..1 (decay length)
    float reverbDamp = 0.4f;       // 0..1 (hf damping)
    float reverbMix = 0.15f;
    float reverbPredelayMs = 12.0f;
    // limiter (master safety, always last)
    bool  limiterOn = true;
    float limiterCeilingDb = -0.3f;
    // input trim
    float inputTrimDb = 0.0f;
};

class VocalChain
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();
    void setParams (const VocalChainParams& p);      // UI thread: seqlock publish, audio thread copies a snapshot
    const VocalChainParams& getParams() const { return params; }
    void process (float* const* io, int numChannels, int numSamples);
    float getCompGainReductionDb() const { return compGR.load (std::memory_order_relaxed); }
    float getOutputLevelDb() const      { return outLevelDb.load (std::memory_order_relaxed); }
    float getDeEssGainReductionDb() const { return deEssGR.load (std::memory_order_relaxed); }

    // 5-band EQ access for the FST translator / presets (linear gain in dB, freq, q)
    void getEqBands (float* gainsDb, float* freqs, float* qs, int& n) const;

private:
    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        float z1 = 0, z2 = 0;
        inline float process (float x) noexcept
        {
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void reset() noexcept { z1 = z2 = 0; }
        void setIdentity() noexcept { b0 = 1; b1 = b2 = a1 = a2 = 0; }
    };

    void updateFilters (double sr);
    void processDelay (float* const* io, int numChannels, int numSamples, double sr);
    void processReverb (float* const* io, int numChannels, int numSamples, double sr);

    double sampleRate = 48000.0;
    int maxBlock = 512;
    int channels = 2;
    VocalChainParams params;                         // audio-thread snapshot
    VocalChainParams prevParams;
    SeqLock<VocalChainParams> pendingParams;         // written by the UI thread
    bool prepared = false;

    // per-channel filter state
    std::vector<Biquad> hpf, eqLow, eqM1, eqM2, eqM3, eqHigh, deEssBP, deEssLow;
    std::vector<float> gateEnv, gateGain;
    std::vector<float> compEnv, deEssEnv, deEssGainState;
    Biquad delayToneL, delayToneR, reverbDampL, reverbDampR;

    // delay buffers
    std::vector<float> delayBufL, delayBufR;
    int delayWrite = 0;
    int delayLenSamples = 0;
    float smoothedDelaySamples = 0.0f;

    // reverb: small FDN (4 combs + 2 allpass per channel)
    std::vector<float> combBufL[4], combBufR[4];
    int combPosL[4] {}, combPosR[4] {};
    float combFiltL[4] {}, combFiltR[4] {};
    std::vector<float> apBufL[2], apBufR[2];
    int apPosL[2] {}, apPosR[2] {};
    std::vector<float> preDelayL, preDelayR;
    int preDelayPos = 0;

    float limiterEnv = 1.0f;
    float satLpL = 0.0f, satLpR = 0.0f;
    std::atomic<float> compGR { 0.0f }, outLevelDb { -120.0f }, deEssGR { 0.0f };

    // ---- implementation-only state (no public API change) ----
    void resetBlockStates (bool delayWasOn, bool reverbWasOn);
    void seedSmoothers();
    void clearDelayState();
    void clearReverbState();

    std::atomic<bool> paramsDirty { false };
    double srLastUpdated = 0.0;
    bool   firstBlock = true;

    // derived, non-smoothed coefficients
    float combFb[4] {};          // per-comb feedback gains
    float revDampAlpha = 0.0f;   // 1 - one-pole coefficient for comb damping
    float revInputScale = 0.02f;
    float gateAttCoef = 0.0f,  gateRelCoef = 0.0f;
    float compAttCoef = 0.0f,  compRelCoef = 0.0f;
    float deEssAttCoef = 0.0f, deEssRelCoef = 0.0f;
    float limAttCoef = 0.0f,   limRelCoef = 0.0f, limEnvDecay = 0.999f;
    float satLpCoef = 1.0f;
    float rampCoef = 0.01f,    delayTimeCoef = 0.001f;
    float gateThreshLin = 0.004f, deEssThreshLin = 0.08f;
    float limiterPeakEnv = 0.0f;
    int   preDelaySamples = 0;

    // smoothed parameter values
    float inTrimSm = 1.0f;
    float satMixSm = 0.0f, satDriveSm = 1.0f;
    float compMakeupDbSm = 0.0f;
    float deEssMinGainSm = 1.0f;
    float delayMixSm = 0.0f, reverbMixSm = 0.0f;
    float limCeilSm = 0.966f;
};
}

// VoltVox — transient / onset detection ("auto chop") and chop pattern generation.
#pragma once
#include <vector>
#include "StutterEngine.h"

namespace vv
{
struct SliceResult
{
    std::vector<int> onsets;   // sample indices into the analysed buffer
    float peakLevel = 0.0f;
};

// Spectral-flux onset detection. sensitivity 0..1 (0.5 = default). Returns onsets in samples.
SliceResult detectOnsets (const float* const* data, int numChannels, int numSamples,
                          double sampleRate, float sensitivity, int minGapMs = 45);

// Builds a 16-step chop pattern that triggers on the detected onsets (FL-style auto chop).
ChopPattern buildAutoChopPattern (const std::vector<int>& onsets, int numSamples, double sampleRate,
                                  float bpm, int styleIndex);

const char* autoChopStyleName (int styleIndex);
int numAutoChopStyles();
}

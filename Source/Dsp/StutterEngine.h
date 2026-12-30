// VoltVox — FL "Gross Beat / Fruity Slicer" style chop + stutter engine.
// Pure C++, no dependencies. Realtime-safe (no allocation in process()).
#pragma once
#include <vector>
#include <cstdint>
#include <cmath>

namespace vv
{
enum class StepOp : uint8_t
{
    Off = 0,        // silence (gate closed)
    Play,           // normal playback of incoming audio (cuts off any stutter)
    Stutter,        // loop the last <stutterBeats> at the position where the step started
    StutterReverse, // loop the last window backwards
    Reverse,        // play the window backwards once, then hold silence-free tail
    TapeStop,       // playback rate ramps 1.0 -> 0 over the step
    Backspin,       // playback rate ramps -2.0 -> 0 over the step (vinyl backspin)
    PitchUp,        // resample at +<semitones>
    PitchDown,      // resample at -<semitones>
    Bitcrush,       // sample-hold + crush
    Gate,           // open for first <gateDuty> of the step, then silence
    NUM_OPS
};

const char* stepOpName (StepOp op);

struct ChopPattern
{
    static constexpr int kSteps = 16;
    StepOp steps[kSteps] {};
    int   stepsPerBeat = 4;          // 4 = 1/16 grid, 2 = 1/8, 8 = 1/32
    float stutterBeats = 0.25f;      // loop window length in beats (step length is 1/stepsPerBeat)
    float pitchSemitones = 5.0f;     // for PitchUp / PitchDown
    float gateDuty = 0.5f;           // 0..1 for Gate
    bool  enabled = false;           // master bypass of the chop/stutter engine
    bool  sync = true;               // pattern follows transport beat position

    static ChopPattern makePreset (int presetIndex);
    static const char* presetName (int presetIndex);
    static int numPresets();
};

class StutterEngine
{
public:
    void prepare (double sampleRate, int numChannels, int maxBufferSeconds = 12);
    void reset();
    // Writes incoming audio into the history ring, then replaces it with the time-warped result.
    // beatPosAtBlockStart is the transport position in quarter-note beats (0 = start of pattern).
    void process (float* const* io, int numChannels, int numSamples,
                  double beatPosAtBlockStart, double bpm, const ChopPattern& pat);
    void setBypass (bool shouldBypass) { bypass = shouldBypass; }
    bool isBypassed() const { return bypass; }

private:
    inline float readRing (int channel, double offsetFromWrite) const noexcept; // offset 0 = most recent sample
    void onStepChange (int stepIndex, const ChopPattern& pat) noexcept;

    double sr = 48000.0;
    int numCh = 2;
    int ringSize = 0;
    std::vector<std::vector<float>> ring;
    int writePos = 0;

    bool bypass = false;
    int lastStep = -1;
    double stepStartWrite = 0.0;   // ring write position (unwrapped) at the start of the current step
    double stepLengthSamples = 0.0;
    double stepProgress = 0.0;     // samples since step start
    double windowSamples = 0.0;    // stutter loop length in samples
    double phase = 0.0;            // read phase inside the window / effect
    double crushRate = 1.0;
    float  crushEnv = 0.0f;
    float  lastCrush[2] { 0.0f, 0.0f };
    int    crushCounter = 0;
    double unwrappedWrite = 0.0;
    StepOp currentOp = StepOp::Play;
    double fadeGain = 1.0;

    // --- private implementation state (added, not part of the public API) ---
    int    filled = 0;                 // valid samples currently held in the ring (0..ringSize)
    int    fadeLeft = 0;               // remaining samples of the step-transition fade
    double samplesPerBeatNow = 24000.0; // samples per quarter note for the current block
    double freeStepPos = 0.0;          // free-running step position (used when pat.sync == false)
    double clampWindow (double w) const noexcept;
};
}

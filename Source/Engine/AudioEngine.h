// VoltVox — audio engine: device I/O (UA Volt aware), transport, beat + vocal tracks,
// recording, vocal chain, chop/stutter, insert rack, master limiter, offline bounce.
#pragma once
#include <JuceHeader.h>
#include "Util/Utf8.h"
#include "Dsp/VocalChain.h"
#include "Dsp/StutterEngine.h"
#include "Dsp/Slicer.h"
#include "Util/SeqLock.h"

class PluginHost;

class AudioEngine final : public juce::AudioIODeviceCallback
{
public:
    explicit AudioEngine (PluginHost& hostToUse);
    ~AudioEngine() override;

    // ---- device ----
    void initialise();
    juce::AudioDeviceManager& getDeviceManager() { return deviceManager; }
    juce::StringArray getOutputDeviceNames() const;
    bool selectVoltDevice();                       // picks the UA Volt if present
    void setOutputDevice (const juce::String& name);
    void setInputChannel (int channelIndex);
    int  getInputChannel() const { return inputChannel.load(); }
    void setBufferSize (int samples);
    void setSampleRate (double rate);
    double getSampleRate() const { return sampleRate.load(); }
    int getBlockSize() const { return blockSize.load(); }
    double getCpuUsage() const { return deviceManager.getCpuUsage(); }
    double getLatencyMs() const;

    // ---- transport ----
    void play();
    void stop();
    void togglePlay() { if (isPlaying()) stop(); else play(); }
    bool isPlaying() const { return playing.load(); }
    void setRecording (bool shouldRecord);
    bool isRecording() const { return recording.load(); }
    bool consumeRecordLimitReached() { return recordLimitReached.exchange (false); }
    static constexpr double kMaxRecordSeconds = 300.0;   // 5 minutes per take
    void setPositionSeconds (double seconds);
    double getPositionSeconds() const;
    void setLoop (bool enabled, double startSec, double endSec);
    bool isLooping() const { return loopEnabled.load(); }
    double getLoopStart() const { return loopStartSec.load(); }
    double getLoopEnd() const { return loopEndSec.load(); }
    void setTempo (double bpm) { tempo.store (juce::jlimit (30.0, 300.0, bpm)); }
    double getTempo() const { return tempo.load(); }
    void setMetronome (bool on) { metronome.store (on); }
    bool isMetronomeOn() const { return metronome.load(); }
    double getBeatPhase() const;                   // 0..1 within the bar for the metronome/UI

    // ---- content ----
    bool loadBeat (const juce::File& file);
    void clearBeat();
    bool hasBeat() const { return beatLoaded.load(); }
    double getBeatLengthSeconds() const;
    int getBeatNumSamples() const { return beatLoaded.load() ? beatNumSamples.load() : 0; }
    const juce::AudioBuffer<float>& getBeat() const { return beat; }

    int getNumTakes() const { return (int) takeCount.load(); }
    const juce::AudioBuffer<float>& getTake (int index) const;
    juce::String getTakeName (int index) const;
    double getTakeLengthSeconds (int index) const;
    void removeTake (int index);
    void selectTake (int index);
    int getSelectedTake() const { return selectedTake.load(); }
    void renameTake (int index, const juce::String& newName);
    bool addTakeFromFile (const juce::File& file);
    void clearTakes();
    std::vector<juce::String> getTakeFiles() const;
    juce::String getBeatFile() const { return beatFile; }

    // ---- processing ----
    void setChainParams (const vv::VocalChainParams& p) { chainParams = p; vocalChain.setParams (p); monitorChain.setParams (p); }
    vv::VocalChainParams getChainParams() const { return chainParams; }
    vv::VocalChain& getVocalChain() { return vocalChain; }
    void setChopPattern (const vv::ChopPattern& p, int target /*0 vocal, 1 beat, 2 both*/);
    int  getChopTarget() const { return chopTarget.load(); }
    void setSlices (int which /*0 vocal, 1 beat*/, const std::vector<int>& onsets);
    std::vector<int> getSlices (int which) const;
    void setMonitor (bool on) { monitor.store (on); }
    bool isMonitoring() const { return monitor.load(); }
    void setVocalGain (float lin) { vocalGain.store (lin); }
    void setBeatGain (float lin) { beatGain.store (lin); }
    float getVocalGain() const { return vocalGain.load(); }
    float getBeatGain() const { return beatGain.load(); }

    // ---- metering ----
    float getInputPeakDb() const { return gainToDb (inputPeak.load()); }
    float getOutputPeakDb() const { return gainToDb (outputPeak.load()); }
    float getVocalReductionDb() const;
    static float gainToDb (float lin) { return lin <= 1.0e-6f ? -120.0f : 20.0f * std::log10 (lin); }

    // ---- offline ----
    bool exportMix (const juce::File& outFile, double fromSec, double toSec, bool includeVocal);
    // Renders the vocal bus only (chain + inserts + chop) for printing effects.
    bool exportVocalPrint (const juce::File& outFile);

    // ---- callbacks ----
    std::function<void()> onTakesChanged;
    std::function<void(const juce::String&)> onStatusMessage;
    std::function<void()> onRecordStopped;

private:
    struct Take
    {
        juce::String name;
        juce::String file;
        juce::AudioBuffer<float> audio;   // mono
    };

    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples, const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

    void processBlock (const float* const* in, int numIn, float* const* out, int numOut, int n);
    void prepareInternal (double sr, int maxBlock);
    void finaliseRecording();
    // Maps the selected physical input (e.g. Volt input 2) to the index it occupies in the
    // callback's packed channel array (the macOS backend only delivers the enabled channels).
    void updateInputChannelMap (juce::AudioIODevice* device = nullptr);

    PluginHost& host;
    juce::AudioDeviceManager deviceManager;
    std::atomic<bool> deviceReady { false };

    double currentSampleRate = 48000.0;
    int currentBlockSize = 512;
    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<int> blockSize { 512 };
    std::atomic<int> inputChannel { 0 };          // physical input index selected in the UI (0-based)
    std::atomic<int> inputCallbackIndex { 0 };    // packed index handed to the callback (-1 = selected input not enabled)

    std::atomic<bool> playing { false }, recording { false }, loopEnabled { false }, metronome { false }, monitor { false };
    std::atomic<int64_t> positionSamples { 0 };
    std::atomic<double> loopStartSec { 0.0 }, loopEndSec { 8.0 }, tempo { 120.0 };

    // content (message thread edits, audio thread try-locks)
    mutable juce::CriticalSection contentLock;
    juce::AudioBuffer<float> beat;                    // stereo at device rate
    std::atomic<bool> beatLoaded { false };
    std::atomic<int> beatNumSamples { 0 };
    juce::String beatFile;
    std::vector<std::unique_ptr<Take>> takes;
    std::vector<double> takeSampleRate;
    std::atomic<int> takeCount { 0 };
    std::atomic<int> selectedTake { -1 };

    // recording
    juce::AudioBuffer<float> recBuffer;
    std::atomic<int> recWritePos { 0 };
    std::atomic<int> recCapacity { 0 };
    int recordChannels = 1;

    // dsp
    vv::VocalChainParams chainParams;
    vv::VocalChain vocalChain, monitorChain;
    vv::StutterEngine vocalStutter, beatStutter;
    vv::SeqLock<vv::ChopPattern> chopPattern;
    std::atomic<int> chopTarget { 2 };
    std::atomic<bool> recordLimitReached { false };
    juce::AudioBuffer<float> vocalBuf, monitorBuf, beatBuf;
    bool beatBufReady = false;
    std::vector<int> slicesVox, slicesBeat;
    mutable juce::CriticalSection sliceLock;

    // master limiter
    float masterEnv = 1.0f;
    std::atomic<float> inputPeak { 0.0f }, outputPeak { 0.0f };
    std::atomic<float> vocalGain { 1.0f }, beatGain { 0.62f };

    std::atomic<bool> exporting { false };
    double pendingSeek = -1.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};

// VoltVox — engine regression tests (launched with --enginetest, registered as ctest "test_engine").
// Covers:
//   1. Input channel mapping: with only physical input 2 enabled the Core Audio callback delivers ONE
//      packed channel at index 0; monitoring and recording must still receive the samples.
//   2. Offline export from a stopped transport must render the timeline (not a silent file) and must
//      leave the live transport state untouched.
#include <JuceHeader.h>
#include "Engine/AudioEngine.h"
#include "Plugins/PluginHost.h"
#include <cstdio>

namespace
{
class FakeAudioDevice final : public juce::AudioIODevice
{
public:
    explicit FakeAudioDevice (juce::BigInteger activeInputBits)
        : juce::AudioIODevice ("Fake Volt", "Fake CoreAudio"), inputs (activeInputBits) {}

    juce::StringArray getOutputChannelNames() override { return { "L", "R" }; }
    juce::StringArray getInputChannelNames() override { return { "In 1", "In 2", "In 3", "In 4" }; }
    juce::Array<double> getAvailableSampleRates() override { return { 48000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 256 }; }
    int getDefaultBufferSize() override { return 256; }
    juce::String open (const juce::BigInteger& inputChannels, const juce::BigInteger&, double, int) override { inputs = inputChannels; return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start (juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return false; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return 256; }
    double getCurrentSampleRate() override { return 48000.0; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger b; b.setBit (0); b.setBit (1); return b; }
    juce::BigInteger getActiveInputChannels() const override { return inputs; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }

    juce::BigInteger inputs;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FakeAudioDevice)
};

vv::VocalChainParams transparentParams()
{
    vv::VocalChainParams p;
    p.gateOn = false; p.hpfOn = false; p.eqOn = false; p.deEssOn = false; p.compOn = false;
    p.satOn = false; p.delayOn = false; p.reverbOn = false; p.limiterOn = true;
    p.gateThresholdDb = -80.0f;
    return p;
}

void writeTone (const juce::File& f, double sr, double seconds, double freq, float amp, int channels)
{
    juce::WavAudioFormat wav;
    f.deleteFile();
    auto os = f.createOutputStream();
    if (os == nullptr) return;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.release(), sr, (unsigned int) channels, 24, {}, 0));
    if (w == nullptr) return;
    const int n = (int) (sr * seconds);
    juce::AudioBuffer<float> b (channels, n);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < n; ++i)
            b.setSample (c, i, amp * (float) std::sin (2.0 * 3.14159265 * freq * i / sr));
    w->writeFromAudioSampleBuffer (b, 0, n);
}

int failures = 0;
void check (bool ok, const juce::String& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    std::fflush (stdout);
    if (! ok) ++failures;
}
}

int runVoltVoxEngineTests()
{
    failures = 0;
    std::printf ("=== VoltVox engine regression tests ===\n");
    juce::MessageManager::getInstance();   // PluginHost::initialise uses a Timer

    PluginHost host;
    host.initialise();

    // ---------------------------------------------------------------------------------------
    std::printf ("\n-- Bug 1: input 2 selected, callback delivers 1 packed input channel\n");
    {
        AudioEngine engine (host);
        auto& cb = static_cast<juce::AudioIODeviceCallback&> (engine);

        // Device state produced by setInputChannel(1): only physical input 2 is enabled.
        juce::BigInteger onlyInput2; onlyInput2.setBit (1);
        FakeAudioDevice dev (onlyInput2);

        engine.setInputChannel (1);                      // user picks "Input 2"
        engine.setChainParams (transparentParams());
        cb.audioDeviceAboutToStart (&dev);
        engine.setMonitor (true);

        const int n = 256;
        std::vector<float> inBuf ((size_t) n);
        for (int i = 0; i < n; ++i)
            inBuf[(size_t) i] = 0.25f * (float) std::sin (2.0 * 3.14159265 * 440.0 * i / 48000.0);
        const float* ins[1] = { inBuf.data() };
        std::vector<float> outL ((size_t) n, 0.0f), outR ((size_t) n, 0.0f);
        float* outs[2] = { outL.data(), outR.data() };

        cb.audioDeviceIOCallbackWithContext (ins, 1, outs, 2, n, {});

        float outPeak = 0.0f;
        for (int i = 0; i < n; ++i)
            outPeak = juce::jmax (outPeak, std::fabs (outL[(size_t) i]), std::fabs (outR[(size_t) i]));
        const float inPeakDb = engine.getInputPeakDb();
        std::printf ("     monitor: out peak %.3f, input meter %.1f dB\n", outPeak, inPeakDb);
        check (inPeakDb > -20.0f, "input meter shows the selected input 2 signal (packed channel 0)");
        check (outPeak > 0.20f, "monitor path delivers input 2 to the output");

        // recording capture
        engine.setRecording (true);
        for (int b = 0; b < 4; ++b)
            cb.audioDeviceIOCallbackWithContext (ins, 1, outs, 2, n, {});
        engine.setRecording (false);
        const int numTakes = engine.getNumTakes();
        float takePeak = 0.0f;
        if (numTakes > 0)
        {
            const auto& t = engine.getTake (0);
            takePeak = t.getMagnitude (0, t.getNumSamples());
        }
        std::printf ("     takes: %d, take peak %.3f (%d samples)\n", numTakes, takePeak, numTakes > 0 ? engine.getTake (0).getNumSamples() : 0);
        check (numTakes == 1, "recording created one take from input 2");
        check (takePeak > 0.20f, "recorded take contains the input 2 signal");
        engine.removeTake (0);

        // Two enabled inputs, input 2 selected -> packed index 1 (samples in in[0] must NOT leak in)
        // seeking: fractional positions must round-trip (regression for the position cast bug)
        engine.setPositionSeconds (0.4);
        check (std::abs (engine.getPositionSeconds() - 0.4) < 0.001, "setPositionSeconds(0.4) stores 0.4 s, not 0");
        engine.setPositionSeconds (1.25);
        check (std::abs (engine.getPositionSeconds() - 1.25) < 0.001, "setPositionSeconds(1.25) stores 1.25 s");
        engine.setPositionSeconds (0.0);

        std::printf ("\n-- Bug 1b: inputs 1+2 enabled, input 2 selected -> packed index 1\n");
        juce::BigInteger both; both.setBit (0); both.setBit (1);
        FakeAudioDevice dev2 (both);
        engine.setInputChannel (1);
        cb.audioDeviceAboutToStart (&dev2);
        engine.setMonitor (true);

        std::vector<float> a ((size_t) n, 0.10f), b ((size_t) n, 0.45f);   // ch0 quiet, ch1 loud
        const float* ins2[2] = { a.data(), b.data() };
        cb.audioDeviceIOCallbackWithContext (ins2, 2, outs, 2, n, {});
        float p2 = 0.0f;
        for (int i = 0; i < n; ++i) p2 = juce::jmax (p2, std::fabs (outL[(size_t) i]));
        std::printf ("     monitor out peak with ch1=0.45, ch0=0.10: %.3f\n", p2);
        check (p2 > 0.40f && p2 < 0.50f, "input 2 reads packed channel 1 (not channel 0)");

        // Selected input not enabled at all -> no input, no crash
        std::printf ("\n-- Bug 1c: only input 1 enabled, input 3 selected -> no input\n");
        juce::BigInteger only1; only1.setBit (0);
        FakeAudioDevice dev3 (only1);
        engine.setInputChannel (2);
        cb.audioDeviceAboutToStart (&dev3);
        engine.setMonitor (true);
        cb.audioDeviceIOCallbackWithContext (ins2, 1, outs, 2, n, {});
        std::printf ("     input meter %.1f dB\n", engine.getInputPeakDb());
        check (engine.getInputPeakDb() <= -100.0f, "disabled input reports no signal instead of crashing");
        engine.setMonitor (false);
    }

    // ---------------------------------------------------------------------------------------
    std::printf ("\n-- Bug 2: export while transport is stopped\n");
    {
        auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("voltvox_engine_tests");
        tmp.createDirectory();
        auto beatFile = tmp.getChildFile ("beat.wav");
        auto vocalFile = tmp.getChildFile ("vocal.wav");
        auto outFile = tmp.getChildFile ("export.wav");
        writeTone (beatFile, 48000.0, 1.0, 110.0, 0.25f, 2);
        writeTone (vocalFile, 48000.0, 1.0, 330.0, 0.20f, 1);

        AudioEngine engine (host);
        auto& cb = static_cast<juce::AudioIODeviceCallback&> (engine);
        juce::BigInteger onlyInput1; onlyInput1.setBit (0);
        FakeAudioDevice dev (onlyInput1);
        cb.audioDeviceAboutToStart (&dev);
        engine.setChainParams (transparentParams());

        check (engine.loadBeat (beatFile), "beat loaded");
        check (engine.addTakeFromFile (vocalFile), "vocal take loaded");
        engine.setPositionSeconds (0.0);
        check (! engine.isPlaying(), "transport is stopped before export");

        const bool ok = engine.exportMix (outFile, 0.0, 1.0, true);
        check (ok, "exportMix returned true");

        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (outFile));
        check (r != nullptr, "export file exists and is readable");
        if (r != nullptr)
        {
            juce::AudioBuffer<float> buf (2, (int) r->lengthInSamples);
            r->read (&buf, 0, (int) r->lengthInSamples, 0, true, true);
            const float peak = buf.getMagnitude (0, buf.getNumSamples());
            const double secs = r->lengthInSamples / r->sampleRate;
            std::printf ("     exported: %.3f s, peak %.4f (%.1f dBFS)\n", secs, peak, AudioEngine::gainToDb (peak));
            check (peak > 0.05f, "exported file is not silent");
            check (std::abs (secs - 1.0) < 0.01, "exported length is 1.000 s");
            check (engine.getNumTakes() == 1 && engine.getBeatNumSamples() > 0, "content untouched by export");
        }
        check (! engine.isPlaying(), "transport still stopped after export");
        check (std::abs (engine.getPositionSeconds() - 0.0) < 0.001, "position restored after export");

        // Export while playing: renders the same, keeps playing and restores the position
        engine.setPositionSeconds (0.4);
        engine.play();
        const bool ok2 = engine.exportMix (outFile, 0.0, 0.5, true);
        check (ok2 && engine.isPlaying(), "export while playing keeps the transport playing");
        check (std::abs (engine.getPositionSeconds() - 0.4) < 0.001, "position restored after export while playing");
        std::unique_ptr<juce::AudioFormatReader> r2 (fm.createReaderFor (outFile));
        if (r2 != nullptr)
        {
            juce::AudioBuffer<float> buf (2, (int) r2->lengthInSamples);
            r2->read (&buf, 0, (int) r2->lengthInSamples, 0, true, true);
            check (buf.getMagnitude (0, buf.getNumSamples()) > 0.05f && std::abs (r2->lengthInSamples / r2->sampleRate - 0.5) < 0.01,
                   "export while playing is audible and 0.5 s long");
        }
        engine.stop();
    }

    // ---------------------------------------------------------------------------------------
    std::printf ("\n-- Delay tail survives silent gaps in the vocal\n");
    {
        auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("voltvox_engine_tests");
        tmp.createDirectory();
        auto vocalFile = tmp.getChildFile ("short-vocal.wav");
        auto outFile = tmp.getChildFile ("tail-export.wav");
        writeTone (vocalFile, 48000.0, 0.20, 440.0, 0.35f, 1);

        AudioEngine engine (host);
        auto& cb = static_cast<juce::AudioIODeviceCallback&> (engine);
        juce::BigInteger onlyInput1; onlyInput1.setBit (0);
        FakeAudioDevice dev (onlyInput1);
        cb.audioDeviceAboutToStart (&dev);

        vv::VocalChainParams p = transparentParams();
        p.delayOn = true; p.delayTimeMs = 90.0f; p.delayFeedback = 0.5f; p.delayMix = 0.7f; p.delayPingPong = false;
        engine.setChainParams (p);
        engine.setBeatGain (0.0f);
        check (engine.addTakeFromFile (vocalFile), "short vocal loaded");
        check (! engine.isPlaying(), "transport stopped before tail export");
        check (engine.exportMix (outFile, 0.0, 0.70, true), "tail export returned true");

        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (outFile));
        check (r != nullptr, "tail export is readable");
        if (r != nullptr)
        {
            juce::AudioBuffer<float> buf (2, (int) r->lengthInSamples);
            r->read (&buf, 0, (int) r->lengthInSamples, 0, true, true);
            const int tailStart = (int) (0.30 * r->sampleRate);
            float tailPeak = 0.0f;
            if (tailStart < buf.getNumSamples())
                tailPeak = buf.getMagnitude (0, tailStart, buf.getNumSamples() - tailStart);
            std::printf ("     tail peak after 0.30 s: %.4f\n", tailPeak);
            check (tailPeak > 0.01f, "exported mix keeps the delay tail after the vocal ends");
        }
    }

    std::printf ("\n=== %s ===\n", failures == 0 ? "ENGINE TESTS PASSED" : "ENGINE TESTS FAILED");
    std::fflush (stdout);
    return failures;
}

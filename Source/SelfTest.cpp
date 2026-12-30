// VoltVox — headless self-test (launched with --selftest) and UI layout dump (--dumpui).
#include <JuceHeader.h>
#include "Engine/AudioEngine.h"
#include "Plugins/PluginHost.h"
#include "Presets/FstPreset.h"
#include "Presets/FstTranslator.h"
#include "UI/MainComponent.h"
#include <cstdio>

namespace
{
void writeTestWav (const juce::File& f, double sr, double seconds)
{
    juce::WavAudioFormat wav;
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.get(), sr, 2, 24, {}, 0));
    if (w == nullptr) return;
    out.release();
    const int n = (int) (sr * seconds);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    juce::Random rng (12345);
    const int beat = (int) (sr * 0.25);       // 120 bpm 16th
    for (int i = 0; i < n; ++i)
    {
        const int ph = i % beat;
        const float env = std::exp (-ph / (sr * 0.03f));
        const float s = 0.25f * env * std::sin (2.0 * 3.14159 * 110.0 * i / sr) + 0.02f * (rng.nextFloat() - 0.5f);
        if ((i / beat) % 2 == 0)
        {
            b.setSample (0, i, s);
            b.setSample (1, i, s);
        }
    }
    w->writeFromAudioSampleBuffer (b, 0, n);
}

void dumpComponent (juce::Component& c, int depth, juce::String& out)
{
    out << juce::String::repeatedString ("  ", depth)
        << (c.getName().isEmpty() ? juce::String ("?") : c.getName())
        << " [" << c.getX() << "," << c.getY() << " " << c.getWidth() << "x" << c.getHeight() << "]\n";
    for (auto* child : c.getChildren())
        dumpComponent (*child, depth + 1, out);
}
}

int runVoltVoxSelfTest (bool dumpUi);

static int knownTypesForFormat (PluginHost& host, juce::AudioPluginFormat& fmt)
{
    int n = 0;
    for (const auto& d : host.getDescriptions()) if (d.pluginFormatName == fmt.getName()) ++n;
    return n;
}

int runVoltVoxSelfTest (bool dumpUi)
{
    juce::String report;
    int failures = 0;
    auto check = [&] (bool ok, const juce::String& what)
    {
        report << (ok ? "  [PASS] " : "  [FAIL] ") << what << "\n";
        if (! ok) ++failures;
    };

    // ---------------- UI layout dump (needs a message manager) ----------------
    if (dumpUi)
    {
        int dumpChecks = 0;
        MainComponent mc;
        mc.setSize (1280, 740);
        mc.setVisible (true);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);

        // 1) offscreen snapshot for inspection
        {
            auto img = mc.createComponentSnapshot (mc.getLocalBounds(), true, 1.0f);
            auto os = juce::File ("/tmp/voltvox_ui.png").createOutputStream();
            if (os != nullptr)
            {
                juce::PNGImageFormat png;
                png.writeImageToStream (img, *os);
            }
        }

        // 2) UTF-8 string audit: the UI text must survive as real Unicode, not as 8-bit mojibake
        {
            const juce::String good = vv::utf8 ("Load vocal WAV\xe2\x80\xa6");
            const juce::String moji (juce::CharPointer_ASCII ("Load vocal WAV\xe2\x80\xa6"));
            const int goodW = juce::GlyphArrangement::getStringWidthInt (vvui::font (13.0f), good);
            const int mojiW = juce::GlyphArrangement::getStringWidthInt (vvui::font (13.0f), moji);
            report << "utf8 audit: 'WAV\xe2\x80\xa6' has " << (int) good.length() << " chars (expect 15), width " << goodW << " px vs mojibake width " << mojiW << " px\n";
            ++dumpChecks;
            if (good.length() != 15 || goodW >= mojiW) ++failures;
        }

        // 3) text-fit audit: nothing should overflow its control
        struct FitCheck { juce::String text; float px; int boxW; };
        const FitCheck fits[] = {
            { vv::utf8 ("Plugins"), 13.5f, 64 }, { vv::utf8 ("Export\xe2\x80\xa6"), 13.5f, 66 }, { vv::utf8 ("Devices"), 13.5f, 64 }, { vv::utf8 ("Beat\xe2\x80\xa6"), 13.5f, 62 },
            { vv::utf8 ("FST\xe2\x80\xa6"), 13.5f, 54 }, { vv::utf8 ("Save"), 13.5f, 46 }, { vv::utf8 ("Open"), 13.5f, 46 }, { vv::utf8 ("Pause"), 13.5f, 56 },
            { vv::utf8 ("REC"), 13.5f, 56 }, { vv::utf8 ("Click"), 13.5f, 56 }, { vv::utf8 ("Loop"), 13.5f, 56 }, { vv::utf8 ("Stop"), 13.5f, 56 },
            { vv::utf8 ("Pass"), 11.0f, 42 }, { vv::utf8 ("UI"), 11.0f, 30 }, { vv::utf8 ("Pre"), 11.0f, 32 }, { vv::utf8 ("\xc3\x97"), 11.0f, 26 },
            { vv::utf8 ("+ Add plugin"), 11.0f, 140 }, { vv::utf8 ("Add .vst3/.component\xe2\x80\xa6"), 11.0f, 170 }, { vv::utf8 ("Open .fst preset\xe2\x80\xa6"), 11.0f, 160 },
            { vv::utf8 ("Vocal + Beat"), 12.5f, 110 }, { vv::utf8 ("stutter 1/16 (0.25 beat)"), 12.5f, 170 }, { vv::utf8 ("1/16 grid"), 12.5f, 100 },
            { vv::utf8 ("Gate Chops"), 12.5f, 160 }, { vv::utf8 ("stut"), 9.5f, 48 }, { vv::utf8 ("s-rev"), 9.5f, 48 }, { vv::utf8 ("crsh"), 9.5f, 48 },
            { vv::utf8 ("-17.7 dB"), 11.0f, 68 }, { vv::utf8 ("1200 ms"), 11.0f, 68 }, { vv::utf8 ("-0.3 dB"), 11.0f, 68 }, { vv::utf8 ("200.0:1"), 11.0f, 68 },
            { vv::utf8 ("Monitor input thru chain"), 11.0f, 198 }, { vv::utf8 ("Volt 1: ch 1 = mic, ch 2 = line/instr"), 11.0f, 198 }, { vv::utf8 ("TAKES"), 11.0f, 100 },
            { vv::utf8 ("Load vocal WAV\xe2\x80\xa6"), 13.0f, 198 }, { vv::utf8 ("X"), 13.0f, 64 }
        };
        int overflows = 0;
        for (const auto& fc : fits)
        {
            const int w = juce::GlyphArrangement::getStringWidthInt (vvui::font (fc.px), fc.text);
            if (w + 6 > fc.boxW) { ++overflows; report << "  [FIT] '" << fc.text << "' at " << fc.px << " px is " << w << " px wide, box " << fc.boxW << "\n"; }
        }
        report << "text-fit audit: " << overflows << " overflow(s) of " << (int) juce::numElementsInArray (fits) << " checks\n";
        ++dumpChecks;
        if (overflows > 0) ++failures;

        // 4) UI tree dump
        juce::String tree;
        dumpComponent (mc, 0, tree);
        juce::File ("/tmp/voltvox_ui_dump.txt").replaceWithText (tree);
        int zeroSized = 0;
        for (auto* c : mc.getChildren())
            if (c->getWidth() <= 0 || c->getHeight() <= 0) ++zeroSized;
        report << "UI dump: " << tree.length() << " chars, top-level zero-sized children: " << zeroSized << " -> /tmp/voltvox_ui_dump.txt\n";
        ++dumpChecks;
        if (zeroSized > 0) ++failures;

        // 5) session round-trip
        auto sess = juce::File ("/tmp/voltvox_session_roundtrip.vvox");
        const bool saved = mc.saveSessionFile (sess);
        const bool loaded = mc.loadSessionFile (sess);
        report << "session round-trip: save=" << (saved ? "ok" : "FAIL") << " load=" << (loaded ? "ok" : "FAIL") << " size=" << sess.getSize() << "\n";
        report << "=== " << (failures == 0 && saved && loaded ? "UI CHECKS PASSED" : "UI FAILURES") << " ===\n";
        std::printf ("%s", report.toRawUTF8());
        std::fflush (stdout);
        juce::ignoreUnused (dumpChecks);
        return failures + (saved && loaded ? 0 : 1);
    }

    report << "=== VoltVox self-test ===\n";
    PluginHost host;
    host.initialise();
    {
        // wait for the initial scan to finish (max 60 s)
        const auto start = juce::Time::getMillisecondCounter();
        while (host.isScanning() && juce::Time::getMillisecondCounter() - start < 60000)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        report << "Plugins registered: " << host.getNumDescriptions() << "\n";
        {
            auto& fm = host.getFormatManager();
            for (int fi = 0; fi < fm.getNumFormats(); ++fi)
            {
                auto* fmt = fm.getFormat (fi);
                report << "  format " << fmt->getName() << " locations=";
                const auto locs = fmt->getDefaultLocationsToSearch();
                for (int li = 0; li < locs.getNumPaths(); ++li) report << locs[li].getFullPathName() << ";";
                report << " types=" << knownTypesForFormat (host, *fmt) << "\n";
            }
            juce::PluginDescription probe;
            const bool hit = host.findMatching ("WaveShell-VST 9.2_x64", probe);
            report << "  probe WaveShell -> " << (hit ? probe.name + " [" + probe.pluginFormatName + "]" : juce::String ("no match")) << "\n";
        }
        const auto descs = host.getDescriptions();
        for (int i = 0; i < juce::jmin (12, descs.size()); ++i)
            report << "   " << descs[i].name << "  [" << descs[i].pluginFormatName << "]\n";
    }

    AudioEngine engine (host);
    engine.initialise();
    juce::MessageManager::getInstance()->runDispatchLoopUntil (300);

    auto* dev = engine.getDeviceManager().getCurrentAudioDevice();
    report << "Audio device: " << (dev != nullptr ? dev->getName() : juce::String ("none"))
           << "  rate=" << engine.getSampleRate() << "  buffer=" << engine.getBlockSize()
           << "  latency=" << juce::String (engine.getLatencyMs(), 2) << " ms  type=" << (dev != nullptr ? dev->getTypeName() : juce::String()) << "\n";
    const bool hardwareRequired = juce::SystemStats::getEnvironmentVariable ("VOLTVOX_REQUIRE_HARDWARE", {}) == "1";
    if (dev == nullptr)
    {
        report << "  [SKIP] audio device opened (no device on this machine)\n";
        if (hardwareRequired) check (false, "audio device opened");
    }
    else
    {
        check (true, "audio device opened");
        if (dev->getName().containsIgnoreCase ("Volt"))
            check (true, "UA Volt device is active: " + dev->getName());
        else
            report << "  [SKIP] UA Volt device is active: " << dev->getName() << "\n";
    }

    // ---------------- beat + vocal content ----------------
    auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("voltvox_selftest");
    tmpDir.createDirectory();
    auto beatFile = tmpDir.getChildFile ("beat.wav");
    writeTestWav (beatFile, engine.getSampleRate(), 4.0);
    check (engine.loadBeat (beatFile), "beat WAV loaded");
    check (engine.hasBeat() && engine.getBeatLengthSeconds() > 3.5, "beat length = " + juce::String (engine.getBeatLengthSeconds(), 2) + " s");

    if (dev != nullptr)
    {
        engine.setRecording (true);
        engine.setPositionSeconds (0.0);
        // feed the device input path by sleeping briefly while recording (monitor is off so silence is fine)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (1500);
        engine.setRecording (false);
        report << "Takes after recording: " << engine.getNumTakes() << " (" << (engine.getNumTakes() > 0 ? engine.getTakeName (0) : juce::String ("none")) << ")\n";
        if (engine.getNumTakes() > 0)
            report << "   take length " << juce::String (engine.getTakeLengthSeconds (0), 2) << " s at " << engine.getSampleRate() << " Hz\n";
    }
    else
    {
        report << "  [SKIP] live recording (no audio device)\n";
    }

    check (engine.addTakeFromFile (beatFile), "vocal take loaded from file");

    // ---------------- vocal chain + chop + offline bounce ----------------
    vv::VocalChainParams p;
    p.compOn = true; p.compThresholdDb = -24.0f; p.compRatio = 4.0f; p.compMakeupDb = 4.0f;
    p.eqOn = true; p.eqMid2GainDb = 4.0f; p.eqHighGainDb = 3.0f;
    p.deEssOn = true; p.reverbOn = true; p.reverbMix = 0.15f; p.delayOn = true; p.delayMix = 0.2f;
    engine.setChainParams (p);

    const auto sel = engine.getSelectedTake();
    const auto& take = engine.getTake (sel);
    std::vector<const float*> chans { take.getReadPointer (0) };
    const auto sliceResult = vv::detectOnsets (chans.data(), 1, take.getNumSamples(), engine.getSampleRate(), 0.5f, 45);
    const auto& onsets = sliceResult.onsets;
    report << "Onset detection on test take: " << (int) onsets.size() << " onsets\n";
    check (onsets.size() >= 4, "auto-chop found transients");
    engine.setSlices (0, onsets);
    auto pat = vv::buildAutoChopPattern (onsets, take.getNumSamples(), engine.getSampleRate(), engine.getTempo(), 0);
    pat.enabled = true;
    engine.setChopPattern (pat, 2);
    engine.setMonitor (false);

    auto mixFile = tmpDir.getChildFile ("mix.wav");
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    const bool exported = engine.exportMix (mixFile, 0.0, 4.0, true);
    const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
    report << "Offline bounce: " << (exported ? "ok" : "FAILED") << " in " << juce::String (ms, 0) << " ms for 4.0 s (" << juce::String (4000.0 / juce::jmax (1.0, ms), 1) << "x realtime)\n";
    check (exported, "offline mix rendered");

    if (exported)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (mixFile));
        double peak = 0.0, rms = 0.0;
        if (r != nullptr)
        {
            juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
            r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
            peak = b.getMagnitude (0, b.getNumSamples());
            rms = std::sqrt (b.getRMSLevel (0, 0, b.getNumSamples()) * b.getRMSLevel (0, 0, b.getNumSamples()));
        }
        report << "   rendered peak " << juce::String (AudioEngine::gainToDb ((float) peak), 2) << " dBFS, length " << (r != nullptr ? juce::String (r->lengthInSamples / r->sampleRate, 2) : juce::String ("?")) << " s\n";
        check (peak > 0.01 && peak <= 1.0, "bounce is audible and does not clip");
    }

    // ---------------- FST presets ----------------
    report << "FST import:\n";
    auto presetDir = juce::File::getCurrentWorkingDirectory().getChildFile ("tests/fixtures");
    if (! presetDir.isDirectory())
        presetDir = juce::File::getSpecialLocation (juce::File::currentApplicationFile).getChildFile ("Contents/Resources/fixtures");
    const auto extraDir = juce::SystemStats::getEnvironmentVariable ("VOLTVOX_FST_DIR", {});
    if (extraDir.isNotEmpty())
        presetDir = juce::File (extraDir);

    if (presetDir.isDirectory())
    {
        int files = 0, okFiles = 0;
        for (const auto& entry : juce::RangedDirectoryIterator (presetDir, false, "*.fst"))
        {
            const auto f = entry.getFile();
            if (f.getFileName().containsIgnoreCase ("truncated"))
                continue;
            ++files;
            auto preset = vv::fst::loadFile (f.getFullPathName().toStdString());
            if (! preset.valid) { report << "  [FAIL] " << f.getFileName() << ": " << juce::String (preset.error) << "\n"; ++failures; continue; }
            ++okFiles;
            auto res = FstTranslator::apply (preset, p);
            report << "  " << f.getFileName() << ": " << (int) preset.slots.size() << " slots -> mapped " << res.mappedToBuiltins << ", skipped " << res.skipped << "\n";
            for (const auto& line : res.report)
                report << "      " << line << "\n";
        }
        report << "  parsed " << okFiles << "/" << files << " .fst files\n";
        check (files > 0 && okFiles == files, "all .fst fixture files parsed");
    }
    else
    {
        report << "  [SKIP] no .fst fixture folder found\n";
    }

    report << "\n=== " << (failures == 0 ? "ALL CHECKS PASSED" : "FAILURES: " + juce::String (failures)) << " ===\n";
    const auto outFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("voltvox_selftest.txt");
    outFile.replaceWithText (report);
    std::printf ("%s", report.toRawUTF8());
    std::fflush (stdout);
    return failures;
}

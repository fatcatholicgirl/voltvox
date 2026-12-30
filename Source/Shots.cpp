// VoltVox — marketing screenshot renderer (launched with --shots [outputDir]).
// Renders the real UI offscreen at up to 3x with a populated demo session, then composes an ad card.
#include <JuceHeader.h>
#include "UI/MainComponent.h"
#include <cstdio>

namespace
{
// ------------------------------------------------------------------------------------------ demo audio
void writeBeat (const juce::File& f, double sr, double seconds, double bpm)
{
    juce::WavAudioFormat wav;
    f.deleteFile();
    auto out = f.createOutputStream();
    if (out == nullptr) return;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.release(), sr, 2, 24, {}, 0));
    if (w == nullptr) return;
    const int n = (int) (sr * seconds);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    juce::Random rng (4242);
    const double step = 60.0 / bpm / 4.0;                      // 16th
    const int numSteps = (int) (seconds / step);
    for (int s = 0; s < numSteps; ++s)
    {
        const int start = (int) (s * step * sr);
        const int inBar = s % 16;
        auto addKick = [&] (float amp)
        {
            const int len = (int) (sr * 0.32);
            double ph = 0.0;
            for (int i = 0; i < len && start + i < n; ++i)
            {
                const double t = i / sr;
                const double f = 48.0 + 110.0 * std::exp (-t / 0.035);
                ph += 2.0 * 3.14159265 * f / sr;
                const float env = (float) std::exp (-t / 0.11) * amp;
                const float v = (float) (std::sin (ph) * env + 0.25 * env * (rng.nextFloat() * 2 - 1) * std::exp (-t / 0.004));
                b.addSample (0, start + i, v); b.addSample (1, start + i, v);
            }
        };
        auto addSnare = [&] (float amp)
        {
            const int len = (int) (sr * 0.22);
            for (int i = 0; i < len && start + i < n; ++i)
            {
                const double t = i / sr;
                const float env = (float) std::exp (-t / 0.055) * amp;
                const float noise = (rng.nextFloat() * 2 - 1) * env;
                const float body = (float) (std::sin (2 * 3.14159 * 185.0 * t) * env * 0.5);
                b.addSample (0, start + i, noise + body); b.addSample (1, start + i, noise * 0.9f + body);
            }
        };
        auto addHat = [&] (float amp)
        {
            const int len = (int) (sr * 0.06);
            float prev = 0.0f;
            for (int i = 0; i < len && start + i < n; ++i)
            {
                const double t = i / sr;
                const float white = rng.nextFloat() * 2 - 1;
                const float hp = white - prev; prev = white;
                const float env = (float) std::exp (-t / 0.018) * amp;
                b.addSample (0, start + i, hp * env); b.addSample (1, start + i, hp * env * 0.85f);
            }
        };
        if (inBar == 0 || inBar == 6 || inBar == 8 || inBar == 11) addKick (0.95f);
        if (inBar == 4 || inBar == 12) addSnare (0.7f);
        addHat (inBar % 2 == 0 ? 0.30f : 0.16f);
    }
    // simple sub bass following a 4-bar progression
    const double roots[] = { 55.0, 55.0, 65.41, 49.0 };
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const double bar = std::floor (t / (seconds / 4.0));
        const double f = roots[(int) bar % 4];
        const float env = 0.20f * (0.65f + 0.35f * (float) std::sin (2 * 3.14159 * 0.25 * t));
        const float v = (float) (std::sin (2 * 3.14159 * f * t) + 0.3 * std::sin (4 * 3.14159 * f * t)) * env;
        b.addSample (0, i, v); b.addSample (1, i, v);
    }
    w->writeFromAudioSampleBuffer (b, 0, n);
}

void writeVocal (const juce::File& f, double sr, double seconds)
{
    juce::WavAudioFormat wav;
    f.deleteFile();
    auto out = f.createOutputStream();
    if (out == nullptr) return;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.release(), sr, 1, 24, {}, 0));
    if (w == nullptr) return;
    const int n = (int) (sr * seconds);
    juce::AudioBuffer<float> b (1, n);
    b.clear();
    juce::Random rng (777);

    struct Syl { double t, dur, f0; };
    const Syl syls[] = {
        { 0.35, 0.42, 196.0 }, { 0.84, 0.22, 233.1 }, { 1.10, 0.30, 261.6 }, { 1.52, 0.46, 220.0 }, { 2.05, 0.20, 246.9 },
        { 2.30, 0.34, 293.7 }, { 2.72, 0.48, 196.0 }, { 3.26, 0.22, 220.0 }, { 3.55, 0.16, 246.9 }, { 3.80, 0.42, 196.0 },
        { 4.30, 0.30, 220.0 }, { 4.66, 0.22, 261.6 }, { 4.92, 0.40, 233.1 }, { 5.40, 0.22, 207.7 }, { 5.68, 0.46, 196.0 },
        { 6.22, 0.20, 246.9 }, { 6.48, 0.34, 277.2 }, { 6.90, 0.50, 220.0 }, { 7.45, 0.36, 196.0 }
    };
    for (const auto& s : syls)
    {
        const int start = (int) (s.t * sr);
        const int len = (int) (s.dur * sr);
        double ph = 0.0;
        for (int i = 0; i < len && start + i < n; ++i)
        {
            const double t = i / sr;
            const double vib = 1.0 + 0.006 * std::sin (2 * 3.14159 * 5.6 * t) * juce::jmin (1.0, t / 0.12);
            const double f0 = s.f0 * vib;
            ph += 2.0 * 3.14159265 * f0 / sr;
            float v = 0.0f;
            for (int k = 1; k <= 8; ++k)
            {
                const double fk = f0 * k;
                // rough formant weighting (F1 ~ 700, F2 ~ 1200, F3 ~ 2600)
                const double g = std::exp (-std::pow ((fk - 700.0) / 260.0, 2)) * 1.0
                               + std::exp (-std::pow ((fk - 1200.0) / 320.0, 2)) * 0.6
                               + std::exp (-std::pow ((fk - 2600.0) / 500.0, 2)) * 0.35 + 0.12;
                v += (float) (g / k * std::sin (ph * k));
            }
            const double attack = juce::jmin (1.0, t / 0.018);
            const double decay = 0.45 + 0.55 * std::exp (-t / 0.20);
            const double release = juce::jmin (1.0, (s.dur - t) / 0.045);
            const float env = (float) (attack * decay * release) * 0.42f;
            b.addSample (0, start + i, (v * 0.55f + 0.02f * (rng.nextFloat() * 2 - 1)) * env);
        }
    }
    w->writeFromAudioSampleBuffer (b, 0, n);
}

void saveImage (const juce::Image& img, const juce::File& f)
{
    f.deleteFile();
    auto os = f.createOutputStream();
    if (os == nullptr) return;
    juce::PNGImageFormat png;
    png.writeImageToStream (img, *os);
}

juce::Image crop (const juce::Image& src, juce::Rectangle<int> area)
{
    area = area.getIntersection (src.getBounds());
    return src.getClippedImage (area);
}

// ------------------------------------------------------------------------------------------ ad card
juce::Image makeAdCard (const juce::Image& appShot, const juce::Image& icon)
{
    const int W = 1200, H = 630;
    juce::Image img (juce::Image::ARGB, W, H, true);
    juce::Graphics g (img);

    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0c0e12), 0.0f, 0.0f, juce::Colour (0xff181c24), 0.0f, (float) H, false));
    g.fillAll();

    // teal glow top-left
    g.setGradientFill (juce::ColourGradient (juce::Colour (0x5535d6c4), 60.0f, 40.0f, juce::Colour (0x0035d6c4), 520.0f, 420.0f, true));
    g.fillAll();

    // app screenshot card on the right
    if (appShot.isValid())
    {
        const juce::Rectangle<float> target ((float) (W - 700), 95.0f, 660.0f, 440.0f);
        juce::Path rr;
        rr.addRoundedRectangle (target, 16.0f);
        juce::DropShadow (juce::Colours::black.withAlpha (0.65f), 40, { 0, 18 }).drawForPath (g, rr);
        g.saveState();
        g.reduceClipRegion (rr);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (appShot, (int) target.getX(), (int) target.getY(), (int) target.getWidth(), (int) target.getHeight(),
                     0, 0, appShot.getWidth(), appShot.getHeight(), false);
        g.restoreState();
        g.setColour (juce::Colour (0xff35d6c4).withAlpha (0.55f));
        g.drawRoundedRectangle (target, 16.0f, 1.5f);
    }

    // icon + logo
    if (icon.isValid())
        g.drawImageWithin (icon, 56, 48, 84, 84, juce::RectanglePlacement::centred, false);

    const auto fLogo = vvui::font (64.0f, true);
    g.setFont (fLogo);
    const int wVolt = juce::GlyphArrangement::getStringWidthInt (fLogo, "VOLT");
    g.setColour (juce::Colour (0xff35d6c4));
    g.drawText ("VOLT", 152, 44, wVolt + 4, 80, juce::Justification::centredLeft);
    g.setColour (juce::Colour (0xffeef0f3));
    g.drawText ("VOX", 152 + wVolt, 44, 200, 80, juce::Justification::centredLeft);

    g.setFont (vvui::font (25.0f, true));
    g.setColour (juce::Colour (0xffeef0f3));
    g.drawText ("Record. Chop. Stutter. Mix.", 56, 150, 420, 34, juce::Justification::centredLeft);
    g.setFont (vvui::font (16.5f));
    g.setColour (juce::Colour (0xff9aa2af));
    g.drawText ("Lightweight vocal DAW for macOS", 56, 186, 420, 24, juce::Justification::centredLeft);

    const char* bullets[] = {
        "UA Volt auto-detect \xc2\xb7 48 kHz / 128 \xc2\xb7 11 ms round-trip",
        "Vocal chain: gate, EQ, de-esser, comp, sat, delay, reverb",
        "FL-style auto chop & stutter: 16-step grid, 10 patterns",
        "VST3 / AU inserts \xe2\x80\x94 opens FL Studio .fst presets",
        "Low CPU: ~2% idle \xc2\xb7 55 MB RAM \xc2\xb7 macOS 12+"
    };
    float y = 250.0f;
    g.setFont (vvui::font (16.0f));
    for (const auto* b : bullets)
    {
        g.setColour (juce::Colour (0xff35d6c4));
        g.fillEllipse (58.0f, y + 7.0f, 7.0f, 7.0f);
        g.setColour (juce::Colour (0xffdfe3e8));
        g.drawText (vv::utf8 (b), 78, (int) y - 2, 410, 24, juce::Justification::centredLeft);
        y += 38.0f;
    }

    g.setColour (juce::Colour (0xff2a3038));
    g.drawHorizontalLine (H - 44, 56.0f, (float) W - 56.0f);
    g.setFont (vvui::font (13.5f));
    g.setColour (juce::Colour (0xff8b929e));
    g.drawText (vv::utf8 ("VoltVox \xe2\x80\x94 vocal chop studio \xc2\xb7 built for macOS 12.6.5 (Intel)"), 56, H - 36, 700, 22, juce::Justification::centredLeft);
    g.drawText ("/Applications/VoltVox.app", W - 320, H - 36, 264, 22, juce::Justification::centredRight);
    return img;
}
}

int runVoltVoxShots (const juce::String& outDir)
{
    juce::File dir (outDir);
    dir.createDirectory();

    const double sr = 48000.0;
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("voltvox_shots");
    tmp.createDirectory();
    auto beatFile = tmp.getChildFile ("demo_beat.wav");
    auto vocalFile = tmp.getChildFile ("demo_vocal.wav");
    writeBeat (beatFile, sr, 8.0, 120.0);
    writeVocal (vocalFile, sr, 8.0);

    juce::String report;
    {
        MainComponent mc;
        mc.setSize (1400, 900);
        mc.setVisible (true);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (250);

        // FST import report dialog (real AlertWindow snapshot) -- rendered before the demo session is loaded
        {
            auto fstFile = juce::File::getCurrentWorkingDirectory().getChildFile ("tests/fixtures/chain-delay.fst");
            if (! fstFile.existsAsFile())
                fstFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                              .getParentDirectory().getParentDirectory().getParentDirectory()
                              .getParentDirectory().getParentDirectory()
                              .getChildFile ("tests/fixtures/chain-delay.fst");
            if (fstFile.existsAsFile())
            {
                const auto text = mc.importFstFile (fstFile, false);
                if (text.isNotEmpty())
                {
                    juce::AlertWindow dlg ("FST preset imported", text, juce::MessageBoxIconType::InfoIcon, nullptr);
                    dlg.setSize (820, 600);
                    juce::MessageManager::getInstance()->runDispatchLoopUntil (80);
                    auto shot = dlg.createComponentSnapshot (dlg.getLocalBounds(), true, 2.0f);
                    saveImage (shot, dir.getChildFile ("voltvox-fst-import.png"));
                }
            }
        }

        mc.loadDemoSession (beatFile, vocalFile);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        mc.setSize (1400, 900);                      // make sure the layout is final before rendering
        juce::MessageManager::getInstance()->runDispatchLoopUntil (120);

        const auto hero2x = mc.createComponentSnapshot (mc.getLocalBounds(), true, 2.0f);
        const auto hero1x = mc.createComponentSnapshot (mc.getLocalBounds(), true, 1.0f);
        const auto hero3x = mc.createComponentSnapshot (mc.getLocalBounds(), true, 3.0f);

        saveImage (hero2x, dir.getChildFile ("voltvox-hero-2800x1800.png"));
        saveImage (hero1x, dir.getChildFile ("voltvox-hero-1400x900.png"));
        saveImage (crop (hero3x, { 214 * 3, 60 * 3, 842 * 3, 400 * 3 }), dir.getChildFile ("voltvox-chop-closeup.png"));
        saveImage (crop (hero3x, { 1052 * 3, 60 * 3, 348 * 3, 780 * 3 }), dir.getChildFile ("voltvox-chain-closeup.png"));
        saveImage (crop (hero3x, { 0, 60 * 3, 216 * 3, 780 * 3 }), dir.getChildFile ("voltvox-input-closeup.png"));

        juce::Image icon;
        auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        auto bundleIcon = exe.getParentDirectory().getParentDirectory().getChildFile ("Resources/Icon.icns");
        icon = juce::ImageFileFormat::loadFrom (bundleIcon);
        if (! icon.isValid())
        {
            auto sourceIcon = juce::File::getCurrentWorkingDirectory().getChildFile ("Source/AppIcon.png");
            icon = juce::ImageFileFormat::loadFrom (sourceIcon);
        }
        saveImage (makeAdCard (hero2x, icon), dir.getChildFile ("voltvox-ad-card-1200x630.png"));

        for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.png"))
        {
            juce::Image check = juce::ImageFileFormat::loadFrom (f);
            report << f.getFileName() << "  " << check.getWidth() << "x" << check.getHeight() << "  " << (f.getSize() / 1024) << " KB\n";
        }
    }
    std::printf ("%s", report.toRawUTF8());
    std::fflush (stdout);
    return 0;
}

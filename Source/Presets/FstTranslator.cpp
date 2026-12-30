#include "FstTranslator.h"
#include "Plugins/PluginHost.h"
#include <algorithm>

namespace
{
using namespace vv::fst;

juce::String fmt (float v, int decimals = 1) { return juce::String (v, decimals); }

float qFromBandwidth (float bwOctaves)
{
    // RBJ: Q = sqrt(2^bw) / (2^bw - 1)
    const float bw = juce::jlimit (0.05f, 4.0f, bwOctaves);
    const float p = std::pow (2.0f, bw);
    return juce::jlimit (0.3f, 12.0f, std::sqrt (p) / (p - 1.0f));
}
}

FstImportResult FstTranslator::apply (const PresetFile& preset, vv::VocalChainParams& p)
{
    FstImportResult r;
    r.chain = p;

    // start from a clean chain so an .fst preset defines the sound, not a blend with the previous one
    vv::VocalChainParams c;
    c.inputTrimDb = p.inputTrimDb;

    for (const auto& slot : preset.slots)
    {
        const auto kind = classify (slot.pluginName);
        const juce::String nm = slot.pluginName;

        if (nm.containsIgnoreCase ("Fruity Parametric EQ") || nm.containsIgnoreCase ("Fruity Parametric EQ 2"))
        {
            const auto eq = decodeEq2 (slot.paramsNew);
            if (eq.valid)
            {
                // collect active bands and sort by frequency
                struct Band { float f, g, bw; bool on; };
                std::vector<Band> bands;
                for (int i = 0; i < 7; ++i)
                    bands.push_back ({ eq.freq[i], eq.gainDb[i], eq.bandwidth[i], eq.enabled[i] && std::fabs (eq.gainDb[i]) > 0.05f });
                std::sort (bands.begin(), bands.end(), [] (const Band& a, const Band& b) { return a.f < b.f; });

                std::vector<Band> active;
                for (auto& b : bands) if (b.on) active.push_back (b);
                if (! active.empty())
                {
                    c.eqOn = true;
                    // lowest band -> low shelf, highest -> high shelf, middle three -> bells
                    int idx = 0;
                    for (auto& b : active)
                    {
                        if (idx == 0 && active.size() >= 3) { c.eqLowGainDb = b.g; c.eqLowFreq = b.f; }
                        else if (idx == (int) active.size() - 1 && active.size() >= 3) { c.eqHighGainDb = b.g; c.eqHighFreq = b.f; }
                        else if (idx == 1) { c.eqMid1GainDb = b.g; c.eqMid1Freq = b.f; c.eqMid1Q = qFromBandwidth (b.bw); }
                        else if (idx == 2) { c.eqMid2GainDb = b.g; c.eqMid2Freq = b.f; c.eqMid2Q = qFromBandwidth (b.bw); }
                        else if (idx == 3) { c.eqMid3GainDb = b.g; c.eqMid3Freq = b.f; c.eqMid3Q = qFromBandwidth (b.bw); }
                        else if (active.size() < 3)
                        {
                            // 1-2 band EQ: put into the bells
                            if (c.eqMid1GainDb == 0.0f) { c.eqMid1GainDb = b.g; c.eqMid1Freq = b.f; c.eqMid1Q = qFromBandwidth (b.bw); }
                            else { c.eqMid2GainDb = b.g; c.eqMid2Freq = b.f; c.eqMid2Q = qFromBandwidth (b.bw); }
                        }
                        ++idx;
                    }
                    r.report.add ("Fruity Parametric EQ 2 -> built-in EQ (low " + fmt (c.eqLowGainDb) + " dB @ " + fmt (c.eqLowFreq, 0)
                                  + " Hz, mid " + fmt (c.eqMid1GainDb) + "/" + fmt (c.eqMid2GainDb) + "/" + fmt (c.eqMid3GainDb)
                                  + " dB, high " + fmt (c.eqHighGainDb) + " dB)");
                    ++r.mappedToBuiltins;
                }
                else
                {
                    r.report.add ("Fruity Parametric EQ 2 -> flat EQ (no active bands in preset)");
                }
                // keep the FL slot order: it is the chain position
                continue;
            }
            r.report.add ("Fruity Parametric EQ 2 -> could not decode state, EQ left unchanged");
            ++r.skipped;
        }
        else if (nm.containsIgnoreCase ("Multiband Compressor"))
        {
            c.compOn = true;
            c.compThresholdDb = -18.0f;
            c.compRatio = 3.0f;
            c.compAttackMs = 8.0f;
            c.compReleaseMs = 120.0f;
            r.report.add ("Fruity Multiband Compressor -> built-in compressor (3:1, -18 dB; single band approximation)");
            ++r.mappedToBuiltins;
        }
        else if (kind == EffectKind::Compressor || nm.containsIgnoreCase ("Fruity Compressor"))
        {
            const auto cs = decodeFruityCompressor (slot.paramsNew);
            if (cs.valid)
            {
                c.compOn = true;
                c.compThresholdDb = juce::jlimit (-60.0f, 0.0f, cs.thresholdDb);
                c.compRatio = juce::jlimit (1.0f, 20.0f, cs.ratio);
                c.compAttackMs = juce::jlimit (0.5f, 200.0f, cs.attackMs);
                c.compReleaseMs = juce::jlimit (10.0f, 2000.0f, cs.releaseMs);
                c.compMakeupDb = juce::jlimit (-12.0f, 24.0f, cs.gainDb);
                c.compKneeDb = juce::jlimit (0.0f, 12.0f, cs.kneeDb);
                r.report.add ("Fruity Compressor -> built-in compressor (thr " + fmt (c.compThresholdDb) + " dB, ratio " + fmt (c.compRatio, 2)
                              + ":1, att " + fmt (c.compAttackMs) + " ms, rel " + fmt (c.compReleaseMs, 0) + " ms, makeup " + fmt (c.compMakeupDb) + " dB)");
                ++r.mappedToBuiltins;
            }
            else { r.report.add ("Fruity Compressor -> state not recognised, skipped"); ++r.skipped; }
        }
        else if (nm.containsIgnoreCase ("Maximus"))
        {
            c.compOn = true;
            c.compThresholdDb = -14.0f;
            c.compRatio = 4.0f;
            c.compAttackMs = 5.0f;
            c.compReleaseMs = 120.0f;
            c.compMakeupDb = 2.0f;
            c.limiterOn = true;
            c.limiterCeilingDb = -0.3f;
            r.report.add ("Maximus -> built-in compressor (4:1, -14 dB) + limiter");
            ++r.mappedToBuiltins;
        }
        else if (nm.containsIgnoreCase ("Soundgoodizer"))
        {
            const auto sg = decodeSoundgoodizer (slot.paramsNew);
            c.compOn = true;
            c.compThresholdDb = -22.0f + sg.amount * 6.0f;
            c.compRatio = 3.0f + sg.amount * 3.0f;
            c.compAttackMs = 12.0f;
            c.compReleaseMs = 160.0f;
            c.compMakeupDb = 2.0f + sg.amount * 4.0f;
            c.satOn = true;
            c.satDrive = juce::jlimit (0.05f, 0.8f, sg.amount * 0.6f);
            c.satMix = 0.6f;
            r.report.add ("Soundgoodizer -> built-in compressor + saturator (mode " + juce::String (sg.mode) + ", amount " + fmt (sg.amount, 2) + ")");
            ++r.mappedToBuiltins;
        }
        else if (nm.containsIgnoreCase ("Fruity Limiter"))
        {
            const auto ls = decodeFruityLimiter (slot.paramsNew);
            c.limiterOn = true;
            c.limiterCeilingDb = ls.valid ? juce::jlimit (-12.0f, 0.0f, ls.ceilingDb) : -0.3f;
            r.report.add ("Fruity Limiter -> built-in limiter (ceiling " + fmt (c.limiterCeilingDb, 2) + " dB)");
            ++r.mappedToBuiltins;
        }
        else if (nm.containsIgnoreCase ("Reeverb"))
        {
            const auto rv = decodeReeverb2 (slot.paramsNew);
            c.reverbOn = true;
            if (rv.valid)
            {
                c.reverbSize = juce::jlimit (0.05f, 1.0f, rv.size);
                c.reverbDamp = juce::jlimit (0.0f, 1.0f, rv.damp);
                c.reverbMix = juce::jlimit (0.02f, 0.9f, rv.wet / juce::jmax (0.2f, rv.wet + rv.dry));
                c.reverbPredelayMs = juce::jlimit (0.0f, 200.0f, rv.predelayMs);
                r.report.add ("Fruity Reeverb 2 -> built-in reverb (size " + fmt (c.reverbSize, 2) + ", damp " + fmt (c.reverbDamp, 2)
                              + ", mix " + fmt (c.reverbMix, 2) + ", predelay " + fmt (c.reverbPredelayMs, 0) + " ms)");
                ++r.mappedToBuiltins;
            }
            else { r.report.add ("Fruity Reeverb 2 -> built-in reverb (defaults, state not recognised)"); ++r.mappedToBuiltins; }
        }
        else if (nm.containsIgnoreCase ("Delay Bank"))
        {
            c.delayOn = true;
            c.delayTimeMs = 250.0f;
            c.delayFeedback = 0.4f;
            c.delayMix = 0.18f;
            c.delayPingPong = true;
            r.report.add ("Fruity Delay Bank -> built-in ping-pong delay (250 ms, fb 0.40, mix 0.18)");
            ++r.mappedToBuiltins;
        }
        else if (nm.containsIgnoreCase ("Fruity Delay"))
        {
            const auto d = decodeFruityDelay (slot.paramsNew);
            c.delayOn = true;
            if (d.valid)
            {
                c.delayTimeMs = juce::jlimit (10.0f, 2000.0f, d.timeMs);
                c.delayFeedback = juce::jlimit (0.0f, 0.95f, d.feedback);
                c.delayMix = juce::jlimit (0.0f, 0.9f, d.mix);
                c.delayPingPong = nm.containsIgnoreCase ("Delay 3") || nm.containsIgnoreCase ("Delay 2");
                r.report.add (nm + " -> built-in delay (time " + fmt (c.delayTimeMs, 0) + " ms, fb " + fmt (c.delayFeedback, 2) + ", mix " + fmt (c.delayMix, 2) + ")");
                ++r.mappedToBuiltins;
            }
            else { r.report.add (nm + " -> built-in delay (defaults)"); ++r.mappedToBuiltins; }
        }
        else if (nm.containsIgnoreCase ("Phaser"))
        {
            r.report.add ("Fruity Phaser -> not in the built-in chain; add a phaser VST3 (e.g. FabFilter Volcano) to an insert slot");
            ++r.skipped;
        }
        else if (nm.containsIgnoreCase ("Flangus") || nm.containsIgnoreCase ("Flanger") || nm.containsIgnoreCase ("Chorus"))
        {
            c.delayOn = true;
            c.delayTimeMs = 14.0f;
            c.delayFeedback = 0.25f;
            c.delayMix = 0.25f;
            r.report.add (nm + " -> built-in delay used as a short modulated flange/chorus (14 ms, fb 0.25, mix 0.25)");
            ++r.mappedToBuiltins;
        }
        else if (nm.containsIgnoreCase ("Pitcher") || kind == EffectKind::Autotune)
        {
            const auto pt = decodePitcher (slot.paramsNew);
            FstImportResult::Request req;
            req.query = "Auto-Tune";
            req.display = nm + " (autotune)";
            req.presetName = slot.presetName;
            r.requests.push_back (req);
            r.report.add (nm + (pt.valid ? " (speed " + fmt (pt.speed, 2) + ", mix " + fmt (pt.mix, 2) + ")" : "")
                          + " -> looking for an installed autotune plugin (Antares Auto-Tune) ...");
        }
        else if (kind == EffectKind::Wrapper || nm.containsIgnoreCase ("Wrapper"))
        {
            const auto& w = slot.wrapped;
            if (w.valid && ! w.pluginName.empty())
            {
                FstImportResult::Request req;
                req.query = juce::String (w.pluginName);
                req.display = juce::String (w.pluginName) + (w.vendor.empty() ? juce::String() : " (" + juce::String (w.vendor) + ")");
                req.presetName = w.presetName.empty() ? juce::String (slot.presetName) : juce::String (w.presetName);
                req.chunk = w.chunk;
                req.tryState = ! w.chunk.empty();
                r.requests.push_back (req);
                r.report.add ("Fruity Wrapper [" + req.display + (req.presetName.isNotEmpty() ? ", preset \"" + req.presetName + "\"" : "")
                              + "] -> looking for an installed VST3/AU equivalent ...");
            }
            else
            {
                r.report.add ("Fruity Wrapper -> no wrapped plugin info found, skipped");
                ++r.skipped;
            }
        }
        else if (kind == EffectKind::Saturation)
        {
            c.satOn = true;
            c.satDrive = 0.35f;
            r.report.add (nm + " -> built-in saturator (drive 0.35)");
            ++r.mappedToBuiltins;
        }
        else
        {
            r.report.add (nm + " -> unknown FL plugin, skipped");
            ++r.skipped;
        }
    }

    c.eqOn = c.eqOn && (c.eqLowGainDb != 0 || c.eqMid1GainDb != 0 || c.eqMid2GainDb != 0 || c.eqMid3GainDb != 0 || c.eqHighGainDb != 0);
    r.chain = c;
    return r;
}

void FstTranslator::runRequests (FstImportResult& result, PluginHost& host, PluginRack& rack)
{
    for (auto& req : result.requests)
    {
        juce::String query = req.query;
        // WaveShell → any Waves shell plugin (CLA-3A, C1, etc. are exposed by the shell)
        if (query.containsIgnoreCase ("waveshell"))
            query = "WaveShell";
        juce::PluginDescription desc;
        if (! host.findMatching (query, desc))
        {
            result.report.add ("   not installed: " + req.display + vv::utf8 (" — install its VST3/AU and rescan, or leave the slot empty"));
            ++result.skipped;
            continue;
        }
        const int slot = rack.addPlugin (desc, -1);
        if (slot < 0)
        {
            result.report.add ("   could not instantiate " + desc.name + " for " + req.display);
            ++result.skipped;
            continue;
        }
        juce::String extra = " loaded into insert slot " + juce::String (slot + 1);
        if (req.tryState && ! req.chunk.empty())
        {
            const bool ok = rack.loadState (slot, req.chunk.data(), req.chunk.size());
            extra += ok ? juce::String (" with its saved state") : vv::utf8 (" (state could not be applied — set it in the plugin window)");
        }
        if (req.presetName.isNotEmpty())
            extra += " [FL preset: " + req.presetName + "]";
        result.report.add ("   " + req.display + " -> " + desc.name + " (" + desc.pluginFormatName + ")" + extra);
        ++result.mappedToBuiltins;
    }
}

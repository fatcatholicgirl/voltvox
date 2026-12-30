// VoltVox — .fst preset reader tests.
// Loads every .fst in "/Users/bambi/Desktop/vocals presets", prints describe(),
// checks the specific expectations we reverse engineered, exercises the plugin
// decoders and the serialise/parse round trip.
//
//   clang++ -std=c++17 -O2 -o /tmp/test_fst tests/test_fst.cpp Source/Presets/FstPreset.cpp
//   /tmp/test_fst

#include "../Source/Presets/FstPreset.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace vv::fst;

static int g_fail = 0;

static void check (bool ok, const std::string& what)
{
    if (ok) std::printf ("  ok   : %s\n", what.c_str());
    else
    {
        std::printf ("  FAIL : %s\n", what.c_str());
        ++g_fail;
    }
}

static bool contains (const std::string& hay, const char* needle)
{
    return hay.find (needle) != std::string::npos;
}

static bool readFile (const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream in (path, std::ios::binary);
    if (! in) return false;
    out.assign ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    return ! out.empty();
}

static bool writeFile (const std::string& path, const std::vector<uint8_t>& d)
{
    std::ofstream out (path, std::ios::binary | std::ios::trunc);
    if (! out) return false;
    out.write ((const char*) d.data(), (std::streamsize) d.size());
    return (bool) out;
}

static const PluginSlot* findSlot (const PresetFile& f, const char* name)
{
    for (const auto& s : f.slots)
        if (s.pluginName == name) return &s;
    return nullptr;
}

int main()
{
    const std::string dir = "/Users/bambi/Desktop/vocals presets";

    DIR* dp = opendir (dir.c_str());
    if (! dp)
    {
        std::printf ("cannot open %s\n", dir.c_str());
        return 1;
    }

    std::vector<std::string> names;
    while (dirent* e = readdir (dp))
    {
        std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        struct stat st {};
        const std::string full = dir + "/" + n;
        if (stat (full.c_str(), &st) != 0 || ! S_ISREG (st.st_mode)) continue; // skip dirs
        if (n.size() < 4 || n.substr (n.size() - 4) != ".fst") continue;
        names.push_back (n);
    }
    closedir (dp);
    std::sort (names.begin(), names.end());

    std::printf ("=== %zu .fst files ===\n\n", names.size());
    check (! names.empty(), "found .fst files in the test folder");

    std::map<std::string, PresetFile> loaded;

    for (const std::string& n : names)
    {
        const std::string path = dir + "/" + n;
        PresetFile f = loadFile (path);
        std::printf ("----- %s\n", n.c_str());
        std::printf ("%s\n", f.describe().c_str());

        check (f.valid, n + ": parses (valid)");
        check (! f.slots.empty(), n + ": has at least one slot");
        check (f.error.empty(), n + ": no error string (" + f.error + ")");
        if (f.valid && ! f.slots.empty())
        {
            // every slot should have a name; wrapper slots should decode as wrapped
            bool allNamed = true;
            for (const auto& s : f.slots) if (s.pluginName.empty()) allNamed = false;
            check (allNamed, n + ": every slot has a plugin name");
        }
        loaded[n] = std::move (f);
    }

    // ---- specific expectations -------------------------------------------
    std::printf ("\n=== targeted checks ===\n");

    {
        auto it = loaded.find ("Gamo - Adlibs.fst");
        check (it != loaded.end(), "Gamo - Adlibs.fst loaded");
        if (it != loaded.end())
        {
            const PresetFile& f = it->second;
            check (f.slots.size() == 10, "Gamo - Adlibs.fst has 10 slots (got " + std::to_string (f.slots.size()) + ")");
            check (! f.slots.empty() && f.slots[0].pluginName == "Pitcher", "Gamo - Adlibs.fst slot 0 is 'Pitcher'");
            check (findSlot (f, "Fruity Parametric EQ 2") != nullptr, "Gamo - Adlibs.fst contains 'Fruity Parametric EQ 2'");
            check (findSlot (f, "Fruity Reeverb 2") != nullptr, "Gamo - Adlibs.fst contains 'Fruity Reeverb 2'");
            check (f.chainName == "Main vocals", "Gamo - Adlibs.fst chainName == 'Main vocals'");
            check (f.flVersion == "20.0.1.451", "Gamo - Adlibs.fst FL version == 20.0.1.451");
            bool ordersOk = ! f.slots.empty() && f.slots[0].order == 2; // mixer insert stored in 0xD4[0]
            check (ordersOk, "Gamo - Adlibs.fst slot 0 order == 2 (mixer insert id)");
        }
    }

    {
        auto it = loaded.find ("Gamo - anteres autotune preset.fst");
        check (it != loaded.end(), "Gamo - anteres autotune preset.fst loaded");
        if (it != loaded.end())
        {
            const PresetFile& f = it->second;
            const PluginSlot* s = findSlot (f, "Fruity Wrapper");
            check (s != nullptr, "Gamo - anteres autotune preset.fst has a Fruity Wrapper slot");
            check (s && s->wrapped.valid, "Gamo - anteres autotune preset.fst wrapper decoded");
            check (s && contains (s->wrapped.pluginName, "Auto-Tune"), "wrapped pluginName contains 'Auto-Tune' (got '" + (s ? s->wrapped.pluginName : "") + "')");
            check (s && contains (s->wrapped.originalPath, "Auto-Tune"), "wrapped originalPath contains 'Auto-Tune'");
            check (s && s->wrapped.chunkName == "ExTA", "wrapped chunkName == 'ExTA' (got '" + (s ? s->wrapped.chunkName : "") + "')");
            check (s && s->presetName == "Auto-Tune Evo VST", "slot presetName (FL 10 8-bit string) == 'Auto-Tune Evo VST' (got '" + (s ? s->presetName : "") + "')");
        }
    }

    {
        auto it = loaded.find ("Lil Tracy Vocal Effects.fst");
        check (it != loaded.end(), "Lil Tracy Vocal Effects.fst loaded");
        if (it != loaded.end())
        {
            const PresetFile& f = it->second;
            bool foundWaves = false, foundStartMeUp = false, foundCla3a = false;
            for (const auto& s : f.slots)
            {
                if (! s.wrapped.valid) continue;
                if (contains (s.wrapped.pluginName, "WaveShell")) foundWaves = true;
                if (contains (s.wrapped.pluginName, "WaveShell") && s.wrapped.presetName == "Start Me Up") foundStartMeUp = true;
                if (contains (s.wrapped.pluginName, "WaveShell") && contains (s.wrapped.xmlPreset, "CLA-3A")) foundCla3a = true;
            }
            check (foundWaves, "wrappers include 'WaveShell'");
            check (foundStartMeUp, "WaveShell wrapper presetName == 'Start Me Up'");
            check (foundCla3a, "WaveShell wrapper xmlPreset contains 'CLA-3A'");
            check (f.chainName == "REC", "chainName == 'REC'");
            check (f.slots.size() == 8, "Lil Tracy has 8 slots (got " + std::to_string (f.slots.size()) + ")");
        }
    }

    // ---- round trip --------------------------------------------------------
    std::printf ("\n=== round trip (DELAY AYY.fst) ===\n");
    {
        auto it = loaded.find ("DELAY AYY.fst");
        check (it != loaded.end(), "DELAY AYY.fst loaded");
        if (it != loaded.end())
        {
            const PresetFile& orig = it->second;
            check (orig.slots.size() == 1 && orig.slots[0].pluginName == "Fruity Delay 3", "DELAY AYY slot 0 == 'Fruity Delay 3'");
            check (! orig.slots.empty() && orig.slots[0].presetName == "CRAZY ASS EQ", "DELAY AYY presetName == 'CRAZY ASS EQ'");
            check (! orig.slots.empty() && orig.slots[0].order == 19, "DELAY AYY order == 19");

            const std::vector<uint8_t> bytes = serialise (orig);
            check (bytes.size() > 20, "serialise produced bytes (" + std::to_string (bytes.size()) + ")");
            check (bytes.size() > 4 && std::string ((const char*) bytes.data(), 4) == "FLhd", "serialised container starts with 'FLhd'");
            check (bytes.size() > 8 && bytes[4] == 6 && bytes[8] == 0x30 && bytes[9] == 0x00 && bytes[10] == 0x6c && bytes[11] == 0x00
                     && bytes[12] == 0x60 && bytes[13] == 0x00,
                   "FLhd body is {30 00 6c 00 60 00}");

            check (writeFile ("/tmp/voltVox_roundtrip.fst", bytes), "saveFile-less write to /tmp/voltVox_roundtrip.fst");
            check (saveFile (orig, "/tmp/voltVox_roundtrip2.fst"), "saveFile() succeeded");
            {
                std::vector<uint8_t> reread;
                const bool okRead = readFile ("/tmp/voltVox_roundtrip2.fst", reread);
                check (okRead && reread == bytes, "saveFile() output matches serialise() bytes");
                const PresetFile rtf = loadFile ("/tmp/voltVox_roundtrip2.fst");
                check (rtf.valid && rtf.slots.size() == 1 && rtf.slots[0].presetName == "CRAZY ASS EQ"
                         && rtf.slots[0].pluginName == "Fruity Delay 3" && rtf.slots[0].order == 19,
                       "loadFile() of the saved round-trip copy preserves everything");
            }

            PresetFile rt = parse (bytes.data(), bytes.size());
            check (rt.valid, "re-parsed serialised file is valid");
            check (rt.flVersion == "20.1.1.795", "re-parsed FL version is 20.1.1.795");
            check (rt.slots.size() == orig.slots.size(), "re-parsed slot count matches");
            if (rt.slots.size() == orig.slots.size())
            {
                for (size_t i = 0; i < rt.slots.size(); ++i)
                {
                    check (rt.slots[i].pluginName == orig.slots[i].pluginName, "slot " + std::to_string (i) + " pluginName preserved");
                    check (rt.slots[i].presetName == orig.slots[i].presetName, "slot " + std::to_string (i) + " presetName preserved");
                    check (rt.slots[i].order == orig.slots[i].order, "slot " + std::to_string (i) + " order preserved");
                    check (rt.slots[i].paramsOld == orig.slots[i].paramsOld, "slot " + std::to_string (i) + " paramsOld preserved");
                }
            }

            // also round trip a multi-slot file with a chain name and unicode-free names
            auto it2 = loaded.find ("Gamo - Adlibs.fst");
            if (it2 != loaded.end())
            {
                const PresetFile& big = it2->second;
                const std::vector<uint8_t> b2 = serialise (big);
                PresetFile rt2 = parse (b2.data(), b2.size());
                bool same = rt2.valid && rt2.slots.size() == big.slots.size();
                if (same)
                    for (size_t i = 0; i < big.slots.size(); ++i)
                        if (rt2.slots[i].pluginName != big.slots[i].pluginName
                            || rt2.slots[i].presetName != big.slots[i].presetName
                            || rt2.slots[i].order != big.slots[i].order)
                            same = false;
                check (same, "Gamo - Adlibs.fst 10-slot round trip preserves names/order");
                check (rt2.chainName == big.chainName, "Gamo - Adlibs.fst round trip preserves chainName");
            }
        }
    }

    // ---- decoders ----------------------------------------------------------
    std::printf ("\n=== decoders ===\n");
    int nEq = 0, nComp = 0, nRev = 0, nDelay = 0, nLim = 0, nSg = 0, nPitch = 0;
    bool decodersConsistent = true;

    for (const auto& kv : loaded)
    {
        for (const auto& s : kv.second.slots)
        {
            if (s.pluginName == "Fruity Parametric EQ 2" || classify (s.pluginName) == EffectKind::Eq)
            {
                const Eq2State st = decodeEq2 (s.paramsNew);
                ++nEq;
                std::printf ("  %s EQ2 (%zu bytes) valid=%d\n", kv.first.c_str(), s.paramsNew.size(), (int) st.valid);
                if (s.paramsNew.size() == 309 && ! st.valid) decodersConsistent = false;
                if (st.valid)
                {
                    for (int b = 0; b < 7; ++b)
                        std::printf ("      band %d: %8.1f Hz  %+6.2f dB  %.2f oct  %s\n", b, st.freq[b], st.gainDb[b], st.bandwidth[b],
                                     st.enabled[b] ? "on" : "off");
                }
            }
            if (contains (s.pluginName, "Compressor"))
            {
                const CompState st = decodeFruityCompressor (s.paramsNew);
                ++nComp;
                std::printf ("  %s %s (%zu bytes) valid=%d thr=%.1f dB ratio=%.2f att=%.2f ms rel=%.1f ms gain=%.2f dB knee=%.2f dB\n",
                             kv.first.c_str(), s.pluginName.c_str(), s.paramsNew.size(), (int) st.valid, st.thresholdDb, st.ratio,
                             st.attackMs, st.releaseMs, st.gainDb, st.kneeDb);
                if (s.pluginName == "Fruity Compressor" && (s.paramsNew.size() == 32) != st.valid) decodersConsistent = false;
            }
            if (contains (s.pluginName, "Reeverb"))
            {
                const ReverbState st = decodeReeverb2 (s.paramsNew);
                ++nRev;
                std::printf ("  %s %s (%zu bytes) valid=%d size=%.2f damp=%.2f wet=%.2f dry=%.2f predelay=%.0f ms lowcut=%.0f Hz highcut=%.0f Hz width=%.2f\n",
                             kv.first.c_str(), s.pluginName.c_str(), s.paramsNew.size(), (int) st.valid, st.size, st.damp, st.wet, st.dry,
                             st.predelayMs, st.lowCutHz, st.highCutHz, st.width);
                if (! st.valid) decodersConsistent = false;
            }
            if (contains (s.pluginName, "Delay"))
            {
                const DelayState st = decodeFruityDelay (s.paramsNew);
                ++nDelay;
                std::printf ("  %s %s (%zu bytes) valid=%d time=%.0f ms feedback=%.3f mix=%.3f\n",
                             kv.first.c_str(), s.pluginName.c_str(), s.paramsNew.size(), (int) st.valid, st.timeMs, st.feedback, st.mix);
                const bool knownSize = (s.paramsNew.size() == 32 || s.paramsNew.size() == 108);
                if (knownSize != st.valid)
                {
                    std::printf ("      (note: %s size %zu valid=%d)\n", s.pluginName.c_str(), s.paramsNew.size(), (int) st.valid);
                    decodersConsistent = false;
                }
            }
            if (contains (s.pluginName, "Limiter"))
            {
                const LimiterState st = decodeFruityLimiter (s.paramsNew);
                ++nLim;
                std::printf ("  %s %s (%zu bytes) valid=%d ceiling=%.2f dB gain=%.2f dB threshold=%.2f dB att=%.2f ms rel=%.1f ms\n",
                             kv.first.c_str(), s.pluginName.c_str(), s.paramsNew.size(), (int) st.valid, st.ceilingDb, st.gainDb,
                             st.thresholdDb, st.attackMs, st.releaseMs);
                if ((s.paramsNew.size() == 168) != st.valid) decodersConsistent = false;
            }
            if (contains (s.pluginName, "Soundgoodizer"))
            {
                const SoundgoodizerState st = decodeSoundgoodizer (s.paramsNew);
                ++nSg;
                std::printf ("  %s Soundgoodizer (%zu bytes) valid=%d mode=%d amount=%.3f\n",
                             kv.first.c_str(), s.paramsNew.size(), (int) st.valid, st.mode, st.amount);
                if ((s.paramsNew.size() >= 12) != st.valid) decodersConsistent = false;
            }
            if (contains (s.pluginName, "Pitcher"))
            {
                const PitcherState st = decodePitcher (s.paramsNew);
                ++nPitch;
                std::printf ("  %s Pitcher (%zu bytes) valid=%d key=%d scale=%d speed=%.3f correction=%.3f mix=%.3f\n",
                             kv.first.c_str(), s.paramsNew.size(), (int) st.valid, st.key, st.scale, st.speed, st.correction, st.mix);
                if (! st.valid) decodersConsistent = false;
            }
        }
    }

    std::printf ("\ndecoder coverage: eq2=%d comp=%d reverb=%d delay=%d limiter=%d soundgoodizer=%d pitcher=%d\n",
                 nEq, nComp, nRev, nDelay, nLim, nSg, nPitch);
    check (nEq > 0 && nComp > 0 && nRev > 0 && nDelay > 0 && nLim > 0 && nSg > 0 && nPitch > 0, "every decoder was exercised on real slots");
    check (decodersConsistent, "valid flags match the known sizes of every block");

    // decoders must reject garbage without crashing
    {
        std::vector<uint8_t> junk (7, 0xAB);
        check (! decodeEq2 (junk).valid, "decodeEq2 rejects 7 bytes");
        check (! decodeFruityCompressor (junk).valid, "decodeFruityCompressor rejects 7 bytes");
        check (! decodeReeverb2 (junk).valid, "decodeReeverb2 rejects 7 bytes");
        check (! decodeFruityDelay (junk).valid, "decodeFruityDelay rejects 7 bytes");
        check (! decodeFruityLimiter (junk).valid, "decodeFruityLimiter rejects 7 bytes");
        check (! decodeSoundgoodizer (junk).valid, "decodeSoundgoodizer rejects 7 bytes");
        check (! decodePitcher (junk).valid, "decodePitcher rejects 7 bytes");
        std::vector<uint8_t> empty;
        check (! decodeEq2 (empty).valid && ! decodePitcher (empty).valid && ! decodeFruityDelay (empty).valid, "decoders accept empty input");
        // oversized junk of the "right" sizes must not crash
        std::vector<uint8_t> big (512, 0x7f);
        (void) decodeEq2 (big); (void) decodeFruityCompressor (big); (void) decodeReeverb2 (big);
        (void) decodeFruityDelay (big); (void) decodeFruityLimiter (big); (void) decodeSoundgoodizer (big); (void) decodePitcher (big);
        check (true, "decoders survive oversized junk");
        // parse() on garbage / empty
        PresetFile g = parse (big.data(), 12);
        check (! g.valid, "parse() rejects junk");
        PresetFile z = parse (nullptr, 0);
        check (! z.valid && ! z.error.empty(), "parse() rejects null input with an error");
        check (! loadFile ("/tmp/definitely-not-a-real-file.fst").valid, "loadFile() reports a missing file");
    }

    // classify()
    check (classify ("Fruity Parametric EQ 2") == EffectKind::Eq, "classify Parametric EQ");
    check (classify ("Fruity Compressor") == EffectKind::Compressor, "classify Compressor");
    check (classify ("Fruity Limiter") == EffectKind::Limiter, "classify Limiter");
    check (classify ("Maximus") == EffectKind::Limiter, "classify Maximus");
    check (classify ("Soundgoodizer") == EffectKind::Limiter, "classify Soundgoodizer");
    check (classify ("Fruity Reeverb 2") == EffectKind::Reverb, "classify Reeverb");
    check (classify ("Fruity Delay 3") == EffectKind::Delay, "classify Delay");
    check (classify ("Fruity Phaser") == EffectKind::Phaser, "classify Phaser");
    check (classify ("Fruity Flangus") == EffectKind::Flanger, "classify Flangus");
    check (classify ("Fruity Chorus") == EffectKind::Chorus, "classify Chorus");
    check (classify ("Blood Overdrive") == EffectKind::Saturation, "classify Blood Overdrive");
    check (classify ("Pitcher") == EffectKind::Autotune, "classify Pitcher");
    check (classify ("Auto-Tune Evo VST") == EffectKind::Autotune, "classify Auto-Tune");
    check (classify ("Fruity Wrapper") == EffectKind::Wrapper, "classify Fruity Wrapper");
    check (classify ("Something Else") == EffectKind::Unknown, "classify unknown");
    check (std::string (effectKindName (EffectKind::Autotune)) == "Autotune", "effectKindName(Autotune)");

    std::printf ("\n%s (%d failure%s)\n", g_fail == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail == 0 ? 0 : 1;
}

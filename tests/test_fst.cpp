// VoltVox — portable .fst preset reader tests.
// Uses fixtures in tests/fixtures. Pass a directory of extra .fst files as argv[1]
// to run the same parse checks on a personal preset folder.
//
//   clang++ -std=c++17 -O2 -o /tmp/test_fst tests/test_fst.cpp Source/Presets/FstPreset.cpp
//   /tmp/test_fst tests/fixtures

#include "../Source/Presets/FstPreset.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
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

static std::string fixtureDir (int argc, char** argv)
{
    if (argc >= 2 && argv[1] != nullptr && argv[1][0] != '\0')
        return argv[1];
    return "tests/fixtures";
}

static bool readFile (const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream in (path, std::ios::binary);
    if (! in) return false;
    out.assign ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    return ! out.empty();
}

static const PluginSlot* findSlot (const PresetFile& f, const char* name)
{
    for (const auto& s : f.slots)
        if (s.pluginName == name) return &s;
    return nullptr;
}

static void checkParsedFile (const std::string& path, const std::string& label)
{
    PresetFile f = loadFile (path);
    check (f.valid, label + ": parses (valid)");
    check (! f.slots.empty(), label + ": has at least one slot");
    check (f.error.empty(), label + ": no error string (" + f.error + ")");
    bool allNamed = ! f.slots.empty();
    for (const auto& s : f.slots)
        if (s.pluginName.empty()) allNamed = false;
    check (allNamed, label + ": every slot has a plugin name");
}

int main (int argc, char** argv)
{
    const std::string dir = fixtureDir (argc, argv);
    std::printf ("=== fixtures in %s ===\n", dir.c_str());

    const std::string chainPath = dir + "/chain-delay.fst";
    const std::string delayPath = dir + "/delay-only.fst";
    const std::string truncPath = dir + "/truncated.fst";

    checkParsedFile (chainPath, "chain-delay.fst");
    checkParsedFile (delayPath, "delay-only.fst");

    {
        PresetFile f = loadFile (chainPath);
        check (f.slots.size() == 3, "chain-delay.fst has 3 slots (got " + std::to_string (f.slots.size()) + ")");
        check (! f.slots.empty() && f.slots[0].pluginName == "Fruity Compressor", "slot 0 is Fruity Compressor");
        check (findSlot (f, "Fruity Parametric EQ 2") != nullptr, "contains Fruity Parametric EQ 2");
        check (findSlot (f, "Fruity Delay 3") != nullptr, "contains Fruity Delay 3");
        check (f.chainName == "Main vocals", "chainName == Main vocals");
        check (f.flVersion == "20.1.1.795", "FL version == 20.1.1.795");
        check (! f.slots.empty() && f.slots[0].order == 2, "slot 0 order == 2");
        check (! f.slots.empty() && f.slots[0].paramsNew.size() == 32, "compressor 0xD5 block is 32 bytes");
        check (f.slots.size() > 1 && f.slots[1].paramsNew.size() == 108, "delay 0xD5 block is 108 bytes");
        check (f.slots.size() > 2 && f.slots[2].paramsNew.size() == 309, "EQ2 0xD5 block is 309 bytes");

        if (! f.slots.empty())
        {
            const CompState c = decodeFruityCompressor (f.slots[0].paramsNew);
            check (c.valid, "decodeFruityCompressor accepts the fixture block");
        }
        if (f.slots.size() > 1)
        {
            const DelayState d = decodeFruityDelay (f.slots[1].paramsNew);
            check (d.valid, "decodeFruityDelay accepts the Delay 3 fixture block");
            check (d.valid && d.timeMs > 200.0f && d.timeMs < 400.0f, "Delay 3 time is around 300 ms");
        }
        if (f.slots.size() > 2)
        {
            const Eq2State e = decodeEq2 (f.slots[2].paramsNew);
            check (e.valid, "decodeEq2 accepts the 309-byte fixture block");
        }

        const std::vector<uint8_t> bytes = serialise (f);
        check (bytes.size() > 20, "serialise produced bytes");
        check (bytes.size() > 4 && std::string ((const char*) bytes.data(), 4) == "FLhd", "serialised container starts with FLhd");
        PresetFile rt = parse (bytes.data(), bytes.size());
        check (rt.valid, "re-parsed serialised fixture is valid");
        check (rt.slots.size() == f.slots.size(), "round trip preserves slot count");
        check (rt.chainName == f.chainName, "round trip preserves chainName");
        if (rt.slots.size() == f.slots.size())
        {
            for (size_t i = 0; i < rt.slots.size(); ++i)
            {
                check (rt.slots[i].pluginName == f.slots[i].pluginName, "slot " + std::to_string (i) + " pluginName preserved");
                check (rt.slots[i].presetName == f.slots[i].presetName, "slot " + std::to_string (i) + " presetName preserved");
                check (rt.slots[i].order == f.slots[i].order, "slot " + std::to_string (i) + " order preserved");
                check (rt.slots[i].paramsNew == f.slots[i].paramsNew, "slot " + std::to_string (i) + " 0xD5 state preserved");
            }
        }
    }

    {
        PresetFile f = loadFile (delayPath);
        check (f.slots.size() == 1 && f.slots[0].pluginName == "Fruity Delay 3", "delay-only slot 0 == Fruity Delay 3");
        check (! f.slots.empty() && f.slots[0].presetName == "CRAZY ASS EQ", "delay-only presetName");
        check (! f.slots.empty() && f.slots[0].order == 19, "delay-only order == 19");
        check (f.chainName == "REC", "delay-only chainName == REC");
        check (f.flVersion == "20.0.1.451", "delay-only FL version");
    }

    {
        PresetFile t = loadFile (truncPath);
        check (! t.valid, "truncated FLdt chunk is not marked valid");
        check (t.error.find ("truncated") != std::string::npos, "truncated FLdt reports a truncated error (" + t.error + ")");
    }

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
        check (! decodeEq2 (empty).valid && ! decodePitcher (empty).valid && ! decodeFruityDelay (empty).valid, "decoders reject empty input");
        std::vector<uint8_t> big (512, 0x7f);
        (void) decodeEq2 (big); (void) decodeFruityCompressor (big); (void) decodeReeverb2 (big);
        (void) decodeFruityDelay (big); (void) decodeFruityLimiter (big); (void) decodeSoundgoodizer (big); (void) decodePitcher (big);
        check (true, "decoders survive oversized junk");
        PresetFile g = parse (big.data(), 12);
        check (! g.valid, "parse() rejects junk");
        PresetFile z = parse (nullptr, 0);
        check (! z.valid && ! z.error.empty(), "parse() rejects null input with an error");
        check (! loadFile ("/tmp/definitely-not-a-real-file.fst").valid, "loadFile() reports a missing file");
    }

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

    if (argc >= 3 && argv[2] != nullptr && argv[2][0] != '\0')
    {
        const std::string extra = argv[2];
        std::printf ("\n=== optional preset folder %s ===\n", extra.c_str());
        DIR* dp = opendir (extra.c_str());
        check (dp != nullptr, "optional preset folder opens");
        if (dp)
        {
            int n = 0;
            while (dirent* e = readdir (dp))
            {
                std::string name = e->d_name;
                if (name.size() < 4 || name.substr (name.size() - 4) != ".fst") continue;
                checkParsedFile (extra + "/" + name, name);
                ++n;
            }
            closedir (dp);
            check (n > 0, "optional folder contained .fst files");
        }
    }

    std::printf ("\n%s (%d failure%s)\n", g_fail == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail == 0 ? 0 : 1;
}

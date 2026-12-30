// Portable tests for the VST3 .vstpreset and .fxp readers.
#include "../Source/Plugins/PluginPreset.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_fail = 0;

static void check (bool ok, const std::string& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (! ok) ++g_fail;
}

static void putU32LE (std::vector<uint8_t>& o, uint32_t v)
{
    o.push_back ((uint8_t) (v & 0xff));
    o.push_back ((uint8_t) ((v >> 8) & 0xff));
    o.push_back ((uint8_t) ((v >> 16) & 0xff));
    o.push_back ((uint8_t) ((v >> 24) & 0xff));
}

static void putI64LE (std::vector<uint8_t>& o, int64_t v)
{
    for (int i = 0; i < 8; ++i)
        o.push_back ((uint8_t) ((uint64_t) v >> (8 * i)));
}

static void putU32BE (std::vector<uint8_t>& o, uint32_t v)
{
    o.push_back ((uint8_t) ((v >> 24) & 0xff));
    o.push_back ((uint8_t) ((v >> 16) & 0xff));
    o.push_back ((uint8_t) ((v >> 8) & 0xff));
    o.push_back ((uint8_t) (v & 0xff));
}

static void putF32BE (std::vector<uint8_t>& o, float f)
{
    uint32_t u = 0;
    std::memcpy (&u, &f, 4);
    putU32BE (o, u);
}

static std::vector<uint8_t> makeVst3Preset (const std::vector<uint8_t>& comp, const std::vector<uint8_t>& cont)
{
    std::vector<uint8_t> f;
    f.insert (f.end(), { 'V', 'S', 'T', '3' });
    putU32LE (f, 1);
    const char* classId = "ABCDEF0123456789ABCDEF0123456789";
    f.insert (f.end(), classId, classId + 32);
    const int64_t listOffset = 48 + (int64_t) comp.size() + (int64_t) cont.size();
    putI64LE (f, listOffset);
    f.insert (f.end(), comp.begin(), comp.end());
    f.insert (f.end(), cont.begin(), cont.end());
    f.insert (f.end(), { 'L', 'i', 's', 't' });
    putU32LE (f, cont.empty() ? 1u : 2u);
    f.insert (f.end(), { 'C', 'o', 'm', 'p' });
    putI64LE (f, 48);
    putI64LE (f, (int64_t) comp.size());
    if (! cont.empty())
    {
        f.insert (f.end(), { 'C', 'o', 'n', 't' });
        putI64LE (f, 48 + (int64_t) comp.size());
        putI64LE (f, (int64_t) cont.size());
    }
    return f;
}

static std::vector<uint8_t> makeFxCk (const std::vector<float>& params, const char* name)
{
    std::vector<uint8_t> f;
    f.insert (f.end(), { 'C', 'c', 'n', 'K' });
    const uint32_t byteSize = 48 + (uint32_t) params.size() * 4;
    putU32BE (f, byteSize);
    f.insert (f.end(), { 'F', 'x', 'C', 'k' });
    putU32BE (f, 1);
    putU32BE (f, 0xABCDEF01u);
    putU32BE (f, 1000);
    putU32BE (f, (uint32_t) params.size());
    char prg[28] {};
    std::strncpy (prg, name, 27);
    f.insert (f.end(), prg, prg + 28);
    for (float p : params) putF32BE (f, p);
    return f;
}

static std::vector<uint8_t> makeFPCh (const std::vector<uint8_t>& chunk)
{
    std::vector<uint8_t> f;
    f.insert (f.end(), { 'C', 'c', 'n', 'K' });
    putU32BE (f, 52 + (uint32_t) chunk.size());
    f.insert (f.end(), { 'F', 'P', 'C', 'h' });
    putU32BE (f, 1);
    putU32BE (f, 0x01020304u);
    putU32BE (f, 1);
    putU32BE (f, 0);
    char prg[28] {};
    std::strncpy (prg, "ChunkPreset", 27);
    f.insert (f.end(), prg, prg + 28);
    putU32BE (f, (uint32_t) chunk.size());
    f.insert (f.end(), chunk.begin(), chunk.end());
    return f;
}

int main()
{
    std::printf ("=== plugin preset readers ===\n");

    const std::vector<uint8_t> comp { 1, 2, 3, 4, 5, 6, 7, 8 };
    const std::vector<uint8_t> cont { 9, 10, 11 };
    auto preset = makeVst3Preset (comp, cont);
    auto parsed = vv::parseVst3Preset (preset.data(), preset.size());
    check (parsed.ok, "well-formed .vstpreset parses");
    check (parsed.component == comp, "Comp chunk bytes match");
    check (parsed.controller == cont, "Cont chunk bytes match");
    check (parsed.classId.size() == 32, "class id is 32 characters");

    auto noCont = makeVst3Preset (comp, {});
    auto parsed2 = vv::parseVst3Preset (noCont.data(), noCont.size());
    check (parsed2.ok && parsed2.controller.empty(), ".vstpreset without Cont still loads Comp");

    check (! vv::parseVst3Preset (nullptr, 0).ok, "null .vstpreset is rejected");
    std::vector<uint8_t> junk (64, 0x11);
    check (! vv::parseVst3Preset (junk.data(), junk.size()).ok, "junk .vstpreset is rejected");

    auto truncated = preset;
    truncated.resize (40);
    check (! vv::parseVst3Preset (truncated.data(), truncated.size()).ok, "truncated .vstpreset is rejected");

    auto badList = preset;
    badList[48 + comp.size() + cont.size()] = 'X';
    check (! vv::parseVst3Preset (badList.data(), badList.size()).ok, "missing List id is rejected");

    auto oob = preset;
    // smash Comp offset to a huge value
    const size_t listOff = 48 + comp.size() + cont.size();
    oob[listOff + 8] = 0xff;
    oob[listOff + 9] = 0xff;
    check (! vv::parseVst3Preset (oob.data(), oob.size()).ok, "out-of-range Comp offset is rejected");

    auto fx = makeFxCk ({ 0.0f, 0.5f, 1.0f }, "Lead Vox");
    auto fxParsed = vv::parseFxp (fx.data(), fx.size());
    check (fxParsed.ok && ! fxParsed.opaqueChunk, "FxCk program parses");
    check (fxParsed.params.size() == 3, "FxCk parameter count is 3");
    check (fxParsed.params.size() == 3 && std::fabs (fxParsed.params[1] - 0.5f) < 1.0e-6f, "FxCk floats are big-endian decoded");
    check (fxParsed.programName == "Lead Vox", "FxCk program name");
    check (fxParsed.fxId == (int32_t) 0xABCDEF01, "FxCk fxID");

    auto chunk = makeFPCh ({ 0xde, 0xad, 0xbe, 0xef });
    auto chParsed = vv::parseFxp (chunk.data(), chunk.size());
    check (chParsed.ok && chParsed.opaqueChunk, "FPCh program parses");
    check (chParsed.chunk.size() == 4 && chParsed.chunk[0] == 0xde, "FPCh chunk bytes");

    auto shortFx = fx;
    shortFx.resize (50);
    check (! vv::parseFxp (shortFx.data(), shortFx.size()).ok, "truncated FxCk is rejected");

    auto badCount = fx;
    // numParams is at offset 24, big-endian; set it huge
    badCount[24] = 0x00; badCount[25] = 0x01; badCount[26] = 0x00; badCount[27] = 0x00;
    check (! vv::parseFxp (badCount.data(), badCount.size()).ok, "FxCk with too many params is rejected");

    check (! vv::parseFxp (junk.data(), junk.size()).ok, "junk fxp is rejected");

    std::printf ("\n%s (%d failure%s)\n", g_fail == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail == 0 ? 0 : 1;
}

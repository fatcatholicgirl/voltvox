#include "PluginPreset.h"

#include <cstring>

namespace vv
{
namespace
{
inline uint32_t rdU32LE (const uint8_t* p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

inline int32_t rdI32LE (const uint8_t* p) { return (int32_t) rdU32LE (p); }

inline int64_t rdI64LE (const uint8_t* p)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v |= (uint64_t) p[i] << (8 * i);
    return (int64_t) v;
}

inline uint32_t rdU32BE (const uint8_t* p)
{
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | (uint32_t) p[3];
}

inline int32_t rdI32BE (const uint8_t* p) { return (int32_t) rdU32BE (p); }

inline float rdF32BE (const uint8_t* p)
{
    const uint32_t u = rdU32BE (p);
    float f = 0.0f;
    std::memcpy (&f, &u, 4);
    return f;
}

inline bool match4 (const uint8_t* p, const char* id)
{
    return std::memcmp (p, id, 4) == 0;
}

inline bool rangeOk (int64_t off, int64_t len, size_t size)
{
    if (off < 0 || len < 0) return false;
    const uint64_t uoff = (uint64_t) off;
    const uint64_t ulen = (uint64_t) len;
    if (uoff > size) return false;
    return ulen <= (uint64_t) size - uoff;
}
} // namespace

Vst3PresetData parseVst3Preset (const uint8_t* data, size_t size)
{
    Vst3PresetData out;
    if (data == nullptr || size < 48)
    {
        out.error = "vstpreset too small";
        return out;
    }
    if (! match4 (data, "VST3"))
    {
        out.error = "not a VST3 preset (missing 'VST3' header)";
        return out;
    }

    out.classId.assign (reinterpret_cast<const char*> (data + 8), 32);
    const int64_t listOffset = rdI64LE (data + 40);
    if (! rangeOk (listOffset, 8, size))
    {
        out.error = "vstpreset chunk-list offset is out of range";
        return out;
    }

    const uint8_t* list = data + (size_t) listOffset;
    if (! match4 (list, "List"))
    {
        out.error = "vstpreset chunk list is missing the 'List' id";
        return out;
    }
    const int32_t count = rdI32LE (list + 4);
    if (count < 0 || count > 128)
    {
        out.error = "vstpreset chunk-list count is invalid";
        return out;
    }
    const int64_t tableBytes = 8 + (int64_t) count * 20;
    if (! rangeOk (listOffset, tableBytes, size))
    {
        out.error = "vstpreset chunk list is truncated";
        return out;
    }

    bool sawComp = false;
    for (int32_t i = 0; i < count; ++i)
    {
        const uint8_t* e = list + 8 + (size_t) i * 20;
        const int64_t off = rdI64LE (e + 4);
        const int64_t len = rdI64LE (e + 12);
        if (! rangeOk (off, len, size))
        {
            out.error = "vstpreset chunk points outside the file";
            return out;
        }
        if (match4 (e, "Comp"))
        {
            out.component.assign (data + (size_t) off, data + (size_t) off + (size_t) len);
            sawComp = true;
        }
        else if (match4 (e, "Cont"))
        {
            out.controller.assign (data + (size_t) off, data + (size_t) off + (size_t) len);
        }
    }

    if (! sawComp || out.component.empty())
    {
        out.error = "vstpreset has no 'Comp' component chunk";
        return out;
    }
    out.ok = true;
    return out;
}

FxpData parseFxp (const uint8_t* data, size_t size)
{
    FxpData out;
    if (data == nullptr || size < 56)
    {
        out.error = "fxp too small";
        return out;
    }
    if (! match4 (data, "CcnK"))
    {
        out.error = "not an fxp file (missing 'CcnK')";
        return out;
    }

    const int32_t byteSize = rdI32BE (data + 4);
    if (byteSize < 48)
    {
        out.error = "fxp byteSize is invalid";
        return out;
    }
    // byteSize excludes the leading 'CcnK' and the size field itself.
    if ((size_t) byteSize + 8 > size)
    {
        out.error = "fxp is truncated";
        return out;
    }

    const bool isParam = match4 (data + 8, "FxCk");
    const bool isChunk = match4 (data + 8, "FPCh");
    if (! isParam && ! isChunk)
    {
        if (match4 (data + 8, "FxBk") || match4 (data + 8, "FBCh"))
            out.error = "FXB banks are not supported; load a single .fxp program";
        else
            out.error = "unrecognised fxp magic";
        return out;
    }

    out.fxId = rdI32BE (data + 16);
    out.fxVersion = rdI32BE (data + 20);
    const int32_t numParams = rdI32BE (data + 24);
    out.programName.assign (reinterpret_cast<const char*> (data + 28), 28);
    const auto nul = out.programName.find ('\0');
    if (nul != std::string::npos) out.programName.resize (nul);

    if (isChunk)
    {
        if (size < 60)
        {
            out.error = "fxp chunk header is truncated";
            return out;
        }
        const int32_t chunkSize = rdI32BE (data + 56);
        if (chunkSize < 0 || ! rangeOk (60, chunkSize, size))
        {
            out.error = "fxp chunk size is out of range";
            return out;
        }
        out.opaqueChunk = true;
        out.chunk.assign (data + 60, data + 60 + (size_t) chunkSize);
        out.ok = true;
        return out;
    }

    if (numParams < 0 || numParams > 65536)
    {
        out.error = "fxp parameter count is invalid";
        return out;
    }
    const int64_t paramBytes = (int64_t) numParams * 4;
    if (! rangeOk (56, paramBytes, size))
    {
        out.error = "fxp parameter list is truncated";
        return out;
    }
    out.params.resize ((size_t) numParams);
    for (int32_t i = 0; i < numParams; ++i)
        out.params[(size_t) i] = rdF32BE (data + 56 + (size_t) i * 4);
    out.ok = true;
    return out;
}
}

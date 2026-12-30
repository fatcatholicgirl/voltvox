// VoltVox — readers for VST3 .vstpreset and classic .fxp program files.
// Pure C++, no JUCE dependency. Integer and float fields follow each format's
// documented endianness; every length is bounds-checked.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vv
{
struct Vst3PresetData
{
    bool ok = false;
    std::string error;
    std::string classId;                 // 32 ASCII hex characters from the header
    std::vector<uint8_t> component;      // 'Comp' chunk
    std::vector<uint8_t> controller;     // 'Cont' chunk, empty if absent
};

// Steinberg VST3 preset container: 48-byte header, chunk data, then a 'List'
// table whose offset is stored at byte 40. Integers are little-endian.
Vst3PresetData parseVst3Preset (const uint8_t* data, size_t size);

struct FxpData
{
    bool ok = false;
    std::string error;
    bool opaqueChunk = false;            // true for 'FPCh', false for 'FxCk'
    int32_t fxId = 0;
    int32_t fxVersion = 0;
    std::string programName;
    std::vector<float> params;           // FxCk parameter list, native floats
    std::vector<uint8_t> chunk;          // FPCh opaque state
};

// Classic program file: 'CcnK' / 'FxCk' or 'FPCh'. Integers and floats on disk
// are big-endian. Parameter count is at offset 24; FxCk floats start at 56.
FxpData parseFxp (const uint8_t* data, size_t size);
}

// VoltVox — FL Studio .fst preset reader.
// .fst files are FL "FLhd"/"FLdt" chunk containers holding an FLP event stream.
// Pure C++, no dependencies.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vv::fst
{
struct WrappedPlugin
{
    std::string pluginName;     // e.g. "Auto-Tune_Evo_VST", "WaveShell-VST 9.2_x64"
    std::string vendor;         // e.g. "Antares Audio", "Waves"
    std::string originalPath;   // e.g. "C:\\Program Files\\...\\Auto-Tune_Evo_VST.dll"
    std::string chunkName;      // 4CC of the embedded chunk, e.g. "ExTA", "STAG", "M3AL"
    std::string presetName;     // e.g. "Start Me Up" (Waves XML preset name)
    std::string xmlPreset;      // full Waves-style XML preset blob when present
    std::vector<uint8_t> chunk; // raw wrapped-plugin state (FXP / VST chunk) when present
    bool valid = false;
};

struct PluginSlot
{
    int order = 0;                       // mixer insert index as stored by FL
    std::string pluginName;              // e.g. "Fruity Parametric EQ 2", "Pitcher", "Fruity Wrapper"
    std::string presetName;              // state name (0xCB)
    std::string mixPresetName;           // chain name (0xCC), repeated on first slot
    std::vector<int32_t> paramsOld;      // 0xD4 legacy parameter block
    std::vector<uint8_t> paramsNew;      // 0xD5 parameter block (nested 4CC chunks for many plugins)
    bool enabled = true;
    WrappedPlugin wrapped;               // populated when pluginName == "Fruity Wrapper"
    double mixLevel = 0.0;               // 0..1 from legacy block when available, -1 if unknown
    double pan = -1.0;                   // 0..1 when available
};

struct PresetFile
{
    bool valid = false;
    std::string error;
    std::string flVersion;               // e.g. "20.1.1.795"
    std::string chainName;               // 0xCC name (mixer state name)
    std::vector<PluginSlot> slots;

    // Human readable multi-line summary listing each slot, preset name and wrapped plugin info.
    std::string describe() const;
};

// Parses an .fst file held in memory.
PresetFile parse (const uint8_t* data, size_t size);
PresetFile loadFile (const std::string& path);

// Serialises a minimal FLhd/FLdt container holding the given slots (0xD4 blocks and 0xD5 state).
// Lets VoltVox-written chain presets be re-opened by this reader and by FL-style tools.
std::vector<uint8_t> serialise (const PresetFile& file);
bool saveFile (const PresetFile& file, const std::string& path);

// Extracts parameters from the Fruity Parametric EQ 2 state (7 bands) when present.
struct Eq2State
{
    bool valid = false;
    float freq[7] {};       // Hz
    float gainDb[7] {};     // dB
    float bandwidth[7] {};  // octaves
    bool enabled[7] {};
};
Eq2State decodeEq2 (const std::vector<uint8_t>& paramsNew);

struct CompState { bool valid = false; float thresholdDb = -18, ratio = 3, attackMs = 10, releaseMs = 100, gainDb = 0, kneeDb = 0; };
CompState decodeFruityCompressor (const std::vector<uint8_t>& paramsNew);

struct ReverbState { bool valid = false; float size = 0.5f, damp = 0.4f, wet = 0.2f, dry = 0.8f, predelayMs = 10, lowCutHz = 20, highCutHz = 20000, width = 1.0f; };
ReverbState decodeReeverb2 (const std::vector<uint8_t>& paramsNew);

struct DelayState { bool valid = false; float timeMs = 300, feedback = 0.35f, mix = 0.2f, lowCutHz = 20, highCutHz = 20000; };
DelayState decodeFruityDelay (const std::vector<uint8_t>& paramsNew);

struct LimiterState { bool valid = false; float ceilingDb = -0.3f, gainDb = 0, attackMs = 1, releaseMs = 100, thresholdDb = -6; };
LimiterState decodeFruityLimiter (const std::vector<uint8_t>& paramsNew);

// Soundgoodizer: mode 0..3 and amount 0..1
struct SoundgoodizerState { bool valid = false; int mode = 0; float amount = 0.5f; };
SoundgoodizerState decodeSoundgoodizer (const std::vector<uint8_t>& paramsNew);

// Pitcher (FL autotune): key, scale, speed, midi channel etc. when decodable.
struct PitcherState { bool valid = false; int key = 0; int scale = 0; float speed = 0.5f; float correction = 1.0f; float mix = 1.0f; };
PitcherState decodePitcher (const std::vector<uint8_t>& paramsNew);

// Maps an FL plugin name to a friendly effect kind used by the VoltVox translator.
enum class EffectKind { Unknown, Eq, Compressor, Limiter, Reverb, Delay, Phaser, Flanger, Chorus, Saturation, Autotune, Wrapper };
EffectKind classify (const std::string& flPluginName);
const char* effectKindName (EffectKind k);
}

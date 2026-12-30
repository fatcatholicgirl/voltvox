// VoltVox — translates FL Studio .fst effect chains into VoltVox state:
//  * FL native effects (Parametric EQ 2, Compressor, Limiter, Reeverb 2, Delay, Soundgoodizer,
//    Maximus, Pitcher…) are mapped onto the built-in vocal chain / insert rack
//  * Fruity Wrapper slots are matched against installed VST3/VST2/AU plugins and their
//    embedded state chunk is applied when possible
#pragma once
#include <JuceHeader.h>
#include "Presets/FstPreset.h"
#include "Dsp/VocalChain.h"

class PluginHost;
class PluginRack;

struct FstImportResult
{
    vv::VocalChainParams chain;
    struct Request
    {
        juce::String query;          // plugin name to look for (fuzzy)
        juce::String display;        // what the .fst called it
        juce::String presetName;
        std::vector<uint8_t> chunk;
        bool tryState = false;
    };
    std::vector<Request> requests;
    juce::StringArray report;
    int mappedToBuiltins = 0;
    int skipped = 0;
};

class FstTranslator
{
public:
    // Applies the preset onto ioParams (starting from the current values) and fills the report.
    static FstImportResult apply (const vv::fst::PresetFile& preset, vv::VocalChainParams& ioParams);

    // Performs the external plugin requests on the rack (message thread). Appends to result.report.
    static void runRequests (FstImportResult& result, PluginHost& host, PluginRack& rack);
};

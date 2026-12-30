// VoltVox — plugin hosting (VST3 / VST2 / AU), insert rack, plugin manager.
#pragma once
#include <JuceHeader.h>
#include "Util/Utf8.h"

class PluginHost;

// ---------------------------------------------------------------------------------------------
// PluginRack — 6 insert slots processed on the vocal bus. Audio-thread safe (try-lock).
// ---------------------------------------------------------------------------------------------
class PluginRack
{
public:
    static constexpr int kMaxSlots = 6;

    explicit PluginRack (PluginHost& hostToUse);
    ~PluginRack();

    void prepare (double sampleRate, int maxBlockSize);
    void releaseResources();
    void process (juce::AudioBuffer<float>& buffer, int startSample, int numSamples);
    void reset();

    int  getNumSlots() const { return kMaxSlots; }
    bool isSlotFilled (int slot) const;
    juce::String getSlotName (int slot) const;
    juce::String getSlotFormat (int slot) const;
    juce::AudioPluginFormatManager& getFormatManager();
    void setBypass (int slot, bool shouldBypass);
    bool isBypassed (int slot) const;

    int  addPlugin (const juce::PluginDescription& desc, int slot = -1);
    bool addPluginFromFile (const juce::File& file, int slot = -1);
    void removeSlot (int slot);

    void showEditor (int slot);
    void closeEditor (int slot);
    bool isEditorOpen (int slot) const;

    bool loadPresetFile (int slot, const juce::File& file, juce::String& report);
    bool loadState (int slot, const void* data, size_t size);
    bool saveState (int slot, juce::MemoryBlock& dest) const;

    juce::AudioPluginInstance* getPlugin (int slot) const;
    bool hasAnyPlugin() const;
    int  getPluginsToLoad() const { return pluginsLoaded.load(); }

    std::function<void()> onChanged;
    std::function<void (const juce::String&)> onMessage;

private:
    struct Slot
    {
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::String formatName;
        std::atomic<bool> bypass { false };
        juce::AudioBuffer<float> dry;
    };

    void closeAllEditors();

    PluginHost& host;
    mutable juce::CriticalSection lock;
    Slot slots[kMaxSlots];
    double sr = 48000.0;
    int bs = 512;
    std::atomic<int> pluginsLoaded { 0 };
    std::unique_ptr<juce::DocumentWindow> windows[kMaxSlots];

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginRack)
};

// ---------------------------------------------------------------------------------------------
// PluginHost — format manager, known plugin list, scanner, installer.
// ---------------------------------------------------------------------------------------------
class PluginHost : private juce::Timer
{
public:
    PluginHost();
    ~PluginHost() override;

    void initialise();
    PluginRack& getRack() { return rack; }

    juce::Array<juce::PluginDescription> getDescriptions() const;          // thread-safe copy
    int getNumDescriptions() const;
    bool findMatching (const juce::String& query, juce::PluginDescription& out) const; // fuzzy match

    void startScan (bool forceRescan, std::function<void (float, const juce::String&)> progress);
    void scanFileAsync (const juce::File& file);
    bool isScanning() const { return scanning.load(); }
    void clearBlacklist() { knownList.clearBlacklistedFiles(); }

    // Copies a .vst3 / .vst / .component bundle into the user plug-in folder and rescans it.
    bool installPluginFile (const juce::File& source, juce::String& message);

    static juce::File getUserPluginDir (const juce::String& extensionLower);
    static juce::File getAppDataDir();

    std::unique_ptr<juce::AudioPluginInstance> createInstance (const juce::PluginDescription&, double sr, int bs, juce::String& error);
    juce::AudioPluginFormatManager& getFormatManager() { return formats; }

    std::function<void()> onListChanged;
    std::function<void (float, const juce::String&)> onScanProgress;
    std::function<void()> onScanFinished;

private:
    void timerCallback() override;
    void loadCache();
    void saveCache();

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList knownList;
    PluginRack rack { *this };
    bool initialised = false;
    std::atomic<bool> scanning { false };
    bool scanThreadRunning = false;
    double lastScanTime = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginHost)
};

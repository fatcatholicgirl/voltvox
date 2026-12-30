// VoltVox — main window UI.
#pragma once
#include <JuceHeader.h>
#include "Util/Utf8.h"
#include "Engine/AudioEngine.h"
#include "Plugins/PluginHost.h"
#include "Presets/FstPreset.h"
#include "Presets/FstTranslator.h"

namespace vvui
{
    // Single font factory for the whole UI: JUCE 8 "portable" metrics, pixel height.
    juce::Font font (float pixelHeight, bool bold = false);
}

class VoltLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    VoltLookAndFeel();
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;
    juce::Font getAlertWindowFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getSliderPopupFont (juce::Slider&) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
};

// A labelled, coloured on/off switch
class SmallToggle final : public juce::ToggleButton
{
public:
    SmallToggle() = default;
    void paintButton (juce::Graphics&, bool, bool) override;
};

// Vertical peak meter
class LevelMeter final : public juce::Component,
                          public juce::SettableTooltipClient
{
public:
    explicit LevelMeter (const juce::Colour& c) : colour (c) {}
    void setLevel (float linearPeak);
    void paint (juce::Graphics&) override;
private:
    float display = 0.0f;
    juce::Colour colour;
};

class WaveformView final : public juce::Component
{
public:
    explicit WaveformView (AudioEngine& e);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void setZoom (double visibleSecondsPerScreen);
    double getZoom() const { return viewLen; }
    void setFollow (bool on) { follow = on; }
    std::function<void()> onEdited;

private:
    double xToTime (int x) const;
    int timeToX (double t) const;
    void drawLane (juce::Graphics&, const juce::AudioBuffer<float>& buf, double bufRate, juce::Rectangle<int> area, const juce::Colour& col, const std::vector<int>& slices) const;

    AudioEngine& engine;
    double viewStart = 0.0, viewLen = 24.0;
    bool dragging = false, looping = false, follow = true;
    double dragStartTime = 0.0;
};

class StepGrid final : public juce::Component
{
public:
    StepGrid();
    vv::ChopPattern pattern;
    int hotStep = -1;
    std::function<void()> onChanged;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    static juce::Colour colourFor (vv::StepOp op);
};

class PluginManagerWindow final : public juce::DocumentWindow
{
public:
    PluginManagerWindow (PluginHost& hostToUse, std::function<void (const juce::PluginDescription&)> onAdd);
    void closeButtonPressed() override { setVisible (false); }
    class ListModel;
private:
    PluginHost& host;
    std::function<void (const juce::PluginDescription&)> addCallback;
};

class MainComponent final : public juce::Component,
                            public juce::Timer,
                            public juce::KeyListener,
                            public juce::FileDragAndDropTarget
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key, juce::Component* origin) override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void timerCallback() override;
    void loadDemoSession (const juce::File& beatFile, const juce::File& vocalFile);
    // Imports an FL .fst preset, applies it to the chain (optional) and returns the report text.
    juce::String importFstFile (const juce::File& fstFile, bool replaceChain);
    bool saveSessionFile (const juce::File&);
    bool loadSessionFile (const juce::File&);

private:
    // UI construction helpers
    void buildTopBar();
    void buildDevicePanel();
    void buildTakesPanel();
    void buildChopPanel();
    void buildChainPanel();
    void buildInsertsPanel();
    void refreshChainUI();
    void refreshInsertsUI();
    void refreshTakesList();
    void refreshChopUI();
    void pushParamsToEngine();
    void setStatus (const juce::String& s);

    juce::Slider& addKnob (juce::Component* parent, const juce::String& name, double min, double max, double step,
                           double value, const juce::String& suffix, int x, int y,
                           std::function<float()> getter, std::function<void (float)> setter);
    juce::TextButton& addButton (juce::Component* parent, const juce::String& text, std::function<void()> onClick);

    juce::Label& addGroupTitle (juce::Component* parent, const juce::String& text, int x, int y, SmallToggle* toggle = nullptr);

    // actions
    void importBeat();
    void importBeatFile (const juce::File&);
    void importFst (bool replaceChain);
    void exportMix();
    void exportVocalPrint();
    void saveSession();
    void openSession();
    void openPluginManager();
    void showAddPluginMenu (int targetSlot);
    void loadPresetIntoSlot (int slot);
    void loadPluginFileIntoApp();
    void doAutoChop();
    bool handleDroppedFiles (const juce::StringArray& files);

    // core objects (order matters: host before engine)
    PluginHost host;
    AudioEngine engine;

    VoltLookAndFeel lookAndFeel;
    vv::VocalChainParams params;
    int chopTarget = 2;

    // top bar
    juce::TextButton importBeatButton, importFstButton, exportButton, pluginsButton, devicesButton, saveButton, openButton;
    juce::TextButton playButton, stopButton, recButton, loopButton, metronomeButton;
    juce::Slider tempoSlider;
    juce::Label positionLabel, cpuLabel, deviceLabel, statusLabel;
    int barBeat = 0;

    // device panel
    juce::ComboBox deviceCombo, inputChannelCombo, sampleRateCombo, bufferSizeCombo;
    SmallToggle monitorToggle;
    LevelMeter inputMeter { juce::Colours::orange };
    LevelMeter outputMeter { juce::Colours::limegreen };
    juce::Label inputSectionLabel, deviceInfoLabel;

    // takes
    juce::ListBox takesList;
    class TakesModel;
    std::unique_ptr<TakesModel> takesModel;
    juce::TextButton deleteTakeButton, addTakeFromFileButton;

    // waveform
    WaveformView waveform;
    juce::TextButton zoomInButton, zoomOutButton, followButton;
    juce::Label takesTitleLabel, autoSensLabel;

    // chop panel
    SmallToggle chopEnable;
    juce::ComboBox chopTargetCombo, chopPresetCombo, chopDivisionCombo, chopLenCombo, autoStyleCombo;
    juce::Slider autoSensitivity;
    juce::TextButton autoChopButton, chopApplyButton;
    StepGrid stepGrid;
    int chopPresetStart = 1000;
    int chopStyleStart = 1000;

    // chain panel
    juce::Viewport chainViewport;
    juce::Component chainContent;
    struct ChainKnob { std::unique_ptr<juce::Slider> slider; std::unique_ptr<juce::Label> label; std::unique_ptr<SmallToggle> bypass; };
    std::vector<ChainKnob> chainKnobs;
    std::function<void()> onAnyChainChange;
    SmallToggle* gateOnToggle = nullptr;
    SmallToggle* hpfOnToggle = nullptr;
    SmallToggle* eqOnToggle = nullptr;
    SmallToggle* deEssOnToggle = nullptr;
    SmallToggle* compOnToggle = nullptr;
    SmallToggle* satOnToggle = nullptr;
    SmallToggle* delayOnToggle = nullptr;
    SmallToggle* reverbOnToggle = nullptr;
    SmallToggle* limiterOnToggle = nullptr;
    std::vector<std::unique_ptr<SmallToggle>> groupToggles;
    juce::Label compGRLabel;
    int chainContentHeight = 0;

    // inserts
    juce::Viewport insertViewport;
    juce::Component insertContent;
    struct InsertRow
    {
        juce::Label nameLabel;
        juce::TextButton bypassButton, editButton, removeButton, presetButton;
    };
    InsertRow insertRows[PluginRack::kMaxSlots];
    juce::TextButton addPluginButton, openFstButton, addPluginFileButton;
    juce::Array<juce::PluginDescription> cachedDescriptions;
    std::unique_ptr<PluginManagerWindow> pluginManager;

    juce::Component::SafePointer<MainComponent> safeThis { this };
    juce::String pendingStatus;
    int uiRefreshTicks = 0;
    bool lastRecState = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

// VoltVox — main window implementation.
#include "UI/MainComponent.h"

namespace
{
const juce::Colour kBg (0xff14161a);
const juce::Colour kPanel (0xff1d2026);
const juce::Colour kPanel2 (0xff23272f);
const juce::Colour kAccent (0xff35d6c4);
const juce::Colour kText (0xffe8eaed);
const juce::Colour kDim (0xff8b929e);
const juce::Colour kRec (0xffff4d4d);
}

// =============================================================================================
class MainComponent::TakesModel final : public juce::ListBoxModel
{
public:
    explicit TakesModel (AudioEngine& e) : engine (e) {}
    int getNumRows() override { return engine.getNumTakes(); }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        engine.selectTake (row);
        if (onSelected) onSelected (row);
    }
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (selected) g.fillAll (kAccent.withAlpha (0.18f));
        g.setColour (row == engine.getSelectedTake() ? kAccent : kText);
        g.setFont (vvui::font (12.5f));
        g.drawText (engine.getTakeName (row), 6, 0, width - 60, height, juce::Justification::centredLeft, true);
        g.setColour (kDim);
        g.drawText (juce::String (engine.getTakeLengthSeconds (row), 1) + "s", width - 56, 0, 50, height, juce::Justification::centredRight);
    }
    AudioEngine& engine;
    std::function<void (int)> onSelected;
};

// =============================================================================================
MainComponent::MainComponent()
    : engine (host), waveform (engine)
{
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    setOpaque (true);

    host.initialise();
    host.onListChanged   = [this] { cachedDescriptions = host.getDescriptions(); refreshInsertsUI(); };
    host.onScanProgress  = [this] (float prog, const juce::String& what) { setStatus ("Scanner " + juce::String (juce::roundToInt (prog * 100.0f)) + vv::utf8 ("% — ") + what); };
    host.onScanFinished  = [this] { cachedDescriptions = host.getDescriptions(); refreshInsertsUI(); setStatus ("Plugin scan complete: " + juce::String (cachedDescriptions.size()) + " plugins available"); };
    host.getRack().onChanged = [this] { refreshInsertsUI(); };
    host.getRack().onMessage = [this] (const juce::String& m) { setStatus (m); };

    engine.initialise();
    engine.setChainParams (params);
    engine.onStatusMessage = [this] (const juce::String& m) { setStatus (m); };
    engine.onTakesChanged  = [this] { refreshTakesList(); waveform.repaint(); };
    engine.onRecordStopped = [this] { waveform.repaint(); };

    cachedDescriptions = host.getDescriptions();

    buildTopBar();
    buildDevicePanel();
    buildTakesPanel();
    buildChopPanel();
    buildChainPanel();
    buildInsertsPanel();

    addAndMakeVisible (waveform);
    waveform.onEdited = [this] { setStatus (engine.isLooping()
        ? "Loop " + juce::String (engine.getLoopStart(), 2) + vv::utf8 ("s – ") + juce::String (engine.getLoopEnd(), 2) + "s"
        : "Position " + juce::String (engine.getPositionSeconds(), 2) + "s"); };

    statusLabel.setFont (vvui::font (11.5f));
    statusLabel.setColour (juce::Label::textColourId, kDim);
    addAndMakeVisible (statusLabel);

    setSize (1400, 900);
    setWantsKeyboardFocus (true);
    addKeyListener (this);
    startTimerHz (20);
    setStatus (vv::utf8 ("Ready. UA Volt auto-detected when present · drop audio / .fst / .vst3 anywhere in the window"));
}

MainComponent::~MainComponent()
{
    stopTimer();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    pluginManager.reset();
    host.getRack().onChanged = nullptr;
    host.onListChanged = nullptr;
}

// ------------------------------------------------------------------------------------------- top bar
void MainComponent::buildTopBar()
{
    addAndMakeVisible (playButton);  playButton.setButtonText ("Play");  playButton.onClick = [this] { engine.togglePlay(); };
    addAndMakeVisible (stopButton);  stopButton.setButtonText ("Stop");  stopButton.onClick = [this] { engine.stop(); engine.setPositionSeconds (0.0); };
    addAndMakeVisible (recButton);   recButton.setButtonText ("REC");
    recButton.setColour (juce::TextButton::buttonOnColourId, kRec);
    recButton.onClick = [this]
    {
        engine.setRecording (! engine.isRecording());
        recButton.setColour (juce::TextButton::buttonColourId, engine.isRecording() ? kRec : kPanel2);
    };
    addAndMakeVisible (loopButton);  loopButton.setButtonText ("Loop");
    loopButton.setClickingTogglesState (true);
    loopButton.onClick = [this]
    {
        engine.setLoop (loopButton.getToggleState(), engine.getLoopStart(), engine.getLoopEnd());
    };
    addAndMakeVisible (metronomeButton); metronomeButton.setButtonText ("Click");
    metronomeButton.setClickingTogglesState (true);
    metronomeButton.onClick = [this] { engine.setMetronome (metronomeButton.getToggleState()); };

    addAndMakeVisible (tempoSlider);
    tempoSlider.setSliderStyle (juce::Slider::LinearBar);
    tempoSlider.setRange (40.0, 240.0, 0.5);
    tempoSlider.setValue (engine.getTempo(), juce::dontSendNotification);
    tempoSlider.setTextValueSuffix (" BPM");
    tempoSlider.onValueChange = [this] { engine.setTempo (tempoSlider.getValue()); };

    addAndMakeVisible (positionLabel);
    positionLabel.setFont (vvui::font (20.0f, true));
    positionLabel.setJustificationType (juce::Justification::centredLeft);
    positionLabel.setText ("00:00.00", juce::dontSendNotification);

    addAndMakeVisible (cpuLabel);
    cpuLabel.setFont (vvui::font (11.0f));
    cpuLabel.setColour (juce::Label::textColourId, kDim);

    addAndMakeVisible (deviceLabel);
    deviceLabel.setFont (vvui::font (11.5f));
    deviceLabel.setColour (juce::Label::textColourId, kDim);
    deviceLabel.setJustificationType (juce::Justification::centredRight);

    addAndMakeVisible (importBeatButton); importBeatButton.setButtonText (vv::utf8 ("Beat…"));   importBeatButton.onClick = [this] { importBeat(); };
    addAndMakeVisible (importFstButton);  importFstButton.setButtonText (vv::utf8 ("FST…"));     importFstButton.onClick = [this] { importFst (true); };
    addAndMakeVisible (exportButton);     exportButton.setButtonText (vv::utf8 ("Export…"));      exportButton.onClick = [this] { exportMix(); };
    addAndMakeVisible (pluginsButton);    pluginsButton.setButtonText ("Plugins");     pluginsButton.onClick = [this] { openPluginManager(); };
    addAndMakeVisible (saveButton);       saveButton.setButtonText ("Save");        saveButton.onClick = [this] { saveSession(); };
    addAndMakeVisible (openButton);       openButton.setButtonText ("Open");        openButton.onClick = [this] { openSession(); };
    addAndMakeVisible (devicesButton);    devicesButton.setButtonText ("Devices");
    devicesButton.onClick = [this]
    {
        juce::PopupMenu m;
        auto names = engine.getOutputDeviceNames();
        for (int i = 0; i < names.size(); ++i)
            m.addItem (i + 1, names[i], true, names[i] == deviceLabel.getText().upToFirstOccurrenceOf (vv::utf8 (" ·"), false, false));
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&devicesButton), [this, names] (int r)
        {
            if (r > 0 && r <= names.size())
            {
                engine.setOutputDevice (names[r - 1]);
                setStatus ("Audio device: " + names[r - 1]);
            }
        });
    };

    addAndMakeVisible (zoomInButton);  zoomInButton.setButtonText ("+");  zoomInButton.onClick = [this] { waveform.setZoom (waveform.getZoom() * 0.7); };
    addAndMakeVisible (zoomOutButton); zoomOutButton.setButtonText (vv::utf8 ("−")); zoomOutButton.onClick = [this] { waveform.setZoom (waveform.getZoom() * 1.4); };
    addAndMakeVisible (followButton);  followButton.setButtonText ("Wide");
    followButton.onClick = [this]
    {
        if (waveform.getZoom() > 60.0) waveform.setZoom (24.0);
        else waveform.setZoom (600.0);
    };
}

// ------------------------------------------------------------------------------------------- device
void MainComponent::buildDevicePanel()
{
    inputSectionLabel.setText ("INPUT / DEVICE", juce::dontSendNotification);
    inputSectionLabel.setFont (vvui::font (11.0f, true));
    inputSectionLabel.setColour (juce::Label::textColourId, kAccent);
    addAndMakeVisible (inputSectionLabel);

    auto names = engine.getOutputDeviceNames();
    for (int i = 0; i < names.size(); ++i)
        deviceCombo.addItem (names[i], i + 1);
    deviceCombo.onChange = [this]
    {
        const auto n = deviceCombo.getText();
        if (n.isNotEmpty() && ! n.startsWith ("("))
        {
            engine.setOutputDevice (n);
            setStatus ("Audio device: " + n);
        }
    };
    addAndMakeVisible (deviceCombo);

    inputChannelCombo.addItem ("Input 1 (mic)", 1);
    inputChannelCombo.addItem ("Input 2 (line)", 2);
    inputChannelCombo.addItem ("Input 3", 3);
    inputChannelCombo.addItem ("Input 4", 4);
    inputChannelCombo.addItem ("Input 5", 5);
    inputChannelCombo.addItem ("Input 6", 6);
    inputChannelCombo.setSelectedId (1, juce::dontSendNotification);
    inputChannelCombo.onChange = [this] { engine.setInputChannel (inputChannelCombo.getSelectedId() - 1); };
    addAndMakeVisible (inputChannelCombo);

    sampleRateCombo.addItem ("44100", 1);
    sampleRateCombo.addItem ("48000", 2);
    sampleRateCombo.addItem ("88200", 3);
    sampleRateCombo.addItem ("96000", 4);
    sampleRateCombo.setSelectedId (2, juce::dontSendNotification);
    sampleRateCombo.onChange = [this]
    {
        const double r = sampleRateCombo.getSelectedId() == 1 ? 44100.0 : sampleRateCombo.getSelectedId() == 2 ? 48000.0 : sampleRateCombo.getSelectedId() == 3 ? 88200.0 : 96000.0;
        engine.setSampleRate (r);
    };
    addAndMakeVisible (sampleRateCombo);

    bufferSizeCombo.addItem ("64", 64);
    bufferSizeCombo.addItem ("128", 128);
    bufferSizeCombo.addItem ("256", 256);
    bufferSizeCombo.addItem ("512", 512);
    bufferSizeCombo.addItem ("1024", 1024);
    bufferSizeCombo.setSelectedId (256, juce::dontSendNotification);
    bufferSizeCombo.onChange = [this] { engine.setBufferSize (bufferSizeCombo.getSelectedId()); };
    addAndMakeVisible (bufferSizeCombo);

    monitorToggle.setButtonText ("Monitor input thru chain");
    monitorToggle.setToggleState (false, juce::dontSendNotification);
    monitorToggle.onClick = [this] { engine.setMonitor (monitorToggle.getToggleState()); };
    addAndMakeVisible (monitorToggle);

    addAndMakeVisible (inputMeter);
    addAndMakeVisible (outputMeter);

    deviceInfoLabel.setFont (vvui::font (11.0f));
    deviceInfoLabel.setColour (juce::Label::textColourId, kDim);
    deviceInfoLabel.setText ("Volt 1: ch 1 = mic, ch 2 = line/instr\nVolt 2: ch 1-2 = mic/line", juce::dontSendNotification);
    addAndMakeVisible (deviceInfoLabel);
}

void MainComponent::buildTakesPanel()
{
    takesModel = std::make_unique<TakesModel> (engine);
    takesModel->onSelected = [this] (int row)
    {
        takesList.repaint();
        waveform.repaint();
        setStatus ("Selected " + engine.getTakeName (row));
    };
    takesList.setModel (takesModel.get());
    takesList.setRowHeight (22);
    takesList.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff171a1f));
    addAndMakeVisible (takesList);

    deleteTakeButton.setButtonText ("Delete take");
    deleteTakeButton.onClick = [this]
    {
        const int sel = takesList.getSelectedRow();
        if (sel >= 0) { engine.removeTake (sel); refreshTakesList(); }
    };
    addAndMakeVisible (deleteTakeButton);

    takesTitleLabel.setText ("TAKES", juce::dontSendNotification);
    takesTitleLabel.setFont (vvui::font (11.0f, true));
    takesTitleLabel.setColour (juce::Label::textColourId, kAccent);
    addAndMakeVisible (takesTitleLabel);

    autoSensLabel.setText ("sensitivity", juce::dontSendNotification);
    autoSensLabel.setColour (juce::Label::textColourId, kDim);
    autoSensLabel.setFont (vvui::font (11.0f));
    addAndMakeVisible (autoSensLabel);

    addTakeFromFileButton.setButtonText (vv::utf8 ("Load vocal WAV…"));
    addTakeFromFileButton.onClick = [this]
    {
        auto chooser = std::make_shared<juce::FileChooser> ("Load a vocal take (WAV/AIFF/MP3/FLAC)", juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.aiff;*.aif;*.mp3;*.flac;*.m4a;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this, chooser] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
            if (reader == nullptr) { setStatus ("Unsupported file: " + f.getFileName()); return; }
            if (! engine.addTakeFromFile (f)) setStatus ("Could not load " + f.getFileName());
            else { refreshTakesList(); waveform.repaint(); setStatus ("Loaded vocal " + f.getFileName()); }
        });
    };
    addAndMakeVisible (addTakeFromFileButton);
}

// ------------------------------------------------------------------------------------------- chop
void MainComponent::buildChopPanel()
{
    chopEnable.setButtonText ("CHOP / STUTTER ENGINE");
    chopEnable.setToggleState (false, juce::dontSendNotification);
    chopEnable.onClick = [this] { stepGrid.pattern.enabled = chopEnable.getToggleState(); engine.setChopPattern (stepGrid.pattern, chopTarget); };
    addAndMakeVisible (chopEnable);

    chopTargetCombo.addItem ("Vocal", 1);
    chopTargetCombo.addItem ("Beat", 2);
    chopTargetCombo.addItem ("Vocal + Beat", 3);
    chopTargetCombo.setSelectedId (3, juce::dontSendNotification);
    chopTargetCombo.onChange = [this]
    {
        const int id = chopTargetCombo.getSelectedId();
        chopTarget = id == 1 ? 0 : (id == 2 ? 1 : 2);
        engine.setChopPattern (stepGrid.pattern, chopTarget);
    };
    addAndMakeVisible (chopTargetCombo);

    for (int i = 0; i < vv::ChopPattern::numPresets(); ++i)
        chopPresetCombo.addItem (vv::ChopPattern::presetName (i), i + 1);
    chopPresetCombo.setTextWhenNothingSelected (vv::utf8 ("Pattern preset…"));
    chopPresetCombo.onChange = [this]
    {
        const int idx = chopPresetCombo.getSelectedItemIndex();
        if (idx < 0) return;
        stepGrid.pattern = vv::ChopPattern::makePreset (idx);
        stepGrid.pattern.stepsPerBeat = chopDivisionCombo.getSelectedId() > 0 ? chopDivisionCombo.getSelectedId() : stepGrid.pattern.stepsPerBeat;
        stepGrid.pattern.enabled = true;
        chopEnable.setToggleState (true, juce::dontSendNotification);
        engine.setChopPattern (stepGrid.pattern, chopTarget);
        refreshChopUI();
        stepGrid.repaint();
    };
    addAndMakeVisible (chopPresetCombo);

    chopDivisionCombo.addItem ("1/8 grid", 2);
    chopDivisionCombo.addItem ("1/16 grid", 4);
    chopDivisionCombo.addItem ("1/32 grid", 8);
    chopDivisionCombo.setSelectedId (4, juce::dontSendNotification);
    chopDivisionCombo.onChange = [this]
    {
        stepGrid.pattern.stepsPerBeat = chopDivisionCombo.getSelectedId();
        engine.setChopPattern (stepGrid.pattern, chopTarget);
    };
    addAndMakeVisible (chopDivisionCombo);

    chopLenCombo.addItem ("stutter 1/32 (0.125 beat)", 1);
    chopLenCombo.addItem ("stutter 1/16 (0.25 beat)", 2);
    chopLenCombo.addItem ("stutter 1/8 (0.5 beat)", 3);
    chopLenCombo.addItem ("stutter 1/4 (1 beat)", 4);
    chopLenCombo.setSelectedId (2, juce::dontSendNotification);
    chopLenCombo.onChange = [this]
    {
        static const float lens[] = { 0.125f, 0.25f, 0.5f, 1.0f };
        const int id = chopLenCombo.getSelectedId();
        stepGrid.pattern.stutterBeats = lens[juce::jlimit (0, 3, id - 1)];
        engine.setChopPattern (stepGrid.pattern, chopTarget);
    };
    addAndMakeVisible (chopLenCombo);

    addAndMakeVisible (stepGrid);
    stepGrid.onChanged = [this]
    {
        chopEnable.setToggleState (true, juce::dontSendNotification);
        engine.setChopPattern (stepGrid.pattern, chopTarget);
    };

    for (int i = 0; i < vv::numAutoChopStyles(); ++i)
        autoStyleCombo.addItem (vv::autoChopStyleName (i), i + 1);
    autoStyleCombo.setSelectedId (1, juce::dontSendNotification);
    addAndMakeVisible (autoStyleCombo);

    autoSensitivity.setSliderStyle (juce::Slider::LinearHorizontal);
    autoSensitivity.setRange (0.0, 1.0, 0.01);
    autoSensitivity.setValue (0.5, juce::dontSendNotification);
    autoSensitivity.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    autoSensitivity.setTooltip ("Transient detection sensitivity");
    addAndMakeVisible (autoSensitivity);

    autoChopButton.setButtonText ("AUTO CHOP");
    autoChopButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffb0532a));
    autoChopButton.onClick = [this] { doAutoChop(); };
    addAndMakeVisible (autoChopButton);
}

void MainComponent::refreshChopUI()
{
    chopEnable.setToggleState (stepGrid.pattern.enabled, juce::dontSendNotification);
    stepGrid.repaint();
}

// ------------------------------------------------------------------------------------------- chain
juce::Label& MainComponent::addGroupTitle (juce::Component* parent, const juce::String& text, int x, int y, SmallToggle* toggle)
{
    auto* l = new juce::Label();
    l->setText (text, juce::dontSendNotification);
    l->setFont (vvui::font (11.0f, true));
    l->setColour (juce::Label::textColourId, kAccent);
    l->setBounds (x, y, chainContent.getWidth() - 100, 16);
    parent->addAndMakeVisible (l);
    if (toggle != nullptr)
    {
        toggle->setBounds (chainContent.getWidth() - 78, y, 70, 16);
        toggle->setButtonText ("ON");
        parent->addAndMakeVisible (toggle);
    }
    return *l;
}

juce::Slider& MainComponent::addKnob (juce::Component* parent, const juce::String& name, double min, double max, double step,
                                       double value, const juce::String& suffix, int x, int y,
                                       std::function<float()> getter, std::function<void (float)> setter)
{
    auto slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
    slider->setRange (min, max, step);
    slider->setValue (value, juce::dontSendNotification);
    slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 68, 15);
    slider->setColour (juce::Slider::textBoxTextColourId, kDim);
    slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    slider->setTextValueSuffix (suffix);
    slider->setBounds (x, y + 13, 76, 47);
    slider->setDoubleClickReturnValue (true, value);
    parent->addAndMakeVisible (slider.get());

    auto label = std::make_unique<juce::Label>();
    label->setText (name, juce::dontSendNotification);
    label->setFont (vvui::font (10.0f));
    label->setColour (juce::Label::textColourId, kDim);
    label->setJustificationType (juce::Justification::centred);
    label->setBounds (x, y, 76, 13);
    parent->addAndMakeVisible (label.get());

    auto* raw = slider.get();
    slider->onValueChange = [this, raw, setter, getter]
    {
        juce::ignoreUnused (getter);
        setter ((float) raw->getValue());
        pushParamsToEngine();
    };

    ChainKnob k;
    k.slider = std::move (slider);
    k.label = std::move (label);
    chainKnobs.push_back (std::move (k));
    return *raw;
}

void MainComponent::buildChainPanel()
{
    chainViewport.setViewedComponent (&chainContent, false);
    chainViewport.setScrollBarsShown (true, false);
    addAndMakeVisible (chainViewport);

    chainContent.setSize (326, 100);
    int y = 4;
    int col = 0;
    auto newRow = [&] { col = 0; y += 62; };
    auto knob = [&] (const juce::String& name, double mn, double mx, double step, double val, const juce::String& suffix,
                     std::function<float()> getter, std::function<void (float)> setter)
    {
        addKnob (&chainContent, name, mn, mx, step, val, suffix, 4 + col * 79, y, std::move (getter), std::move (setter));
        if (++col >= 4) newRow();
    };
    auto section = [&] (const juce::String& title, SmallToggle** store, std::function<void (bool)> onToggle)
    {
        if (col != 0) newRow();
        auto t = std::make_unique<SmallToggle>();
        t->onClick = [this, tp = t.get(), cb = onToggle] { cb (tp->getToggleState()); pushParamsToEngine(); };
        auto* raw = t.get();
        groupToggles.push_back (std::move (t));
        addGroupTitle (&chainContent, title, 4, y, raw);
        if (store != nullptr) *store = raw;
        y += 18;
    };

    using P = vv::VocalChainParams;
    auto flag = [this] (bool P::* field) -> std::function<void (bool)> { return [this, field] (bool v) { params.*field = v; }; };
    auto setf = [this] (float P::* field) -> std::function<void (float)> { return [this, field] (float v) { params.*field = v; }; };
    auto getf = [this] (float P::* field) -> std::function<float()> { return [this, field] { return params.*field; }; };

    section ("INPUT", nullptr, [] (bool) {});
    knob ("Trim", -24, 24, 0.1, params.inputTrimDb, " dB", getf (&P::inputTrimDb), setf (&P::inputTrimDb));
    knob ("Gate thr", -80, 0, 0.5, params.gateThresholdDb, " dB", getf (&P::gateThresholdDb), setf (&P::gateThresholdDb));
    knob ("HPF", 20, 400, 1, params.hpfHz, " Hz", getf (&P::hpfHz), setf (&P::hpfHz));
    newRow();

    section (vv::utf8 ("EQ  (low shelf · 3 bells · high shelf)"), &eqOnToggle, flag (&P::eqOn));
    knob ("Low gain", -18, 18, 0.1, params.eqLowGainDb, " dB", getf (&P::eqLowGainDb), setf (&P::eqLowGainDb));
    knob ("Low freq", 30, 400, 1, params.eqLowFreq, " Hz", getf (&P::eqLowFreq), setf (&P::eqLowFreq));
    knob ("High gain", -18, 18, 0.1, params.eqHighGainDb, " dB", getf (&P::eqHighGainDb), setf (&P::eqHighGainDb));
    knob ("High freq", 4000, 18000, 10, params.eqHighFreq, " Hz", getf (&P::eqHighFreq), setf (&P::eqHighFreq));
    newRow();
    knob ("Mid 1 gain", -18, 18, 0.1, params.eqMid1GainDb, " dB", getf (&P::eqMid1GainDb), setf (&P::eqMid1GainDb));
    knob ("Mid 1 freq", 80, 1500, 1, params.eqMid1Freq, " Hz", getf (&P::eqMid1Freq), setf (&P::eqMid1Freq));
    knob ("Mid 1 Q", 0.3, 8, 0.01, params.eqMid1Q, "", getf (&P::eqMid1Q), setf (&P::eqMid1Q));
    knob ("Mid 2 gain", -18, 18, 0.1, params.eqMid2GainDb, " dB", getf (&P::eqMid2GainDb), setf (&P::eqMid2GainDb));
    newRow();
    knob ("Mid 2 freq", 400, 6000, 1, params.eqMid2Freq, " Hz", getf (&P::eqMid2Freq), setf (&P::eqMid2Freq));
    knob ("Mid 2 Q", 0.3, 8, 0.01, params.eqMid2Q, "", getf (&P::eqMid2Q), setf (&P::eqMid2Q));
    knob ("Mid 3 gain", -18, 18, 0.1, params.eqMid3GainDb, " dB", getf (&P::eqMid3GainDb), setf (&P::eqMid3GainDb));
    knob ("Mid 3 freq", 1500, 12000, 10, params.eqMid3Freq, " Hz", getf (&P::eqMid3Freq), setf (&P::eqMid3Freq));
    newRow();
    knob ("Mid 3 Q", 0.3, 8, 0.01, params.eqMid3Q, "", getf (&P::eqMid3Q), setf (&P::eqMid3Q));

    section ("DE-ESSER", &deEssOnToggle, flag (&P::deEssOn));
    knob ("Thresh", -60, 0, 0.5, params.deEssThresholdDb, " dB", getf (&P::deEssThresholdDb), setf (&P::deEssThresholdDb));
    knob ("Amount", 0, 1, 0.01, params.deEssAmount, "", getf (&P::deEssAmount), setf (&P::deEssAmount));
    knob ("Freq", 3000, 12000, 10, params.deEssFreq, " Hz", getf (&P::deEssFreq), setf (&P::deEssFreq));
    newRow();

    section ("COMPRESSOR", &compOnToggle, flag (&P::compOn));
    knob ("Thresh", -60, 0, 0.5, params.compThresholdDb, " dB", getf (&P::compThresholdDb), setf (&P::compThresholdDb));
    knob ("Ratio", 1, 20, 0.05, params.compRatio, ":1", getf (&P::compRatio), setf (&P::compRatio));
    knob ("Attack", 0.2, 200, 0.1, params.compAttackMs, " ms", getf (&P::compAttackMs), setf (&P::compAttackMs));
    knob ("Release", 10, 1000, 1, params.compReleaseMs, " ms", getf (&P::compReleaseMs), setf (&P::compReleaseMs));
    newRow();
    knob ("Makeup", -12, 24, 0.1, params.compMakeupDb, " dB", getf (&P::compMakeupDb), setf (&P::compMakeupDb));
    knob ("Knee", 0, 12, 0.5, params.compKneeDb, " dB", getf (&P::compKneeDb), setf (&P::compKneeDb));

    section ("SATURATOR", &satOnToggle, flag (&P::satOn));
    knob ("Drive", 0, 1, 0.01, params.satDrive, "", getf (&P::satDrive), setf (&P::satDrive));
    knob ("Mix", 0, 1, 0.01, params.satMix, "", getf (&P::satMix), setf (&P::satMix));
    newRow();

    section ("DELAY (tempo-synced to ms)", &delayOnToggle, flag (&P::delayOn));
    knob ("Time", 20, 1200, 1, params.delayTimeMs, " ms", getf (&P::delayTimeMs), setf (&P::delayTimeMs));
    knob ("Feedback", 0, 0.95, 0.01, params.delayFeedback, "", getf (&P::delayFeedback), setf (&P::delayFeedback));
    knob ("Mix", 0, 0.8, 0.01, params.delayMix, "", getf (&P::delayMix), setf (&P::delayMix));
    knob ("Tone", 800, 16000, 50, params.delayToneHz, " Hz", getf (&P::delayToneHz), setf (&P::delayToneHz));
    newRow();

    section ("REVERB", &reverbOnToggle, flag (&P::reverbOn));
    knob ("Size", 0, 1, 0.01, params.reverbSize, "", getf (&P::reverbSize), setf (&P::reverbSize));
    knob ("Damp", 0, 1, 0.01, params.reverbDamp, "", getf (&P::reverbDamp), setf (&P::reverbDamp));
    knob ("Mix", 0, 0.8, 0.01, params.reverbMix, "", getf (&P::reverbMix), setf (&P::reverbMix));
    knob ("Predelay", 0, 120, 1, params.reverbPredelayMs, " ms", getf (&P::reverbPredelayMs), setf (&P::reverbPredelayMs));
    newRow();

    section ("MASTER LIMITER", &limiterOnToggle, flag (&P::limiterOn));
    knob ("Ceiling", -12, 0, 0.1, params.limiterCeilingDb, " dB", getf (&P::limiterCeilingDb), setf (&P::limiterCeilingDb));
    newRow();

    compGRLabel.setFont (vvui::font (10.5f));
    compGRLabel.setColour (juce::Label::textColourId, kDim);
    compGRLabel.setBounds (6, y, 300, 16);
    compGRLabel.setText ("", juce::dontSendNotification);
    chainContent.addAndMakeVisible (compGRLabel);
    y += 20;

    chainContentHeight = y;
    chainContent.setSize (326, y);
    refreshChainUI();
}

void MainComponent::refreshChainUI()
{
    using P = vv::VocalChainParams;
    const P& p = params;
    const float values[] = {
        p.inputTrimDb, p.gateThresholdDb, p.hpfHz,
        p.eqLowGainDb, p.eqLowFreq, p.eqHighGainDb, p.eqHighFreq,
        p.eqMid1GainDb, p.eqMid1Freq, p.eqMid1Q, p.eqMid2GainDb,
        p.eqMid2Freq, p.eqMid2Q, p.eqMid3GainDb, p.eqMid3Freq,
        p.eqMid3Q,
        p.deEssThresholdDb, p.deEssAmount, p.deEssFreq,
        p.compThresholdDb, p.compRatio, p.compAttackMs, p.compReleaseMs,
        p.compMakeupDb, p.compKneeDb,
        p.satDrive, p.satMix,
        p.delayTimeMs, p.delayFeedback, p.delayMix, p.delayToneHz,
        p.reverbSize, p.reverbDamp, p.reverbMix, p.reverbPredelayMs,
        p.limiterCeilingDb
    };
    for (size_t i = 0; i < chainKnobs.size() && i < juce::numElementsInArray (values); ++i)
        chainKnobs[i].slider->setValue (values[i], juce::dontSendNotification);

    if (eqOnToggle) eqOnToggle->setToggleState (p.eqOn, juce::dontSendNotification);
    if (deEssOnToggle) deEssOnToggle->setToggleState (p.deEssOn, juce::dontSendNotification);
    if (compOnToggle) compOnToggle->setToggleState (p.compOn, juce::dontSendNotification);
    if (satOnToggle) satOnToggle->setToggleState (p.satOn, juce::dontSendNotification);
    if (delayOnToggle) delayOnToggle->setToggleState (p.delayOn, juce::dontSendNotification);
    if (reverbOnToggle) reverbOnToggle->setToggleState (p.reverbOn, juce::dontSendNotification);
    if (limiterOnToggle) limiterOnToggle->setToggleState (p.limiterOn, juce::dontSendNotification);
    if (gateOnToggle) gateOnToggle->setToggleState (p.gateOn, juce::dontSendNotification);
    if (hpfOnToggle) hpfOnToggle->setToggleState (p.hpfOn, juce::dontSendNotification);
}

void MainComponent::pushParamsToEngine()
{
    engine.setChainParams (params);
}

// ------------------------------------------------------------------------------------------- inserts
void MainComponent::buildInsertsPanel()
{
    insertViewport.setViewedComponent (&insertContent, false);
    insertViewport.setScrollBarsShown (true, false);
    addAndMakeVisible (insertViewport);

    insertContent.setSize (326, 6 * 34 + 92);
    auto* title = new juce::Label();
    title->setText ("INSERT RACK  (VST3 / AU on the vocal bus)", juce::dontSendNotification);
    title->setFont (vvui::font (11.0f, true));
    title->setColour (juce::Label::textColourId, kAccent);
    title->setBounds (4, 2, 320, 16);
    insertContent.addAndMakeVisible (title);

    for (int i = 0; i < PluginRack::kMaxSlots; ++i)
    {
        auto& row = insertRows[i];
        row.nameLabel.setText (juce::String (i + 1) + ".  (empty)", juce::dontSendNotification);
        row.nameLabel.setFont (vvui::font (12.0f));
        row.nameLabel.setColour (juce::Label::textColourId, kText);
        row.nameLabel.setBounds (6, 22 + i * 32, 150, 26);
        insertContent.addAndMakeVisible (row.nameLabel);

        row.bypassButton.setButtonText ("Pass");
        row.bypassButton.setClickingTogglesState (true);
        row.bypassButton.setBounds (158, 24 + i * 32, 42, 22);
        row.bypassButton.onClick = [this, i] { host.getRack().setBypass (i, insertRows[i].bypassButton.getToggleState()); };
        insertContent.addAndMakeVisible (row.bypassButton);

        row.editButton.setButtonText ("UI");
        row.editButton.setBounds (202, 24 + i * 32, 30, 22);
        row.editButton.onClick = [this, i] { host.getRack().showEditor (i); };
        insertContent.addAndMakeVisible (row.editButton);

        row.presetButton.setButtonText ("Pre");
        row.presetButton.setBounds (234, 24 + i * 32, 32, 22);
        row.presetButton.onClick = [this, i] { loadPresetIntoSlot (i); };
        insertContent.addAndMakeVisible (row.presetButton);

        row.removeButton.setButtonText (vv::utf8 ("×"));
        row.removeButton.setBounds (268, 24 + i * 32, 26, 22);
        row.removeButton.onClick = [this, i] { host.getRack().removeSlot (i); };
        insertContent.addAndMakeVisible (row.removeButton);
    }

    addPluginButton.setButtonText ("+ Add plugin");
    addPluginButton.onClick = [this] { showAddPluginMenu (-1); };
    addPluginButton.setBounds (4, 22 + 6 * 32, 140, 24);
    insertContent.addAndMakeVisible (addPluginButton);

    addPluginFileButton.setButtonText (vv::utf8 ("Add .vst3/.component…"));
    addPluginFileButton.onClick = [this] { loadPluginFileIntoApp(); };
    addPluginFileButton.setBounds (148, 22 + 6 * 32, 170, 24);
    insertContent.addAndMakeVisible (addPluginFileButton);

    openFstButton.setButtonText (vv::utf8 ("Open .fst preset…"));
    openFstButton.onClick = [this] { importFst (true); };
    openFstButton.setBounds (4, 22 + 6 * 32 + 28, 160, 24);
    insertContent.addAndMakeVisible (openFstButton);

    refreshInsertsUI();
}

void MainComponent::refreshInsertsUI()
{
    for (int i = 0; i < PluginRack::kMaxSlots; ++i)
    {
        auto& row = insertRows[i];
        const bool filled = host.getRack().isSlotFilled (i);
        if (filled)
            row.nameLabel.setText (juce::String (i + 1) + ".  " + host.getRack().getSlotName (i) + "  [" + host.getRack().getSlotFormat (i) + "]", juce::dontSendNotification);
        else
            row.nameLabel.setText (juce::String (i + 1) + ".  (empty)", juce::dontSendNotification);
        row.nameLabel.setColour (juce::Label::textColourId, filled ? kText : kDim);
        row.bypassButton.setEnabled (filled);
        row.bypassButton.setToggleState (filled && host.getRack().isBypassed (i), juce::dontSendNotification);
        row.editButton.setEnabled (filled);
        row.presetButton.setEnabled (filled);
        row.removeButton.setEnabled (filled);
    }
}

void MainComponent::showAddPluginMenu (int targetSlot)
{
    cachedDescriptions = host.getDescriptions();
    juce::PopupMenu menu;
    if (cachedDescriptions.isEmpty())
    {
        menu.addItem (-1, vv::utf8 ("No plugins found — open Plugins… to scan"), false, false);
    }
    else
    {
        menu.addSectionHeader ("Choose a plugin" + (targetSlot >= 0 ? " for slot " + juce::String (targetSlot + 1) : " (next free insert slot)"));
        int id = 0;
        for (const auto& d : cachedDescriptions)
            menu.addItem (++id, d.name + vv::utf8 ("   ·  ") + d.manufacturerName + "  [" + d.pluginFormatName + "]");
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addPluginButton), [this, targetSlot] (int result)
    {
        if (result > 0 && result <= cachedDescriptions.size())
        {
            const auto d = cachedDescriptions[result - 1];
            const int slot = host.getRack().addPlugin (d, targetSlot);
            if (slot >= 0)
            {
                setStatus ("Loaded " + d.name + " into insert slot " + juce::String (slot + 1));
                refreshInsertsUI();
            }
        }
    });
}

void MainComponent::loadPresetIntoSlot (int slot)
{
    auto chooser = std::make_shared<juce::FileChooser> ("Load plugin preset (.vstpreset, .fxp, or .fst chain)", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.vstpreset;*.fxp;*.fst");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chooser, slot] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (f == juce::File()) return;
        if (f.getFileExtension().equalsIgnoreCase (".fst")) { importFst (true); return; }
        juce::String report;
        if (host.getRack().loadPresetFile (slot, f, report)) setStatus ("Slot " + juce::String (slot + 1) + ": " + report);
        else { setStatus ("Preset failed: " + report); juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Preset not loaded", report); }
    });
}

void MainComponent::loadPluginFileIntoApp()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Add a VST3 / AU plugin", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.vst3;*.component");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                          [this, chooser] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (f == juce::File()) return;
        juce::String msg;
        if (host.installPluginFile (f, msg)) { setStatus (msg); refreshInsertsUI(); }
        else { setStatus (msg); juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Plugin not added", msg); }
    });
}

void MainComponent::openPluginManager()
{
    if (pluginManager == nullptr)
        pluginManager = std::make_unique<PluginManagerWindow> (host, [this] (const juce::PluginDescription& d)
        {
            const int slot = host.getRack().addPlugin (d, -1);
            if (slot >= 0) setStatus ("Loaded " + d.name + " into insert slot " + juce::String (slot + 1));
            refreshInsertsUI();
        });
    pluginManager->setVisible (true);
    pluginManager->toFront (true);
}

// ------------------------------------------------------------------------------------------- actions
void MainComponent::importBeat()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Choose a beat (WAV, AIFF, MP3, FLAC, M4A)", juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.aiff;*.aif;*.mp3;*.flac;*.m4a;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chooser] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (f == juce::File()) return;
        importBeatFile (f);
    });
}

void MainComponent::importBeatFile (const juce::File& f)
{
    if (engine.loadBeat (f))
    {
        const double len = engine.getBeatLengthSeconds();
        engine.setLoop (true, 0.0, len);
        loopButton.setToggleState (true, juce::dontSendNotification);
        waveform.setZoom (juce::jmax (4.0, len * 1.05));
        engine.setPositionSeconds (0.0);
        waveform.repaint();
        setStatus ("Beat loaded: " + f.getFileName() + " (" + juce::String (len, 1) + " s @ " + juce::String (engine.getTempo(), 0) + " BPM)");
    }
    else setStatus ("Could not load " + f.getFileName());
}

void MainComponent::importFst (bool replaceChain)
{
    auto chooser = std::make_shared<juce::FileChooser> ("Open an FL Studio .fst preset", juce::File::getSpecialLocation (juce::File::userDesktopDirectory), "*.fst");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chooser, replaceChain] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (f == juce::File()) return;
        const auto text = importFstFile (f, replaceChain);
        if (text.isEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "FST", "Could not read " + f.getFileName());
        else
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "FST preset imported", text);
    });
}


juce::String MainComponent::importFstFile (const juce::File& fstFile, bool replaceChain)
{
    auto preset = vv::fst::loadFile (fstFile.getFullPathName().toStdString());
    if (! preset.valid)
        return {};
    auto result = FstTranslator::apply (preset, params);
    if (replaceChain)
    {
        params = result.chain;
        engine.setChainParams (params);
        refreshChainUI();
    }
    FstTranslator::runRequests (result, host, host.getRack());
    refreshInsertsUI();

    juce::String text;
    text << "FST: " << fstFile.getFileName() << "\n";
    text << "FL version " << juce::String (preset.flVersion) << vv::utf8 (" · ") << (int) preset.slots.size() << " effect slots";
    if (! preset.chainName.empty())
        text << vv::utf8 (" · chain \"") << juce::String (preset.chainName) << "\"";
    text << "\n\n";
    for (const auto& line : result.report)
        text << vv::utf8 ("• ") << line << "\n";
    text << "\n" << result.mappedToBuiltins << " mapped, " << result.skipped << " skipped.";
    setStatus ("FST " + fstFile.getFileName() + ": " + juce::String (result.mappedToBuiltins) + " mapped, " + juce::String (result.skipped) + " skipped");
    return text;
}

void MainComponent::exportMix()
{
    double endTime = juce::jmax (engine.getBeatLengthSeconds(), engine.getNumTakes() > 0 ? engine.getTakeLengthSeconds (engine.getSelectedTake()) : 0.0);
    if (endTime <= 0.5) endTime = 30.0;
    auto chooser = std::make_shared<juce::FileChooser> ("Export mix (WAV 24-bit)", juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("VoltVox Mix.wav"), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, chooser, endTime] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == juce::File()) return;
        if (! f.hasFileExtension ("wav")) f = f.withFileExtension ("wav");
        setStatus ("Rendering " + juce::String (endTime, 1) + " s...");
        if (engine.exportMix (f, 0.0, endTime, true)) setStatus ("Exported " + f.getFullPathName());
        else setStatus ("Export failed");
    });
}

void MainComponent::exportVocalPrint()
{
    if (engine.getSelectedTake() < 0) { setStatus ("No vocal take to print"); return; }
    auto chooser = std::make_shared<juce::FileChooser> ("Export vocal print (WAV 24-bit)", juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("VoltVox Vocal Print.wav"), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, chooser] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == juce::File()) return;
        if (! f.hasFileExtension ("wav")) f = f.withFileExtension ("wav");
        if (engine.exportVocalPrint (f)) setStatus ("Vocal print exported: " + f.getFullPathName());
        else setStatus ("Vocal print export failed");
    });
}

void MainComponent::doAutoChop()
{
    const int which = chopTarget == 1 ? 1 : 0;      // vocal default; beat when target is beat-only
    const int sel = engine.getSelectedTake();
    const juce::AudioBuffer<float>* buf = nullptr;
    double rate = engine.getSampleRate();
    if (which == 0)
    {
        if (sel < 0) { setStatus ("Auto chop: record or load a vocal take first"); return; }
        buf = &engine.getTake (sel);
    }
    else
    {
        if (! engine.hasBeat()) { setStatus ("Auto chop: no beat loaded"); return; }
        buf = &engine.getBeat();
    }
    if (buf == nullptr || buf->getNumSamples() < 2048) { setStatus ("Auto chop: buffer too short"); return; }

    const float sens = (float) autoSensitivity.getValue();
    std::vector<const float*> chans;
    for (int c = 0; c < buf->getNumChannels(); ++c)
        chans.push_back (buf->getReadPointer (c));
    const auto res = vv::detectOnsets (chans.data(), buf->getNumChannels(), buf->getNumSamples(), rate, sens, 45);
    engine.setSlices (which, res.onsets);

    const int style = juce::jmax (0, autoStyleCombo.getSelectedItemIndex());
    auto pat = vv::buildAutoChopPattern (res.onsets, buf->getNumSamples(), rate, engine.getTempo(), style);
    pat.enabled = true;
    stepGrid.pattern = pat;
    stepGrid.hotStep = -1;
    chopEnable.setToggleState (true, juce::dontSendNotification);
    engine.setChopPattern (stepGrid.pattern, chopTarget);
    stepGrid.repaint();
    waveform.repaint();
    setStatus ("Auto chop: " + juce::String ((int) res.onsets.size()) + " transients found -> '" + vv::autoChopStyleName (style) + "' pattern armed on " + (which == 0 ? "vocal" : "beat"));
}

bool MainComponent::handleDroppedFiles (const juce::StringArray& files)
{
    for (const auto& path : files)
    {
        const juce::File f (path);
        const auto ext = f.getFileExtension().toLowerCase();
        if (ext == ".fst") { auto preset = vv::fst::loadFile (f.getFullPathName().toStdString()); if (preset.valid) { auto r = FstTranslator::apply (preset, params); params = r.chain; engine.setChainParams (params); refreshChainUI(); FstTranslator::runRequests (r, host, host.getRack()); refreshInsertsUI(); setStatus ("FST " + f.getFileName() + ": " + juce::String (r.mappedToBuiltins) + " mapped, " + juce::String (r.skipped) + " skipped"); } else setStatus ("FST parse failed"); }
        else if (ext == ".vst3" || ext == ".component") { juce::String msg; host.installPluginFile (f, msg); setStatus (msg); refreshInsertsUI(); }
        else if (ext == ".fxp" || ext == ".vstpreset") { for (int i = 0; i < PluginRack::kMaxSlots; ++i) if (host.getRack().isSlotFilled (i)) { juce::String rep; host.getRack().loadPresetFile (i, f, rep); setStatus ("Slot " + juce::String (i + 1) + ": " + rep); break; } }
        else if (ext == ".wav" || ext == ".aiff" || ext == ".aif" || ext == ".mp3" || ext == ".flac" || ext == ".m4a" || ext == ".ogg")
        {
            // vocal takes when we already have a beat, otherwise assume it's the beat
            if (engine.hasBeat() && (f.getFileName().containsIgnoreCase ("voc") || f.getFileName().containsIgnoreCase ("take") || engine.getNumTakes() > 0))
            {
                if (engine.addTakeFromFile (f)) { refreshTakesList(); waveform.repaint(); setStatus ("Vocal take loaded: " + f.getFileName()); }
            }
            else importBeatFile (f);
        }
        else { auto preset = vv::fst::loadFile (f.getFullPathName().toStdString()); if (preset.valid) { auto r = FstTranslator::apply (preset, params); params = r.chain; engine.setChainParams (params); refreshChainUI(); FstTranslator::runRequests (r, host, host.getRack()); refreshInsertsUI(); } else setStatus ("Unsupported file: " + f.getFileName()); }
    }
    return true;
}

bool MainComponent::isInterestedInFileDrag (const juce::StringArray&) { return true; }

void MainComponent::filesDropped (const juce::StringArray& files, int, int) { handleDroppedFiles (files); }


// ------------------------------------------------------------------------------------------- session save / load
namespace
{
juce::var paramsToVar (const vv::VocalChainParams& p)
{
    auto* o = new juce::DynamicObject();
    #define VV_SAVE(x) o->setProperty (#x, p.x)
    VV_SAVE (gateOn); VV_SAVE (gateThresholdDb); VV_SAVE (hpfOn); VV_SAVE (hpfHz);
    VV_SAVE (eqOn); VV_SAVE (eqLowGainDb); VV_SAVE (eqLowFreq); VV_SAVE (eqMid1GainDb); VV_SAVE (eqMid1Freq); VV_SAVE (eqMid1Q);
    VV_SAVE (eqMid2GainDb); VV_SAVE (eqMid2Freq); VV_SAVE (eqMid2Q); VV_SAVE (eqMid3GainDb); VV_SAVE (eqMid3Freq); VV_SAVE (eqMid3Q);
    VV_SAVE (eqHighGainDb); VV_SAVE (eqHighFreq);
    VV_SAVE (deEssOn); VV_SAVE (deEssFreq); VV_SAVE (deEssThresholdDb); VV_SAVE (deEssAmount);
    VV_SAVE (compOn); VV_SAVE (compThresholdDb); VV_SAVE (compRatio); VV_SAVE (compAttackMs); VV_SAVE (compReleaseMs); VV_SAVE (compMakeupDb); VV_SAVE (compKneeDb);
    VV_SAVE (satOn); VV_SAVE (satDrive); VV_SAVE (satMix);
    VV_SAVE (delayOn); VV_SAVE (delayTimeMs); VV_SAVE (delayFeedback); VV_SAVE (delayMix); VV_SAVE (delayToneHz); VV_SAVE (delayPingPong);
    VV_SAVE (reverbOn); VV_SAVE (reverbSize); VV_SAVE (reverbDamp); VV_SAVE (reverbMix); VV_SAVE (reverbPredelayMs);
    VV_SAVE (limiterOn); VV_SAVE (limiterCeilingDb); VV_SAVE (inputTrimDb);
    #undef VV_SAVE
    return juce::var (o);
}

vv::VocalChainParams paramsFromVar (const juce::var& v, const vv::VocalChainParams& defaults)
{
    vv::VocalChainParams p = defaults;
    auto* o = v.getDynamicObject();
    if (o == nullptr) return p;
    #define VV_LOAD(x) if (o->hasProperty (#x)) p.x = (decltype (p.x)) o->getProperty (#x)
    VV_LOAD (gateOn); VV_LOAD (gateThresholdDb); VV_LOAD (hpfOn); VV_LOAD (hpfHz);
    VV_LOAD (eqOn); VV_LOAD (eqLowGainDb); VV_LOAD (eqLowFreq); VV_LOAD (eqMid1GainDb); VV_LOAD (eqMid1Freq); VV_LOAD (eqMid1Q);
    VV_LOAD (eqMid2GainDb); VV_LOAD (eqMid2Freq); VV_LOAD (eqMid2Q); VV_LOAD (eqMid3GainDb); VV_LOAD (eqMid3Freq); VV_LOAD (eqMid3Q);
    VV_LOAD (eqHighGainDb); VV_LOAD (eqHighFreq);
    VV_LOAD (deEssOn); VV_LOAD (deEssFreq); VV_LOAD (deEssThresholdDb); VV_LOAD (deEssAmount);
    VV_LOAD (compOn); VV_LOAD (compThresholdDb); VV_LOAD (compRatio); VV_LOAD (compAttackMs); VV_LOAD (compReleaseMs); VV_LOAD (compMakeupDb); VV_LOAD (compKneeDb);
    VV_LOAD (satOn); VV_LOAD (satDrive); VV_LOAD (satMix);
    VV_LOAD (delayOn); VV_LOAD (delayTimeMs); VV_LOAD (delayFeedback); VV_LOAD (delayMix); VV_LOAD (delayToneHz); VV_LOAD (delayPingPong);
    VV_LOAD (reverbOn); VV_LOAD (reverbSize); VV_LOAD (reverbDamp); VV_LOAD (reverbMix); VV_LOAD (reverbPredelayMs);
    VV_LOAD (limiterOn); VV_LOAD (limiterCeilingDb); VV_LOAD (inputTrimDb);
    #undef VV_LOAD
    return p;
}
}

void MainComponent::saveSession()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Save VoltVox session", juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("VoltVox Session.vvox"), "*.vvox");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, chooser] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == juce::File()) return;
        if (! f.hasFileExtension ("vvox")) f = f.withFileExtension ("vvox");
        if (saveSessionFile (f)) setStatus ("Session saved: " + f.getFullPathName());
        else setStatus ("Could not save session");
    });
}

void MainComponent::openSession()
{
    auto chooser = std::make_shared<juce::FileChooser> ("Open VoltVox session", juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.vvox");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, chooser] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (f == juce::File()) return;
        if (loadSessionFile (f)) setStatus ("Session loaded: " + f.getFileName());
        else setStatus ("Could not open session " + f.getFileName());
    });
}

bool MainComponent::saveSessionFile (const juce::File& f)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "voltvox-session-1");
    root->setProperty ("tempo", engine.getTempo());
    root->setProperty ("loopEnabled", engine.isLooping());
    root->setProperty ("loopStart", engine.getLoopStart());
    root->setProperty ("loopEnd", engine.getLoopEnd());
    root->setProperty ("position", engine.getPositionSeconds());
    root->setProperty ("beatFile", engine.getBeatFile());
    root->setProperty ("chopTarget", chopTarget);
    root->setProperty ("chopEnabled", stepGrid.pattern.enabled);
    root->setProperty ("stepsPerBeat", stepGrid.pattern.stepsPerBeat);
    root->setProperty ("stutterBeats", stepGrid.pattern.stutterBeats);
    root->setProperty ("pitchSemitones", stepGrid.pattern.pitchSemitones);
    root->setProperty ("gateDuty", stepGrid.pattern.gateDuty);
    root->setProperty ("params", paramsToVar (params));

    juce::Array<juce::var> steps, voxSlices, beatSlices, takeFiles, takes;
    for (int i = 0; i < vv::ChopPattern::kSteps; ++i) steps.add ((int) stepGrid.pattern.steps[i]);
    for (int s : engine.getSlices (0)) voxSlices.add (s);
    for (int s : engine.getSlices (1)) beatSlices.add (s);
    for (int i = 0; i < engine.getNumTakes(); ++i) takes.add (engine.getTakeName (i));
    for (const auto& t : engine.getTakeFiles()) takeFiles.add (t);
    root->setProperty ("steps", steps);
    root->setProperty ("slicesVox", voxSlices);
    root->setProperty ("slicesBeat", beatSlices);
    root->setProperty ("takes", takes);
    root->setProperty ("takeFiles", takeFiles);

    juce::Array<juce::var> inserts;
    for (int i = 0; i < PluginRack::kMaxSlots; ++i)
    {
        if (! host.getRack().isSlotFilled (i)) continue;
        auto* o = new juce::DynamicObject();
        o->setProperty ("slot", i);
        o->setProperty ("name", host.getRack().getSlotName (i));
        o->setProperty ("format", host.getRack().getSlotFormat (i));
        o->setProperty ("bypass", host.getRack().isBypassed (i));
        juce::MemoryBlock state;
        if (host.getRack().saveState (i, state) && state.getSize() > 0)
            o->setProperty ("state", state.toBase64Encoding());
        inserts.add (juce::var (o));
    }
    root->setProperty ("inserts", inserts);

    const auto json = juce::JSON::toString (juce::var (root), false);
    return f.replaceWithText (json);
}

bool MainComponent::loadSessionFile (const juce::File& f)
{
    juce::var root;
    if (juce::JSON::parse (f.loadFileAsString(), root).failed())
        return false;
    auto* o = root.getDynamicObject();
    if (o == nullptr || o->getProperty ("format").toString() != "voltvox-session-1")
        return false;

    engine.stop();
    host.getRack().reset();
    engine.clearTakes();
    engine.clearBeat();

    engine.setTempo ((double) o->getProperty ("tempo"));
    engine.setLoop ((bool) o->getProperty ("loopEnabled"), (double) o->getProperty ("loopStart"), (double) o->getProperty ("loopEnd"));
    loopButton.setToggleState (engine.isLooping(), juce::dontSendNotification);
    tempoSlider.setValue (engine.getTempo(), juce::dontSendNotification);

    const juce::String beatFile = o->getProperty ("beatFile").toString();
    if (beatFile.isNotEmpty() && juce::File (beatFile).exists())
        engine.loadBeat (juce::File (beatFile));

    const auto takeFiles = o->getProperty ("takeFiles");
    if (auto* arr = takeFiles.getArray())
        for (const auto& tv : *arr)
            if (juce::File (tv.toString()).exists())
                engine.addTakeFromFile (juce::File (tv.toString()));
    refreshTakesList();

    params = paramsFromVar (o->getProperty ("params"), vv::VocalChainParams());
    engine.setChainParams (params);
    refreshChainUI();

    chopTarget = (int) o->getProperty ("chopTarget");
    chopTargetCombo.setSelectedId (chopTarget == 0 ? 1 : (chopTarget == 1 ? 2 : 3), juce::dontSendNotification);
    stepGrid.pattern = vv::ChopPattern();
    stepGrid.pattern.enabled = (bool) o->getProperty ("chopEnabled");
    stepGrid.pattern.stepsPerBeat = juce::jmax (1, (int) o->getProperty ("stepsPerBeat"));
    stepGrid.pattern.stutterBeats = (float) (double) o->getProperty ("stutterBeats");
    stepGrid.pattern.pitchSemitones = (float) (double) o->getProperty ("pitchSemitones");
    stepGrid.pattern.gateDuty = (float) (double) o->getProperty ("gateDuty");
    if (auto* arr = o->getProperty ("steps").getArray())
        for (int i = 0; i < juce::jmin (vv::ChopPattern::kSteps, arr->size()); ++i)
            stepGrid.pattern.steps[i] = (vv::StepOp) juce::jlimit (0, (int) vv::StepOp::NUM_OPS - 1, (int) arr->getReference (i));
    std::vector<int> vox, beat;
    if (auto* arr = o->getProperty ("slicesVox").getArray()) for (const auto& v : *arr) vox.push_back ((int) v);
    if (auto* arr = o->getProperty ("slicesBeat").getArray()) for (const auto& v : *arr) beat.push_back ((int) v);
    engine.setSlices (0, vox);
    engine.setSlices (1, beat);
    engine.setChopPattern (stepGrid.pattern, chopTarget);
    chopEnable.setToggleState (stepGrid.pattern.enabled, juce::dontSendNotification);
    chopDivisionCombo.setSelectedId (stepGrid.pattern.stepsPerBeat, juce::dontSendNotification);
    stepGrid.repaint();
    waveform.repaint();

    if (auto* arr = o->getProperty ("inserts").getArray())
    {
        for (const auto& iv : *arr)
        {
            auto* io = iv.getDynamicObject();
            if (io == nullptr) continue;
            const juce::String name = io->getProperty ("name").toString();
            const juce::String fmt = io->getProperty ("format").toString();
            juce::PluginDescription found;
            bool ok = false;
            for (const auto& d : host.getDescriptions())
                if (d.name == name && d.pluginFormatName == fmt) { found = d; ok = true; break; }
            if (! ok)
                for (const auto& d : host.getDescriptions())
                    if (d.name == name) { found = d; ok = true; break; }
            if (! ok) continue;
            const int slot = host.getRack().addPlugin (found, (int) io->getProperty ("slot"));
            if (slot >= 0)
            {
                const juce::String stateB64 = io->getProperty ("state").toString();
                if (stateB64.isNotEmpty())
                {
                    juce::MemoryBlock state;
                    if (state.fromBase64Encoding (stateB64))
                        host.getRack().loadState (slot, state.getData(), state.getSize());
                }
                host.getRack().setBypass (slot, (bool) io->getProperty ("bypass"));
            }
        }
    }
    refreshInsertsUI();

    engine.setPositionSeconds ((double) o->getProperty ("position"));
    if (engine.hasBeat())
        waveform.setZoom (juce::jmax (4.0, engine.getBeatLengthSeconds() * 1.05));
    return true;
}


// ------------------------------------------------------------------------------------------- demo session
void MainComponent::loadDemoSession (const juce::File& beatFile, const juce::File& vocalFile)
{
    engine.setTempo (120.0);
    tempoSlider.setValue (120.0, juce::dontSendNotification);
    if (engine.loadBeat (beatFile))
    {
        const double len = engine.getBeatLengthSeconds();
        engine.setLoop (true, 0.0, len);
        loopButton.setToggleState (true, juce::dontSendNotification);
        waveform.setZoom (juce::jmax (4.0, len * 1.05));
    }
    if (engine.addTakeFromFile (vocalFile))
    {
        engine.renameTake (engine.getSelectedTake(), "Lead vocal");
        refreshTakesList();
        takesList.selectRow (engine.getSelectedTake());
    }

    using P = vv::VocalChainParams;
    P p;
    p.gateThresholdDb = -52.0f; p.hpfHz = 105.0f;
    p.eqLowGainDb = -2.0f; p.eqLowFreq = 120.0f;
    p.eqMid1GainDb = -3.0f; p.eqMid1Freq = 320.0f; p.eqMid1Q = 1.2f;
    p.eqMid2GainDb = 1.5f; p.eqMid2Freq = 1700.0f; p.eqMid2Q = 1.4f;
    p.eqMid3GainDb = 3.5f; p.eqMid3Freq = 6200.0f; p.eqMid3Q = 0.9f;
    p.eqHighGainDb = 2.5f; p.eqHighFreq = 10500.0f;
    p.deEssThresholdDb = -26.0f; p.deEssAmount = 0.55f;
    p.compThresholdDb = -22.0f; p.compRatio = 3.5f; p.compAttackMs = 8.0f; p.compReleaseMs = 95.0f; p.compMakeupDb = 3.0f; p.compKneeDb = 6.0f;
    p.satOn = true; p.satDrive = 0.22f; p.satMix = 0.8f;
    p.delayOn = true; p.delayTimeMs = 260.0f; p.delayFeedback = 0.28f; p.delayMix = 0.17f; p.delayToneHz = 5200.0f;
    p.reverbOn = true; p.reverbSize = 0.58f; p.reverbDamp = 0.45f; p.reverbMix = 0.16f; p.reverbPredelayMs = 24.0f;
    p.limiterOn = true; p.limiterCeilingDb = -0.5f;
    params = p;
    engine.setChainParams (params);
    refreshChainUI();

    // auto-chop from the real transients of both lanes
    chopTarget = 2;
    chopTargetCombo.setSelectedId (3, juce::dontSendNotification);
    const auto sel = engine.getSelectedTake();
    if (sel >= 0)
    {
        const auto& take = engine.getTake (sel);
        std::vector<const float*> chans { take.getReadPointer (0) };
        const auto res = vv::detectOnsets (chans.data(), 1, take.getNumSamples(), engine.getSampleRate(), 0.5f, 45);
        engine.setSlices (0, res.onsets);
        if (! res.onsets.empty())
        {
            auto pat = vv::buildAutoChopPattern (res.onsets, take.getNumSamples(), engine.getSampleRate(), 120.0, 1);
            pat.enabled = true;
            stepGrid.pattern = pat;
            engine.setChopPattern (stepGrid.pattern, chopTarget);
            chopEnable.setToggleState (true, juce::dontSendNotification);
            chopDivisionCombo.setSelectedId (pat.stepsPerBeat, juce::dontSendNotification);
            stepGrid.repaint();
        }
    }
    if (engine.hasBeat())
    {
        const auto& beat = engine.getBeat();
        std::vector<const float*> chans { beat.getReadPointer (0), beat.getReadPointer (1) };
        engine.setSlices (1, vv::detectOnsets (chans.data(), 2, beat.getNumSamples(), engine.getSampleRate(), 0.55f, 60).onsets);
    }

    // insert rack: autotune + EQ when available
    host.getRack().reset();
    juce::PluginDescription desc;
    if (host.findMatching ("Auto-Tune Artist", desc)) host.getRack().addPlugin (desc, 0);
    if (host.findMatching ("FabFilter Pro-Q 4", desc)) host.getRack().addPlugin (desc, 1);
    refreshInsertsUI();

    chopPresetCombo.setText (vv::utf8 ("Auto chop · Gate Chops"), juce::dontSendNotification);
    engine.setPositionSeconds (3.62);
    waveform.repaint();
    stepGrid.hotStep = 11;
    stepGrid.repaint();
    setStatus (vv::utf8 ("Demo session · 120 BPM · auto chop armed on vocal + beat"));
}

// ------------------------------------------------------------------------------------------- helpers
void MainComponent::refreshTakesList()
{
    if (takesModel != nullptr)
    {
        takesList.updateContent();
        takesList.repaint();
    }
}

void MainComponent::setStatus (const juce::String& s)
{
    statusLabel.setText (s, juce::dontSendNotification);
}

// ------------------------------------------------------------------------------------------- layout
void MainComponent::resized()
{
    auto r = getLocalBounds();
    auto statusBar = r.removeFromBottom (22);
    statusLabel.setBounds (statusBar.reduced (8, 2));

    auto top = r.removeFromTop (64);
    auto topRight = top.removeFromRight (juce::jmin (330, getWidth() / 3));
    auto topLeft = top.reduced (8, 6);

    // transport row
    auto transportRow = topLeft.removeFromTop (juce::jmin (52, topLeft.getHeight() / 2));
    playButton.setBounds (transportRow.removeFromLeft (54)); transportRow.removeFromLeft (4);
    stopButton.setBounds (transportRow.removeFromLeft (54)); transportRow.removeFromLeft (4);
    recButton.setBounds (transportRow.removeFromLeft (54)); transportRow.removeFromLeft (4);
    loopButton.setBounds (transportRow.removeFromLeft (54)); transportRow.removeFromLeft (4);
    metronomeButton.setBounds (transportRow.removeFromLeft (54)); transportRow.removeFromLeft (10);
    tempoSlider.setBounds (transportRow.removeFromLeft (96)); transportRow.removeFromLeft (12);
    positionLabel.setBounds (transportRow.removeFromLeft (120));

    // file / tool buttons row
    auto toolRow = topLeft.withTrimmedTop (4);
    importBeatButton.setBounds (toolRow.removeFromLeft (56)); toolRow.removeFromLeft (4);
    importFstButton.setBounds (toolRow.removeFromLeft (50)); toolRow.removeFromLeft (4);
    exportButton.setBounds (toolRow.removeFromLeft (62)); toolRow.removeFromLeft (4);
    pluginsButton.setBounds (toolRow.removeFromLeft (60)); toolRow.removeFromLeft (4);
    devicesButton.setBounds (toolRow.removeFromLeft (60)); toolRow.removeFromLeft (4);
    saveButton.setBounds (toolRow.removeFromLeft (42)); toolRow.removeFromLeft (4);
    openButton.setBounds (toolRow.removeFromLeft (42));

    // right side of top bar: device status + CPU/latency
    auto topRightInner = topRight.reduced (8, 8);
    deviceLabel.setBounds (topRightInner.removeFromTop (topRightInner.getHeight() / 2));
    cpuLabel.setBounds (topRightInner.withTrimmedTop (2));

    auto left = r.removeFromLeft (214);
    auto right = r.removeFromRight (344);
    auto centre = r;

    // ---- left column
    auto leftInner = left.reduced (8, 8);
    inputSectionLabel.setBounds (leftInner.removeFromTop (18));
    deviceCombo.setBounds (leftInner.removeFromTop (26)); leftInner.removeFromTop (4);
    inputChannelCombo.setBounds (leftInner.removeFromTop (26)); leftInner.removeFromTop (4);
    auto rateRow = leftInner.removeFromTop (26);
    sampleRateCombo.setBounds (rateRow.removeFromLeft (100)); rateRow.removeFromLeft (4);
    bufferSizeCombo.setBounds (rateRow); leftInner.removeFromTop (4);
    monitorToggle.setBounds (leftInner.removeFromTop (22)); leftInner.removeFromTop (6);
    auto meterRow = leftInner.removeFromTop (16);
    inputMeter.setBounds (meterRow.removeFromLeft (98)); meterRow.removeFromLeft (4);
    outputMeter.setBounds (meterRow); leftInner.removeFromTop (6);
    deviceInfoLabel.setBounds (leftInner.removeFromTop (40));
    leftInner.removeFromTop (6);

    // takes
    takesTitleLabel.setBounds (leftInner.removeFromTop (18));
    leftInner.removeFromTop (2);
    auto takesButtons = leftInner.removeFromBottom (56);
    deleteTakeButton.setBounds (takesButtons.removeFromTop (26)); takesButtons.removeFromTop (4);
    addTakeFromFileButton.setBounds (takesButtons);
    takesList.setBounds (leftInner);

    // ---- centre: waveform + chop panel
    auto waveArea = centre.removeFromTop (228);
    auto zoomRow = waveArea.removeFromBottom (24).reduced (6, 1);
    zoomInButton.setBounds (zoomRow.removeFromLeft (28)); zoomRow.removeFromLeft (4);
    zoomOutButton.setBounds (zoomRow.removeFromLeft (28)); zoomRow.removeFromLeft (4);
    followButton.setBounds (zoomRow.removeFromLeft (48)); zoomRow.removeFromLeft (8);
    waveform.setBounds (waveArea);

    centre.reduce (8, 6);
    auto chop = centre;
    auto chopTop = chop.removeFromTop (26);
    chopEnable.setBounds (chopTop.removeFromLeft (180)); chopTop.removeFromLeft (8);
    chopTargetCombo.setBounds (chopTop.removeFromLeft (110)); chopTop.removeFromLeft (6);
    chopDivisionCombo.setBounds (chopTop.removeFromLeft (100)); chopTop.removeFromLeft (6);
    chopLenCombo.setBounds (chopTop.removeFromLeft (170)); chopTop.removeFromLeft (6);
    chopPresetCombo.setBounds (chopTop.removeFromLeft (juce::jmax (120, chopTop.getWidth())));
    chop.removeFromTop (6);
    auto gridArea = chop.removeFromTop (juce::jmin (64, chop.getHeight() / 3));
    stepGrid.setBounds (gridArea);
    chop.removeFromTop (10);
    auto autoRow = chop.removeFromTop (28);
    autoChopButton.setBounds (autoRow.removeFromLeft (110)); autoRow.removeFromLeft (6);
    autoStyleCombo.setBounds (autoRow.removeFromLeft (160)); autoRow.removeFromLeft (10);
    autoSensLabel.setBounds (autoRow.removeFromLeft (62));
    autoSensitivity.setBounds (autoRow.removeFromLeft (juce::jmin (180, autoRow.getWidth())));

    // ---- right column
    auto rightInner = right.reduced (8, 8);
    const int insertHeight = 6 * 32 + 106;
    insertViewport.setBounds (rightInner.removeFromBottom (insertHeight));
    rightInner.removeFromBottom (8);
    chainViewport.setBounds (rightInner);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    // top bar background
    g.setColour (kPanel);
    g.fillRect (0, 0, getWidth(), 64);
    g.setColour (juce::Colour (0xff2a2f38));
    g.drawHorizontalLine (63, 0.0f, (float) getWidth());

    // logo
    const auto logoFont = vvui::font (22.0f, true);
    g.setFont (logoFont);
    const int voltWidth = juce::GlyphArrangement::getStringWidthInt (logoFont, "VOLT");
    g.setColour (kAccent);
    g.drawText ("VOLT", 14, 4, voltWidth + 2, 30, juce::Justification::centredLeft);
    g.setColour (kText);
    g.drawText ("VOX", 14 + voltWidth + 2, 4, 60, 30, juce::Justification::centredLeft);
    g.setColour (kDim);
    g.setFont (vvui::font (9.0f));
    g.drawText ("vocal chop studio", 16, 34, 120, 14, juce::Justification::centredLeft);

    // panel backgrounds
    g.setColour (kPanel.withAlpha (0.6f));
    g.fillRect (0, 64, 214, getHeight() - 86);
    g.fillRect (getWidth() - 344, 64, 344, getHeight() - 86);
    g.setColour (juce::Colour (0xff2a2f38));
    g.drawVerticalLine (214, 64.0f, (float) getHeight() - 22);
    g.drawVerticalLine (getWidth() - 344, 64.0f, (float) getHeight() - 22);
    g.setColour (kPanel);
    g.fillRect (0, getHeight() - 22, getWidth(), 22);
}

// ------------------------------------------------------------------------------------------- timer
void MainComponent::timerCallback()
{
    const double pos = engine.getPositionSeconds();
    const double bpm = engine.getTempo();
    const double barSec = 4.0 * 60.0 / bpm;
    const int bar = (int) (pos / barSec) + 1;
    const double inBar = pos - (bar - 1) * barSec;
    const int beat = (int) (inBar / (60.0 / bpm)) + 1;
    const int mins = (int) (pos / 60.0);
    const double secs = std::fmod (pos, 60.0);
    auto setIfChanged = [] (juce::Label& l, const juce::String& t)
    {
        if (l.getText() != t) l.setText (t, juce::dontSendNotification);
    };
    setIfChanged (positionLabel, juce::String (bar) + "." + juce::String (beat) + "   " + juce::String (mins).paddedLeft ('0', 2) + ":" + juce::String (secs, 2).paddedLeft ('0', 5));

    inputMeter.setLevel (juce::Decibels::decibelsToGain (engine.getInputPeakDb()));
    outputMeter.setLevel (juce::Decibels::decibelsToGain (engine.getOutputPeakDb()));

    auto* dev = engine.getDeviceManager().getCurrentAudioDevice();
    const juce::String devName = dev != nullptr ? dev->getName() : juce::String ("no device");
    setIfChanged (cpuLabel, "CPU " + juce::String (engine.getCpuUsage() * 100.0, 1) + vv::utf8 ("%  ·  ") + juce::String ((int) engine.getSampleRate() / 1000) + "k/" + juce::String (engine.getBlockSize())
                      + vv::utf8 ("  ·  ") + juce::String (engine.getLatencyMs(), 1) + " ms");
    setIfChanged (deviceLabel, devName + (devName.containsIgnoreCase ("Volt") ? vv::utf8 ("  ✓ UA Volt") : "  (no Volt found)"));

    if (engine.isPlaying())
    {
        waveform.repaint();
        const double beatPos = pos * bpm / 60.0;
        const int st = (int) (beatPos * stepGrid.pattern.stepsPerBeat) % vv::ChopPattern::kSteps;
        if (st != stepGrid.hotStep) { stepGrid.hotStep = st; stepGrid.repaint(); }
    }

    const bool rec = engine.isRecording();
    if (rec != lastRecState)
    {
        lastRecState = rec;
        recButton.setColour (juce::TextButton::buttonColourId, rec ? kRec : kPanel2);
    }
    if (engine.consumeRecordLimitReached())
    {
        if (engine.isRecording())
            engine.setRecording (false);
        setStatus ("Recording stopped: takes are limited to 5 minutes");
    }
    const juce::String playText = engine.isPlaying() ? "Pause" : "Play";
    if (playButton.getButtonText() != playText) playButton.setButtonText (playText);

    const float gr = engine.getVocalReductionDb();
    setIfChanged (compGRLabel, "comp " + juce::String (gr, 1) + vv::utf8 (" dB GR   ·   input ") + juce::String (engine.getInputPeakDb(), 1) + vv::utf8 (" dB   ·   out ") + juce::String (engine.getOutputPeakDb(), 1) + " dB");

    if (++uiRefreshTicks % 30 == 0)
    {
        const double sr = engine.getSampleRate();
        if (sampleRateCombo.getText() != juce::String ((int) sr)) sampleRateCombo.setText (juce::String ((int) sr), juce::dontSendNotification);
        if (bufferSizeCombo.getText() != juce::String (engine.getBlockSize())) bufferSizeCombo.setText (juce::String (engine.getBlockSize()), juce::dontSendNotification);
        if (dev != nullptr && deviceCombo.getText() != dev->getName())
            deviceCombo.setText (dev->getName(), juce::dontSendNotification);
    }
    juce::ignoreUnused (barBeat);
}

bool MainComponent::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    const auto c = key.getKeyCode();
    if (c == juce::KeyPress::spaceKey) { engine.togglePlay(); return true; }
    if (c == 'r' || c == 'R') { engine.setRecording (! engine.isRecording()); return true; }
    if (c == 'l' || c == 'L') { loopButton.setToggleState (! loopButton.getToggleState(), juce::dontSendNotification); engine.setLoop (loopButton.getToggleState(), engine.getLoopStart(), engine.getLoopEnd()); return true; }
    if (c == 'm' || c == 'M') { monitorToggle.setToggleState (! monitorToggle.getToggleState(), juce::dontSendNotification); engine.setMonitor (monitorToggle.getToggleState()); return true; }
    if (c == juce::KeyPress::homeKey) { engine.setPositionSeconds (0.0); return true; }
    return false;
}

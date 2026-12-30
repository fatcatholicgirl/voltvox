// VoltVox — UI building blocks (look & feel, meters, waveform, step grid, plugin manager).
#include "MainComponent.h"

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
namespace vvui
{
juce::Font font (float pixelHeight, bool bold)
{
    return juce::Font (juce::FontOptions (juce::jmax (6.0f, pixelHeight), bold ? juce::Font::bold : juce::Font::plain));
}
}

VoltLookAndFeel::VoltLookAndFeel()
{
    setColourScheme ({ kPanel, kBg, kPanel2, kAccent, kText, kRec.darker (0.4f), kText, kAccent, kText });
    setColour (juce::ResizableWindow::backgroundColourId, kBg);
    setColour (juce::Label::textColourId, kText);
    setColour (juce::TextButton::buttonColourId, kPanel2);
    setColour (juce::TextButton::buttonOnColourId, kAccent);
    setColour (juce::TextButton::textColourOffId, kText);
    setColour (juce::TextButton::textColourOnId, juce::Colours::black);
    setColour (juce::ComboBox::backgroundColourId, kPanel2);
    setColour (juce::ComboBox::textColourId, kText);
    setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff3a3f4a));
    setColour (juce::ComboBox::arrowColourId, kDim);
    setColour (juce::PopupMenu::backgroundColourId, kPanel2);
    setColour (juce::PopupMenu::textColourId, kText);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, kAccent.withAlpha (0.35f));
    setColour (juce::PopupMenu::highlightedTextColourId, kText);
    setColour (juce::Slider::rotarySliderFillColourId, kAccent);
    setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff343a45));
    setColour (juce::Slider::thumbColourId, kAccent);
    setColour (juce::Slider::trackColourId, kAccent.withAlpha (0.6f));
    setColour (juce::Slider::backgroundColourId, juce::Colour (0xff2a2f38));
    setColour (juce::Slider::textBoxTextColourId, kText);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colour (0xff171a1f));
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff171a1f));
    setColour (juce::TextEditor::textColourId, kText);
    setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff3a3f4a));
    setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff171a1f));
    setColour (juce::ListBox::textColourId, kText);
    setColour (juce::AlertWindow::backgroundColourId, kPanel);
    setColour (juce::AlertWindow::textColourId, kText);
    setColour (juce::AlertWindow::outlineColourId, kAccent);
    setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff454c59));
    setColour (juce::ToggleButton::textColourId, kText);
    setColour (juce::ToggleButton::tickColourId, kAccent);
    setColour (juce::ToggleButton::tickDisabledColourId, kDim);
    setColour (juce::TooltipWindow::backgroundColourId, kPanel2);
    setColour (juce::TooltipWindow::textColourId, kText);
    setColour (juce::DocumentWindow::textColourId, kText);
}

juce::Font VoltLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return vvui::font (juce::jlimit (10.5f, 13.5f, (float) buttonHeight * 0.50f));
}

juce::Font VoltLookAndFeel::getComboBoxFont (juce::ComboBox& box)
{
    return vvui::font (juce::jmin (12.5f, (float) box.getHeight() * 0.48f));
}

juce::Font VoltLookAndFeel::getPopupMenuFont()               { return vvui::font (13.0f); }
juce::Font VoltLookAndFeel::getAlertWindowFont()             { return vvui::font (13.0f); }
juce::Font VoltLookAndFeel::getAlertWindowMessageFont()      { return vvui::font (13.5f); }
juce::Font VoltLookAndFeel::getAlertWindowTitleFont()        { return vvui::font (15.0f, true); }
juce::Font VoltLookAndFeel::getSliderPopupFont (juce::Slider&) { return vvui::font (12.5f, true); }

juce::Label* VoltLookAndFeel::createSliderTextBox (juce::Slider& slider)
{
    auto* l = juce::LookAndFeel_V4::createSliderTextBox (slider);
    l->setFont (vvui::font (11.0f));
    l->setMinimumHorizontalScale (0.6f);
    return l;
}

// =============================================================================================
void SmallToggle::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const bool on = getToggleState();
    g.setColour (juce::Colour (0xff2a2f38));
    g.fillRoundedRectangle (r, 4.0f);
    auto box = r.removeFromLeft (juce::jmin (r.getHeight(), 18.0f)).reduced (3.0f);
    g.setColour (on ? kAccent : juce::Colour (0xff454c59));
    g.fillRoundedRectangle (box, 3.0f);
    if (on)
    {
        g.setColour (juce::Colours::black);
        g.fillEllipse (box.reduced (4.0f));
    }
    g.setColour (highlighted ? kText : kDim);
    g.setFont (vvui::font (11.0f));
    g.drawText (getButtonText(), r, juce::Justification::centredLeft, true);
}

// =============================================================================================
void LevelMeter::setLevel (float linearPeak)
{
    const float db = linearPeak <= 1.0e-5f ? -100.0f : 20.0f * std::log10 (linearPeak);
    const float norm = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
    const float before = display;
    display = norm > display ? norm : display * 0.94f + norm * 0.06f;
    if (std::abs (display - before) > 0.004f || (display < 0.002f && before >= 0.002f))
        repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff171a1f));
    g.fillRoundedRectangle (r, 3.0f);
    auto bar = r.reduced (2.0f);
    const float w = bar.getWidth() * display;
    g.setColour (display > 0.92f ? kRec : colour);
    g.fillRoundedRectangle (bar.removeFromLeft (juce::jmax (2.0f, w)), 2.0f);
    // -12 dB marker
    g.setColour (kDim.withAlpha (0.5f));
    const float y = r.getY();
    const float x12 = r.getX() + r.getWidth() * 0.8f;
    g.drawLine (x12, y + 1, x12, r.getBottom() - 1, 1.0f);
}

// =============================================================================================
WaveformView::WaveformView (AudioEngine& e) : engine (e)
{
    setMouseCursor (juce::MouseCursor::IBeamCursor);
    setOpaque (true);
}

double WaveformView::xToTime (int x) const
{
    return viewStart + ((double) x / juce::jmax (1, getWidth())) * viewLen;
}

int WaveformView::timeToX (double t) const
{
    return (int) ((t - viewStart) / viewLen * getWidth());
}

void WaveformView::setZoom (double seconds)
{
    viewLen = juce::jlimit (0.5, 600.0, seconds);
    repaint();
}

void WaveformView::drawLane (juce::Graphics& g, const juce::AudioBuffer<float>& buf, double bufRate,
                             juce::Rectangle<int> area, const juce::Colour& col, const std::vector<int>& slices) const
{
    g.setColour (juce::Colour (0xff11141a));
    g.fillRect (area);
    if (buf.getNumSamples() == 0)
        return;

    const double rate = bufRate > 1.0 ? bufRate : engine.getSampleRate();
    const int mid = area.getCentreY();
    const int halfH = area.getHeight() / 2 - 2;
    const double t0 = viewStart, t1 = viewStart + viewLen;

    g.setColour (col);

    if (buf.getNumSamples() / rate < viewLen * 20)        // draw samples when zoomed in enough
    {
        const int w = area.getWidth();
        for (int px = 0; px < w; ++px)
        {
            const double ta = t0 + (t1 - t0) * px / w;
            const double tb = t0 + (t1 - t0) * (px + 1) / w;
            int64_t i0 = (int64_t) (ta * rate), i1 = (int64_t) (tb * rate);
            if (i1 <= i0) i1 = i0 + 1;
            if (i1 < 0 || i0 >= buf.getNumSamples()) continue;
            i0 = juce::jmax<int64_t> (0, i0);
            i1 = juce::jmin<int64_t> (buf.getNumSamples(), i1);
            float mn = 0.0f, mx = 0.0f;
            const int ch = juce::jmin (1, buf.getNumChannels() - 1);
            for (int64_t i = i0; i < i1; ++i)
            {
                const float s = 0.5f * (buf.getSample (0, (int) i) + buf.getSample (ch, (int) i));
                mn = juce::jmin (mn, s);
                mx = juce::jmax (mx, s);
            }
            const int y0 = mid - (int) (mx * halfH);
            const int y1 = mid - (int) (mn * halfH);
            g.drawVerticalLine (area.getX() + px, (float) y0, (float) juce::jmax (y0 + 1, y1));
        }
    }

    // slice markers
    g.setColour (juce::Colour (0xffffb347));
    for (int s : slices)
    {
        const double t = (double) s / rate;
        if (t >= t0 && t <= t1)
        {
            const int x = timeToX (t);
            g.drawLine ((float) x, (float) area.getY(), (float) x, (float) area.getBottom(), 1.5f);
        }
    }
}

void WaveformView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff0e1014));
    auto full = getLocalBounds();
    auto ruler = full.removeFromTop (20);
    auto beatArea = full.removeFromTop (full.getHeight() / 2 - 2).reduced (0, 2);
    full.removeFromTop (4);
    auto vocalArea = full;

    // ruler
    g.setColour (kDim);
    g.setFont (vvui::font (10.5f));
    const double bpm = engine.getTempo();
    const double beatSec = 60.0 / bpm;
    const double barSec = beatSec * 4.0;
    const double step = viewLen > barSec * 8 ? barSec * 4 : (viewLen > barSec * 2 ? barSec : beatSec);
    for (double t = std::floor (viewStart / step) * step; t < viewStart + viewLen; t += step)
    {
        if (t < 0) continue;
        const int x = timeToX (t);
        g.setColour (kDim.withAlpha (0.35f));
        g.drawVerticalLine (x, 14.0f, (float) getHeight());
        g.setColour (kDim);
        const bool isBar = std::abs (std::fmod (t + 0.0001, barSec)) < 0.001;
        g.drawText (isBar ? (juce::String ((int) std::round (t / barSec) + 1)) : juce::String (t, 1), x + 3, 2, 44, 14, juce::Justification::centredLeft);
    }

    // lanes
    const auto slicesVox = engine.getSlices (0);
    const auto slicesBeat = engine.getSlices (1);
    drawLane (g, engine.getBeat(), engine.getSampleRate(), beatArea, juce::Colour (0xff4d8dff), slicesBeat);
    const int sel = engine.getSelectedTake();
    if (sel >= 0)
        drawLane (g, engine.getTake (sel), 0.0, vocalArea, juce::Colour (0xff35d6c4), slicesVox);
    else
    {
        g.setColour (juce::Colour (0xff11141a));
        g.fillRect (vocalArea);
        g.setColour (kDim);
        g.setFont (vvui::font (13.0f));
        g.drawText (vv::utf8 ("Vocal take — arm REC (●) and press play, or drop a vocal WAV here"), vocalArea, juce::Justification::centred);
    }

    g.setColour (juce::Colours::white.withAlpha (0.75f));
    g.setFont (vvui::font (10.0f));
    g.drawText ("BEAT", beatArea.reduced (4, 1), juce::Justification::topLeft);
    g.drawText ("VOCAL", vocalArea.reduced (4, 1), juce::Justification::topLeft);

    // loop region
    if (engine.isLooping())
    {
        const int x1 = timeToX (engine.getLoopStart()), x2 = timeToX (engine.getLoopEnd());
        g.setColour (kAccent.withAlpha (0.10f));
        g.fillRect (x1, ruler.getBottom(), x2 - x1, getHeight() - ruler.getBottom());
        g.setColour (kAccent.withAlpha (0.8f));
        g.drawVerticalLine (x1, (float) ruler.getBottom(), (float) getHeight());
        g.drawVerticalLine (x2, (float) ruler.getBottom(), (float) getHeight());
        g.fillRect (x1, ruler.getBottom(), x2 - x1, 2);
    }

    // playhead
    const double pos = engine.getPositionSeconds();
    if (pos >= viewStart && pos <= viewStart + viewLen)
    {
        const int x = timeToX (pos);
        g.setColour (juce::Colours::white);
        g.drawVerticalLine (x, 0.0f, (float) getHeight());
        g.fillEllipse ((float) x - 3.0f, 1.0f, 6.0f, 6.0f);
    }
}

void WaveformView::mouseDown (const juce::MouseEvent& e)
{
    dragging = true;
    const bool shift = e.mods.isShiftDown();
    dragStartTime = juce::jmax (0.0, xToTime (e.x));
    if (shift)
    {
        engine.setLoop (true, dragStartTime, dragStartTime + 0.5);
        looping = true;
    }
    else
    {
        looping = false;
        engine.setPositionSeconds (dragStartTime);
    }
    repaint();
    if (onEdited) onEdited();
}

void WaveformView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    if (looping)
    {
        const double t = juce::jmax (0.0, xToTime (e.x));
        engine.setLoop (true, juce::jmin (dragStartTime, t), juce::jmax (dragStartTime, t));
        repaint();
    }
    else
    {
        engine.setPositionSeconds (juce::jmax (0.0, xToTime (e.x)));
    }
    if (onEdited) onEdited();
}

void WaveformView::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
}

void WaveformView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.mods.isCommandDown() || e.mods.isAltDown())
    {
        const double factor = wheel.deltaY > 0 ? 0.8 : 1.25;
        setZoom (viewLen * factor);
    }
    else
    {
        viewStart = juce::jmax (0.0, viewStart - wheel.deltaY * viewLen * 0.25);
        repaint();
    }
}

// =============================================================================================
StepGrid::StepGrid()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    pattern.stepsPerBeat = 4;
    pattern.stutterBeats = 0.25f;
    pattern.pitchSemitones = 5.0f;
    pattern.gateDuty = 0.5f;
    pattern.enabled = true;
}

juce::Colour StepGrid::colourFor (vv::StepOp op)
{
    switch (op)
    {
        case vv::StepOp::Off:            return juce::Colour (0xff2a2f38);
        case vv::StepOp::Play:           return juce::Colour (0xff3d5a52);
        case vv::StepOp::Stutter:        return juce::Colour (0xffff9b3d);
        case vv::StepOp::StutterReverse: return juce::Colour (0xffd07a2a);
        case vv::StepOp::Reverse:        return juce::Colour (0xff9b6bff);
        case vv::StepOp::TapeStop:       return juce::Colour (0xff3d8bff);
        case vv::StepOp::Backspin:       return juce::Colour (0xff35c8e0);
        case vv::StepOp::PitchUp:        return juce::Colour (0xffff6fae);
        case vv::StepOp::PitchDown:      return juce::Colour (0xffc45bff);
        case vv::StepOp::Bitcrush:       return juce::Colour (0xffd8d23d);
        case vv::StepOp::Gate:           return juce::Colour (0xffff5c5c);
        default:                         return juce::Colour (0xff2a2f38);
    }
}

static juce::String shortOpLabel (vv::StepOp op)
{
    switch (op)
    {
        case vv::StepOp::Off:            return "off";
        case vv::StepOp::Play:           return "play";
        case vv::StepOp::Stutter:        return "stut";
        case vv::StepOp::StutterReverse: return "s-rev";
        case vv::StepOp::Reverse:        return "rev";
        case vv::StepOp::TapeStop:       return "stop";
        case vv::StepOp::Backspin:       return "back";
        case vv::StepOp::PitchUp:        return "up";
        case vv::StepOp::PitchDown:      return "down";
        case vv::StepOp::Bitcrush:       return "crsh";
        case vv::StepOp::Gate:           return "gate";
        default:                         return "?";
    }
}

void StepGrid::paint (juce::Graphics& g)
{
    auto r = getLocalBounds();
    const int n = vv::ChopPattern::kSteps;
    const float gap = 3.0f;
    const float w = (r.getWidth() - gap * (n - 1)) / n;
    g.setFont (vvui::font (9.5f));
    for (int i = 0; i < n; ++i)
    {
        juce::Rectangle<float> cell (r.getX() + i * (w + gap), (float) r.getY(), w, (float) r.getHeight());
        const auto op = pattern.steps[i];
        g.setColour (colourFor (op));
        g.fillRoundedRectangle (cell, 4.0f);
        if (i == hotStep)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (cell.reduced (0.75f), 4.0f, 1.5f);
        }
        g.setColour (op == vv::StepOp::Off ? kDim : juce::Colours::black.withAlpha (0.85f));
        g.drawText (shortOpLabel (op), cell.withTrimmedBottom (10.0f).reduced (1.0f), juce::Justification::centred, false);
        g.setColour (kDim.withAlpha (0.6f));
        g.drawText (juce::String (i + 1), cell.removeFromBottom (10.0f), juce::Justification::centred);
    }
}

void StepGrid::mouseDown (const juce::MouseEvent& e)
{
    const int n = vv::ChopPattern::kSteps;
    const float gap = 3.0f;
    const float w = (getWidth() - gap * (n - 1)) / n;
    const int idx = juce::jlimit (0, n - 1, (int) ((e.x) / (w + gap)));
    const int delta = e.mods.isRightButtonDown() || e.mods.isShiftDown() ? (int) vv::StepOp::NUM_OPS - 1 : 1;
    const int cur = (int) pattern.steps[idx];
    pattern.steps[idx] = (vv::StepOp) ((cur + delta) % (int) vv::StepOp::NUM_OPS);
    pattern.enabled = true;
    if (onChanged) onChanged();
    repaint();
}

void StepGrid::mouseUp (const juce::MouseEvent&) {}

// =============================================================================================
class PluginManagerWindow::ListModel final : public juce::ListBoxModel
{
public:
    ListModel (PluginHost& h, std::function<void (const juce::PluginDescription&)> cb) : host (h), onAdd (std::move (cb)) { rebuild(); }

    void rebuild()
    {
        all = host.getDescriptions();
        applyFilter();
    }

    void setFilter (const juce::String& text)
    {
        filter = text.toLowerCase();
        applyFilter();
    }

    void applyFilter()
    {
        rows.clearQuick();
        for (const auto& d : all)
        {
            if (filter.isEmpty()
                || d.name.toLowerCase().contains (filter)
                || d.manufacturerName.toLowerCase().contains (filter)
                || d.pluginFormatName.toLowerCase().contains (filter))
                rows.add (d);
        }
    }

    int getNumRows() override { return rows.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, rows.size())) return;
        const auto& d = rows.getReference (row);
        if (selected) g.fillAll (kAccent.withAlpha (0.2f));
        g.setColour (kText);
        g.setFont (vvui::font (13.0f));
        g.drawText (d.name, 8, 0, width - 200, height, juce::Justification::centredLeft, true);
        g.setColour (kDim);
        g.setFont (vvui::font (11.0f));
        g.drawText (d.manufacturerName, width - 320, 0, 160, height, juce::Justification::centredLeft, true);
        g.setColour (d.pluginFormatName.containsIgnoreCase ("VST3") ? kAccent : kDim);
        g.drawText (d.pluginFormatName, width - 130, 0, 122, height, juce::Justification::centredRight);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (juce::isPositiveAndBelow (row, rows.size()) && onAdd)
            onAdd (rows.getReference (row));
    }

    juce::Array<juce::PluginDescription> all, rows;
    juce::String filter;

private:
    PluginHost& host;
    std::function<void (const juce::PluginDescription&)> onAdd;
};

class PluginManagerContent final : public juce::Component
{
public:
    PluginManagerContent (PluginHost& h, std::function<void (const juce::PluginDescription&)> onAdd)
        : host (h), model (h, std::move (onAdd))
    {
        setLookAndFeel (&lnf());

        list.setModel (&model);
        list.setRowHeight (24);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff171a1f));
        addAndMakeVisible (list);

        filter.setTextToShowWhenEmpty ("Search plugins (name, maker, format)", kDim);
        filter.onTextChange = [this] { model.setFilter (filter.getText()); list.updateContent(); };
        addAndMakeVisible (filter);

        rescanButton.onClick = [this]
        {
            host.onScanFinished = [safe = juce::Component::SafePointer<PluginManagerContent> (this)]
            {
                if (safe != nullptr) { safe->model.rebuild(); safe->list.updateContent(); safe->status.setText ("Scan complete: " + juce::String (safe->model.all.size()) + " plugins", juce::dontSendNotification); }
            };
            host.onScanProgress = [safe = juce::Component::SafePointer<PluginManagerContent> (this)] (float prog, const juce::String& what)
            {
                if (safe != nullptr) safe->status.setText ("Scanning " + juce::String (juce::roundToInt (prog * 100.0f)) + vv::utf8 ("% — ") + what, juce::dontSendNotification);
            };
            status.setText ("Scanning all plug-in folders...", juce::dontSendNotification);
            host.startScan (true, nullptr);
        };
        addAndMakeVisible (rescanButton);

        addButton.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Add plugin (.vst3, .vst, .component)", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.vst3;*.vst;*.component");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                                  [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                if (f == juce::File()) return;
                juce::String msg;
                host.installPluginFile (f, msg);
                status.setText (msg, juce::dontSendNotification);
                model.rebuild();
                list.updateContent();
            });
        };
        addAndMakeVisible (addButton);

        blacklistButton.onClick = [this]
        {
            host.clearBlacklist();
            host.startScan (true, nullptr);
            status.setText ("Rescanning all plugins...", juce::dontSendNotification);
        };
        addAndMakeVisible (blacklistButton);

        status.setColour (juce::Label::textColourId, kDim);
        status.setText (juce::String (model.all.size()) + vv::utf8 (" plugins installed — double-click one to add it to the next free insert slot"), juce::dontSendNotification);
        addAndMakeVisible (status);

        addAndMakeVisible (hint);
        hint.setText ("Plug-ins are loaded from ~/Library/Audio/Plug-Ins and /Library/Audio/Plug-Ins.\n"
                      "Use \"Add plugin file...\" (or drag a .vst3 / .vst / .component onto the main window) and VoltVox installs it into your user plug-in folder and scans it.",
                      juce::dontSendNotification);
        hint.setColour (juce::Label::textColourId, kDim);
        hint.setFont (vvui::font (11.0f));
        setSize (760, 540);
    }

    ~PluginManagerContent() override { setLookAndFeel (nullptr); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto top = r.removeFromTop (28);
        rescanButton.setBounds (top.removeFromLeft (110)); top.removeFromLeft (6);
        addButton.setBounds (top.removeFromLeft (130)); top.removeFromLeft (6);
        blacklistButton.setBounds (top.removeFromLeft (120)); top.removeFromLeft (6);
        filter.setBounds (top);
        r.removeFromTop (6);
        status.setBounds (r.removeFromBottom (22));
        hint.setBounds (r.removeFromBottom (40));
        list.setBounds (r);
    }

    VoltLookAndFeel& lnf() { static VoltLookAndFeel l; return l; }

    PluginHost& host;
    PluginManagerWindow::ListModel model;
    juce::ListBox list;
    juce::TextEditor filter;
    juce::TextButton rescanButton { "Rescan all" }, addButton { "Add plugin file..." }, blacklistButton { "Clear blacklist" };
    juce::Label status, hint;
    std::unique_ptr<juce::FileChooser> chooser;
};

PluginManagerWindow::PluginManagerWindow (PluginHost& hostToUse, std::function<void (const juce::PluginDescription&)> onAdd)
    : juce::DocumentWindow (vv::utf8 ("VoltVox — Plugins"), juce::Colours::black, juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton),
      host (hostToUse), addCallback (std::move (onAdd))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new PluginManagerContent (host, addCallback), true);
    centreWithSize (getWidth(), getHeight());
    setResizable (true, false);
    setVisible (true);
}

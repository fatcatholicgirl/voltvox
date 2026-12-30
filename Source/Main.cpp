#include <JuceHeader.h>
#include "UI/MainComponent.h"

int runVoltVoxSelfTest (bool dumpUi);
int runVoltVoxShots (const juce::String& outDir);
int runVoltVoxEngineTests();

class VoltVoxApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "VoltVox"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String& commandLine) override
    {
        if (commandLine.contains ("--enginetest"))
        {
            setApplicationReturnValue (runVoltVoxEngineTests());
            quit();
            return;
        }
        if (commandLine.contains ("--shots"))
        {
            juce::String dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("VoltVox/marketing").getFullPathName();
            const int idx = commandLine.indexOf ("--shots");
            const auto rest = commandLine.substring (idx + 7).trim();
            if (rest.isNotEmpty()) dir = rest.unquoted();
            setApplicationReturnValue (runVoltVoxShots (dir));
            quit();
            return;
        }
        if (commandLine.contains ("--selftest") || commandLine.contains ("--dumpui"))
        {
            const int fails = runVoltVoxSelfTest (commandLine.contains ("--dumpui"));
            setApplicationReturnValue (fails);
            quit();
            return;
        }
        mainWindow = std::make_unique<MainWindow> (vv::utf8 ("VoltVox — Vocal Chop DAW"));
    }

    void shutdown() override { mainWindow = nullptr; }

    void systemRequestedQuit() override { quit(); }

    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name, juce::Colour (0xff14161a), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, false);
            setResizeLimits (1180, 740, 2800, 1700);
            centreWithSize (juce::jmax (1400, getWidth()), juce::jmax (900, getHeight()));
            setVisible (true);
        }

        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }
    };

private:
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (VoltVoxApplication)

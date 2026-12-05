// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "AppFolders.h"
#include "AudioExport.h"
#include "AudioHost.h"
#include "Controller.h"
#include "ui/MixerComponent.h"
#include "ui/PanelComponent.h"
#include "ui/RkLookAndFeel.h"
#include "ui/StepEditor.h"

#include <juce_audio_utils/juce_audio_utils.h>

namespace rk
{
class MainWindow : public juce::DocumentWindow, public juce::MenuBarModel
{
public:
    MainWindow (Controller& c, juce::ApplicationProperties& p)
        : juce::DocumentWindow ("RK-1200", juce::Colour (0xff1c1e20), juce::DocumentWindow::allButtons),
          ctl (c), props (p)
    {
        setUsingNativeTitleBar (true);
        panel = new PanelComponent (ctl);
        setContentOwned (panel, false);
        setMenuBar (this, RkLookAndFeel::kMenuBarHeight);
        setResizable (true, true);
        setResizeLimits (640, 520, 4000, 3200);

        const int w = 1240;
        centreWithSize (w, (int) (w / panel->aspectRatio()) + getMenuBarComponent()->getHeight());

        ctl.onOpenStepEditor = [this] { showStepEditor(); };
        ctl.onOpenMixer = [this] { showMixer(); };
        ctl.onShowAudioSettings = [this] { showAudioSettings(); };
        ctl.onStateChanged = [this] { updateTitle(); };
        updateTitle();

        if (auto* settings = props.getUserSettings())
            if (auto pos = settings->getValue ("windowPosition"); pos.isNotEmpty())
                restoreWindowStateFromString (pos);

        setVisible (true);
        panel->grabKeyboardFocus();
    }

    ~MainWindow() override
    {
        if (auto* settings = props.getUserSettings())
            settings->setValue ("windowPosition", getWindowStateAsString());
        setMenuBar (nullptr);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

    // --- Menu -------------------------------------------------------------------------
    enum Item
    {
        newProject = 1, openProject, saveProject, saveProjectAs, loadSound, exportSound, clearPad,
        audioSettings, quit, stepEditor, shortcuts, about, sourceInput, sourceComputer, exportAudio, mixer, mixerOnTop
    };

    juce::StringArray getMenuBarNames() override { return { "File", "View", "Help" }; }

    juce::PopupMenu getMenuForIndex (int index, const juce::String&) override
    {
        juce::PopupMenu m;
        if (index == 0)
        {
            m.addItem (newProject, "New Project");
            m.addItem (openProject, "Open Project...");
            m.addItem (saveProject, "Save Project");
            m.addItem (saveProjectAs, "Save Project As...");
            m.addSeparator();
            m.addItem (loadSound, "Load Sound into Selected Pad...");
            m.addItem (exportSound, "Export Selected Pad as WAV...");
            m.addItem (clearPad, "Clear Selected Pad");
            m.addSeparator();
            m.addItem (exportAudio, "Export Song / Segment as Audio (WAV, MP3...)...");
            m.addSeparator();
            m.addItem (audioSettings, "Audio / MIDI Settings...");
            juce::PopupMenu source;
            source.addItem (sourceInput, "Audio Input (sound card)", true, ctl.samplingSource() == 0);
            source.addItem (sourceComputer, "Computer Audio (what the PC is playing)", true, ctl.samplingSource() == 1);
            m.addSubMenu ("Sampling Source", source);
            m.addSeparator();
            m.addItem (quit, "Quit");
        }
        else if (index == 1)
        {
            m.addItem (mixer, "Mixer (Console)    M");
            m.addItem (mixerOnTop, "Keep Mixer on Top", true, mixerWindow == nullptr ? (props.getUserSettings() == nullptr || props.getUserSettings()->getBoolValue ("mixerOnTop", true)) : mixerWindow->keepsOnTop());
            m.addItem (stepEditor, "Step Program Editor");
        }
        else
        {
            m.addItem (shortcuts, "Keyboard Shortcuts");
            m.addItem (about, "About RK-1200");
        }
        return m;
    }

    void menuItemSelected (int id, int) override
    {
        switch (id)
        {
            case newProject:    confirmDiscard ([this] { ctl.newProject(); }); break;
            case openProject:   confirmDiscard ([this] { ctl.openProject(); }); break;
            case saveProject:   ctl.saveProject (false); break;
            case saveProjectAs: ctl.saveProject (true); break;
            case loadSound:     ctl.chooseSoundForPad (ctl.selectedPad()); break;
            case exportSound:   ctl.exportPadSound (ctl.selectedPad()); break;
            case clearPad:      ctl.clearPad (ctl.selectedPad()); break;
            case exportAudio:   showAudioExport (ctl); break;
            case audioSettings: showAudioSettings(); break;
            case sourceInput:    ctl.setSamplingSource (0); break;
            case sourceComputer: ctl.setSamplingSource (1); break;
            case quit:          closeButtonPressed(); break;
            case stepEditor:    showStepEditor(); break;
            case mixer:         showMixer(); break;
            case mixerOnTop:
                showMixer();
                mixerWindow->setKeepOnTop (! mixerWindow->keepsOnTop());
                break;
            case shortcuts:     showShortcuts(); break;
            case about:         showAbout(); break;
            default: break;
        }
    }

    /** Runs `action` straight away, or after the user agrees to drop unsaved changes. */
    void confirmDiscard (std::function<void()> action)
    {
        if (! ctl.hasUnsavedChanges())
        {
            action();
            return;
        }
        juce::NativeMessageBox::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Unsaved changes",
                                                 "The current project has unsaved changes. Discard them?", this,
                                                 juce::ModalCallbackFunction::create ([action] (int r) {
                                                     if (r != 0)
                                                         action();
                                                 }));
    }

private:
    void updateTitle()
    {
        const auto f = ctl.currentFile();
        setName ("RK-1200 - " + (f == juce::File() ? juce::String ("Untitled") : f.getFileNameWithoutExtension())
                 + (ctl.hasUnsavedChanges() ? " *" : ""));
    }

    void showStepEditor()
    {
        if (stepWindow == nullptr)
            stepWindow = std::make_unique<StepEditorWindow> (ctl);
        stepWindow->setVisible (true);
        stepWindow->toFront (true);
    }

    void showMixer()
    {
        if (mixerWindow == nullptr)
        {
            mixerWindow = std::make_unique<MixerWindow> (ctl, props.getUserSettings());
            // Pads, transport and keypad keys still reach the panel while the mixer has focus.
            mixerWindow->mixer().onKey = [this] (const juce::KeyPress& k) { return panel->keyPressed (k); };
            mixerWindow->mixer().onKeyState = [this] (bool down) { return panel->keyStateChanged (down); };
        }
        mixerWindow->setVisible (true);
        mixerWindow->toFront (true);
        mixerWindow->mixer().grabKeyboardFocus();
    }

    void showAudioSettings()
    {
        auto* selector = new juce::AudioDeviceSelectorComponent (ctl.audioHost().deviceManager(), 0, 2, 2, 2,
                                                                 true, false, true, false);
        selector->setItemHeight (RkLookAndFeel::kItemHeight);
        selector->setSize (900, 760);

        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (selector);
        o.dialogTitle = "Audio / MIDI Settings";
        o.dialogBackgroundColour = juce::Colour (0xff2a2d30);
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }

    void showShortcuts()
    {
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::InfoIcon, "Keyboard shortcuts",
            "A S D F G H J K   pads 1-8 of the current bank\n"
            "B   next bank          V   fader mode (Mix / Tune / Decay)\n"
            "M   mixer (console)\n"
            "Space   run / stop     Z   record\n"
            "X   tap tempo          T   tempo\n"
            "0-9   keypad (number row or numeric keypad, Num Lock on or off)\n"
            "Enter   enter          + / -   next / previous\n"
            "Left / Right   previous / next (segment, value)\n\n"
            "Drag audio files onto a pad to load them; right-click a pad for more.\n"
            "Shift-drag a knob for fine control, double-click to reset.");
    }

    void showAbout()
    {
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::InfoIcon, "About RK-1200",
            "RK-1200 " + juce::String (JUCE_APPLICATION_VERSION_STRING) + "\n"
            "A behavioural emulation of a classic 12-bit, 26.04 kHz sampling drum machine.\n\n"
            "Not affiliated with or endorsed by the maker of the original hardware.\n"
            "Licensed under the GNU AGPL v3. Built with JUCE."
           #if RK1200_HAS_ASIO
            "\n\nASIO is a trademark and software of Steinberg Media Technologies GmbH,\n"
            "used here under the GNU GPL v3."
           #endif
            );
    }

    Controller& ctl;
    juce::ApplicationProperties& props;
    std::unique_ptr<StepEditorWindow> stepWindow;
    std::unique_ptr<MixerWindow> mixerWindow;
    PanelComponent* panel = nullptr; // owned by the window
};

class Application : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "RK-1200"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return true; } // allows --render while the app is open

    void initialise (const juce::String& commandLine) override
    {
        // Headless export: RK-1200 --render project.rk12 out.mp3 --song 0
        if (const int code = renderFromCommandLine (juce::StringArray::fromTokens (commandLine, true)); code >= 0)
        {
            setApplicationReturnValue (code);
            quit();
            return;
        }

        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        juce::PropertiesFile::Options o;
        o.applicationName = "RK-1200";
        o.folderName = "RK-1200";
        o.filenameSuffix = "settings";
        o.osxLibrarySubFolder = "Application Support";
        props.setStorageParameters (o);

        AppFolders::ensureExist(); // Documents/RK-1200 with Projects, Sounds, Sequences, Exports, Samples
        AppFolders::attachSettings (props.getUserSettings());

        host = std::make_unique<AudioHost>();
        std::unique_ptr<juce::XmlElement> deviceState;
        if (auto* settings = props.getUserSettings())
        {
            deviceState = settings->getXmlValue ("audioDevice");
            host->midiBaseNote = settings->getIntValue ("midiBaseNote", 36);
            host->midiChannel = settings->getIntValue ("midiChannel", 0);
        }
        host->start (deviceState.get());

        controller = std::make_unique<Controller> (*host);
        if (auto* settings = props.getUserSettings(); settings != nullptr && settings->getIntValue ("samplingSource", 0) == 1)
            controller->setSamplingSource (1);
        window = std::make_unique<MainWindow> (*controller, props);

        const auto arg = commandLine.unquoted().trim();
        if (arg.isNotEmpty() && juce::File::isAbsolutePath (arg) && juce::File (arg).existsAsFile())
            controller->openProject (juce::File (arg));
    }

    void shutdown() override
    {
        if (host == nullptr) // command-line render: nothing was started
            return;

        if (auto* settings = props.getUserSettings())
        {
            if (auto state = host->deviceManager().createStateXml())
                settings->setValue ("audioDevice", state.get());
            settings->setValue ("midiBaseNote", host->midiBaseNote.load());
            settings->setValue ("midiChannel", host->midiChannel.load());
            settings->setValue ("samplingSource", controller->samplingSource());
        }
        window.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        AppFolders::attachSettings (nullptr);
        controller.reset();
        host.reset();
        props.closeFiles();
    }

    void systemRequestedQuit() override
    {
        if (window != nullptr)
            window->confirmDiscard ([] { juce::JUCEApplication::quit(); });
        else
            quit();
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        const auto arg = commandLine.unquoted().trim();
        if (controller != nullptr && juce::File::isAbsolutePath (arg) && juce::File (arg).existsAsFile())
            controller->openProject (juce::File (arg));
    }

private:
    RkLookAndFeel lookAndFeel; // must outlive every component
    juce::ApplicationProperties props;
    std::unique_ptr<AudioHost> host;
    std::unique_ptr<Controller> controller;
    std::unique_ptr<MainWindow> window;
};

} // namespace rk

START_JUCE_APPLICATION (rk::Application)

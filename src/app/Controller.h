// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "AudioHost.h"
#include "Project.h"
#include "core/Firmware.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace rk
{
/** Connects the front-panel firmware to the desktop: file dialogs, audio import, MIDI
    settings and the window's "unsaved" marker. Message thread only. */
class Controller : private juce::Timer, private Firmware::Host
{
public:
    explicit Controller (AudioHost& host);
    ~Controller() override;

    static constexpr int kLcdColumns = Firmware::kLcdColumns;

    // --- Panel ------------------------------------------------------------------------
    void buttonDown (const juce::String& id)
    {
        if (id == "mixer")
        {
            if (onOpenMixer)
                onOpenMixer();
            return;
        }
        fw.setTime (nowMs());
        fw.buttonDown (id.toStdString());
    }
    void buttonUp (const juce::String& id)
    {
        if (id == "mixer")
            return;
        fw.setTime (nowMs());
        fw.buttonUp (id.toStdString());
    }
    void padDown (int padInBank, int velocity) { fw.setTime (nowMs()); fw.padDown (padInBank, velocity); }
    void padUp (int padInBank) { fw.padUp (padInBank); }
    float faderValue (int index) const { return fw.faderValue (index); }
    void setFader (int index, float value) { fw.setTime (nowMs()); fw.setFader (index, value); }
    float knobValue (const juce::String& id) const { return fw.knobValue (id.toStdString()); }
    void setKnob (const juce::String& id, float value) { fw.setTime (nowMs()); fw.setKnob (id.toStdString(), value); }
    bool isLedOn (const juce::String& id) const { return fw.ledOn (id.toStdString()); }
    float ledFlash (const juce::String& id) const { return fw.ledFlash (id.toStdString()); }
    juce::String lcdLine (int line) const { return juce::String (fw.lcdLine (line)); }

    // --- Project / files --------------------------------------------------------------
    void newProject();
    void openProject();
    void openProject (const juce::File& file);
    void saveProject (bool saveAs);
    void chooseSoundForPad (int pad);
    void importSound (int pad, const juce::File& file);
    void exportPadSound (int pad);
    void clearPad (int pad) { fw.clearSound (pad); }
    bool hasUnsavedChanges() const noexcept { return dirty; }
    juce::File currentFile() const { return projectFile; }

    int currentBank() const noexcept { return fw.currentBank(); }
    void setBank (int b) { fw.setBank (b); }
    int selectedPad() const noexcept { return fw.selectedPad(); }
    void selectPad (int pad) { fw.selectPad (pad); }
    int currentSegment() const noexcept { return fw.currentSegment(); }
    void setSegment (int s) { fw.selectSegment (s); }
    void sequenceEdited() { fw.sequenceEdited(); }
    void auditionPad (int pad) { fw.auditionPad (pad); }

    ProjectState& project() noexcept { return fw.project(); }
    Engine& engine() const noexcept { return host.engine(); }
    AudioHost& audioHost() noexcept { return host; }
    Firmware& firmware() noexcept { return fw; }
    int samplingSource() const noexcept { return fw.inputSource(); }
    /** How audio files are converted for the pads (filter, gain, length). */
    SamplingOptions samplingOptions() const;
    void setSamplingSource (int source) { fw.setTime (nowMs()); fw.setInputSource (source); }

    // Hooks the window provides.
    std::function<void()> onOpenStepEditor;
    std::function<void()> onOpenMixer;
    std::function<void()> onShowAudioSettings;
    std::function<void()> onStateChanged;   ///< title / dirty flag changed

private:
    void timerCallback() override;

    // Firmware::Host
    void requestFile (DiskAction action) override;
    void openStepEditor() override;
    void midiSettingsChanged (int channel, int baseNote) override;
    bool selectInputSource (int source, std::string& error) override;
    void projectChanged() override;

    static uint32_t nowMs() { return juce::Time::getMillisecondCounter(); }
    void setClean (const juce::File& file);
    void writeFile (DiskAction action, juce::File file);
    void readFile (DiskAction action, const juce::File& file);
    juce::File defaultFolder (DiskAction action) const;

    AudioHost& host;
    Firmware fw;
    juce::File projectFile;
    bool dirty = false;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Controller)
};

} // namespace rk

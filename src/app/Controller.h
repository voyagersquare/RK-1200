// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "AudioHost.h"
#include "Project.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace rk
{
/** The front-panel "firmware": turns button presses, pads, faders and knobs into engine
    commands, keeps the project state, and produces the LCD text. Message thread only. */
class Controller : private juce::Timer
{
public:
    explicit Controller (AudioHost& host);
    ~Controller() override;

    static constexpr int kLcdColumns = 16;

    // --- Panel input ------------------------------------------------------------------
    void buttonDown (const juce::String& id);
    void buttonUp (const juce::String& id);
    void padDown (int padInBank, int velocity);
    void padUp (int padInBank);

    enum class FaderMode { Mix, Tune, Decay };
    FaderMode faderMode() const noexcept { return faders; }
    float faderValue (int index) const;
    void setFader (int index, float value);

    float knobValue (const juce::String& id) const;
    void setKnob (const juce::String& id, float value);

    bool isLedOn (const juce::String& id) const;
    juce::String lcdLine (int line) const;

    // --- Project / files --------------------------------------------------------------
    void newProject();
    void openProject();
    void openProject (const juce::File& file);
    void saveProject (bool saveAs);
    void chooseSoundForPad (int pad);
    void importSound (int pad, const juce::File& file);
    void exportPadSound (int pad);
    void clearPad (int pad);
    bool hasUnsavedChanges() const noexcept { return dirty; }
    juce::File currentFile() const { return projectFile; }

    int currentBank() const noexcept { return bank; }
    void setBank (int newBank) { bank = juce::jlimit (0, kNumBanks - 1, newBank); selected = bank * kPadsPerBank + padChannel (selected); }
    int selectedPad() const noexcept { return selected; }
    void selectPad (int pad);
    int currentSegment() const noexcept { return segment; }
    void setSegment (int s) { selectSegment (s); }
    void sequenceEdited() { markDirty(); }
    void auditionPad (int pad);

    ProjectState& project() noexcept { return state; }
    Engine& engine() const noexcept { return host.engine(); }
    AudioHost& audioHost() noexcept { return host; }

    /** Re-sends the complete project state to the engine (after a device restart etc.). */
    void resyncEngine();

    SamplingOptions samplingOptions() const;
    bool inputFilterEnabled() const noexcept { return inputFilter; }

    // Hooks the window provides.
    std::function<void()> onOpenStepEditor;
    std::function<void()> onShowAudioSettings;
    std::function<void()> onStateChanged;   ///< title / dirty flag changed

private:
    enum class Mode
    {
        Idle, Tempo, Setup, Disk, Sync, Sample, SegmentLength, TimeSignature, Copy, Erase,
        SongInsert, SongRepeat, MidiParams, SelectSegment
    };

    void timerCallback() override;

    bool post (const Command& c);
    void pushPad (int pad);
    void pushChannel (int channel);
    void pushSample (int pad);
    void releaseRetiredSamples();
    void markDirty();

    void enterMode (Mode m, const juce::String& line1, const juce::String& line2 = {});
    void leaveMode();
    void message (const juce::String& line1, const juce::String& line2 = {}, int ms = 1400);
    void keypadDigit (int digit);
    void enter();
    void arrow (int direction);
    void handleSegmentButton (const juce::String& id);
    void handleSongButton (const juce::String& id);
    void setTempo (double bpm);
    void tapTempo();
    void selectSegment (int segment);
    int keypadNumber() const { return keypad.isEmpty() ? -1 : keypad.getIntValue(); }
    juce::String idleLine (int line) const;
    juce::String padName (int pad) const;

    template <typename Fn>
    void editSegment (Fn&& fn)
    {
        auto& store = engine().sequences();
        ScopedSpinLock sl (store.lock);
        fn (store.segments[(size_t) segment]);
        markDirty();
    }

    AudioHost& host;
    ProjectState state;
    juce::File projectFile;
    bool dirty = false;

    std::vector<std::pair<uint64_t, SamplePtr>> retired;
    bool needsResync = false;

    // Panel state
    Mode mode = Mode::Idle;
    juce::String modeLine1, modeLine2, keypad;
    juce::String msgLine1, msgLine2;
    juce::uint32 msgUntil = 0;
    bool songMode = false;
    int bank = 0, selected = 0, segment = 0;
    FaderMode faders = FaderMode::Mix;
    bool dynamicPads = false;
    bool inputFilter = true;
    float inputGainDb = 0.0f;
    bool midiSync = false;
    std::array<double, 4> taps {};
    int numTaps = 0;
    int copySource = 0;

    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Controller)
};

} // namespace rk

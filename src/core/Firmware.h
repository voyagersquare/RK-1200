// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Engine.h"
#include "ProjectState.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace rk
{
/** Disk operations the firmware asks the host (the desktop app) to carry out. */
enum class DiskAction
{
    SaveSequences,     ///< Disk 1
    SaveSounds,        ///< Disk 2
    LoadSequences,     ///< Disk 3
    LoadSegment,       ///< Disk 4
    LoadSounds,        ///< Disk 5
    LoadSound,         ///< Disk 6
    CatalogSequences,  ///< Disk 7
    CatalogSounds,     ///< Disk 8
    LoadAll,           ///< Disk 0
    SaveAll,
    ImportSample       ///< Sample menu: load an audio file into the target pad
};

/** The contents of a file the host has read for a Disk operation. */
struct LoadedFile
{
    std::string name;
    bool hasSounds = false, hasSequences = false;
    ProjectState state;
    std::unique_ptr<SequenceStore> sequences = SequenceStore::create();
};

/** The front panel "operating system": every button, pad, fader, knob, LED and the LCD.
    Plain C++ so it can be driven and checked by tests; the app only forwards input,
    draws the outputs, and performs file operations through Host. Message thread only. */
class Firmware
{
public:
    static constexpr int kLcdColumns = 16;

    struct Host
    {
        virtual ~Host() = default;
        /** Show a file dialog for `action`; later call fileLoaded / fileSaved / fileFailed
            (or sampleImported for ImportSample), or nothing if the user cancels. */
        virtual void requestFile (DiskAction action) = 0;
        virtual void openStepEditor() {}
        virtual void midiSettingsChanged (int channel, int baseNote) { (void) channel; (void) baseNote; }
        /** Project content changed (for the "unsaved" marker). */
        virtual void projectChanged() {}
        /** Select the sampling source: 0 = audio interface input, 1 = the computer's own
            playback. Return false (and set `error`) if it is not available. */
        virtual bool selectInputSource (int source, std::string& error)
        {
            if (source != 0)
                error = "Not available";
            return source == 0;
        }
    };

    enum class FaderMode { Mix, TuneDecay, Multi, Truncate, Loop, Off };

    Firmware (Engine& engine, Host& host);

    // --- Panel input ------------------------------------------------------------------
    void buttonDown (const std::string& id);
    void buttonUp (const std::string& id);
    void padDown (int padInBank, int velocity);
    void padUp (int padInBank);
    float faderValue (int index) const;
    void setFader (int index, float value);
    float knobValue (const std::string& id) const;
    void setKnob (const std::string& id, float value);

    // --- Panel output -----------------------------------------------------------------
    std::string lcdLine (int line) const;
    bool ledOn (const std::string& id) const;
    /** 0…1: an extra bright flash on top of a lit LED (Run/Stop at the start of each pass). */
    float ledFlash (const std::string& id) const;
    FaderMode faderMode() const noexcept { return faders; }

    /** Call regularly (about 20×/s) with a millisecond clock. */
    void tick (uint32_t nowMs);
    void setTime (uint32_t nowMs) noexcept { now = nowMs; }

    // --- Results of host operations ---------------------------------------------------
    void fileLoaded (DiskAction action, std::unique_ptr<LoadedFile> file);
    void fileSaved (DiskAction action, const std::string& name);
    void fileFailed (const std::string& message);
    void sampleImported (int pad, SamplePtr sample);

    // --- Project ----------------------------------------------------------------------
    ProjectState& project() noexcept { return state; }
    const ProjectState& project() const noexcept { return state; }
    Engine& engine() noexcept { return eng; }

    /** Replaces everything (File > New uses a default-constructed state). */
    void loadProject (ProjectState newState, const SequenceStore* sequences);
    void replaceSample (int pad, SamplePtr sample);
    void clearSound (int pad);
    /** Sets a pad's tuning (semitones, clamped to the hardware's range). */
    void setPadTune (int pad, float semitones);

    /** The outboard console (mixer window). */
    float mixerParam (int id) const noexcept { return id >= 0 && id < kNumMixerParams ? state.mixer[(size_t) id] : 0.0f; }
    void setMixerParam (int id, float value);
    void resyncEngine();
    void message (const std::string& line1, const std::string& line2 = {}, int ms = 1400);

    int currentBank() const noexcept { return bank; }
    void setBank (int b);
    int selectedPad() const noexcept { return selected; }
    void selectPad (int pad);
    int currentSegment() const noexcept { return segment; }
    void selectSegment (int s);
    int currentSong() const noexcept { return song; }
    bool inSongMode() const noexcept { return songMode; }
    void auditionPad (int pad);
    void sequenceEdited() { changed(); }
    bool menuActive() const noexcept { return prompt.kind != Prompt::Kind::None; }
    int midiChannel() const noexcept { return midiCh; }
    int midiBaseNote() const noexcept { return midiBase; }
    void setMidiSettings (int channel, int baseNote);
    /** Plays a sound through the engine's preview voice (nullptr stops). The firmware keeps
        it alive until the engine no longer needs it. */
    void previewSample (SamplePtr sample, float tuneSemitones = 0.0f);

    /** 0 = audio interface input, 1 = computer audio. Returns false if unavailable. */
    bool setInputSource (int source);
    int inputSource() const noexcept { return inSource; }

private:
    enum class Menu { None, Setup, Disk, Sync, Sample, Tempo, Programming };

    struct Prompt
    {
        enum class Kind { None, Number, YesNo, Pad, Choice, Screen };
        Kind kind = Kind::None;
        Menu menu = Menu::None;
        std::string title;
        std::function<std::string()> line1, line2;

        // Number
        int maxDigits = 2, minValue = 0, maxValue = 99;
        bool autoCommit = false; ///< commit as soon as maxDigits are typed
        std::string prefix;      ///< shown before the typed digits
        std::function<void (int)> onNumber;

        // Choice
        std::vector<std::string> choices;
        int choice = 0;
        bool liveChoice = false; ///< apply while scrolling
        std::function<void (int)> onChoice;

        std::function<void (bool)> onYesNo;
        std::function<void (int)> onPad;     ///< absolute pad index
        std::function<void (int)> onArrow;   ///< -1 / +1
        std::function<void()> onEnter;       ///< Screen
        std::function<void (int)> onDigit;   ///< Screen
    };

    struct Multi
    {
        bool active = false;
        bool pitch = true; ///< multi pitch, otherwise multi level
        int source = 0;
        std::array<float, kPadsPerBank> tune {};
        std::array<float, kPadsPerBank> level {};
    };

    // Plumbing
    bool post (const Command& c);
    void postSimple (Command::Type t, float value = 0.0f, int index = 0);
    void pushPad (int pad);
    void pushChannel (int ch);
    void pushSample (int pad);
    void changed();
    bool playing() const { return eng.status().playing.load(); }

    // Prompts
    void open (Prompt p);
    void close();
    Prompt numberPrompt (Menu m, std::string title, std::string prefix, int digits, int lo, int hi, std::function<void (int)> fn);
    Prompt choicePrompt (Menu m, std::string title, std::vector<std::string> choices, int current, std::function<void (int)> fn, bool live = false);
    Prompt yesNoPrompt (Menu m, std::string title, std::string question, std::function<void (bool)> fn);
    Prompt padPrompt (Menu m, std::string title, std::string text, std::function<void (int)> fn);
    void promptDigit (int d);
    void promptEnter();
    void promptArrow (int dir);

    // Menus
    void openSetup();
    void runSetup (int fn);
    void openSpecial();
    void openDisk();
    void runDisk (int fn);
    void openSync();
    void openSample();
    void runSample (int fn);
    void openMeter (const std::string& title, bool thresholdEdit);
    void startSampling (bool force);
    void finishSampling();
    void openSmpte();
    void openSmpteMonitor();
    std::string vuBar (bool withThreshold) const;
    float inputDb() const;
    void openTempo();
    void openMidiParams();
    void openTruncate (int pad);
    void openLoop (int pad);
    void openStepProgram();
    void openCatalog (DiskAction action, std::shared_ptr<LoadedFile> file);

    // Programming section
    void segmentButton (const std::string& id);
    void songButton (const std::string& id);
    void insertSongStep (const SongStep& s);
    void copySegment (int from, int to, bool append);
    void idleDigit (int d);
    void idleArrow (int dir);
    void idleEnter();

    // Helpers
    void setTempo (double bpm);
    void tapTempo();
    void startMulti (bool pitch, int source);
    int absolutePad (int padInBank) const { return bank * kPadsPerBank + padInBank; }
    std::string padLabel (int pad) const;
    std::string padName (int pad) const;
    std::string idleLine (int line) const;
    std::string segmentPosition() const;
    std::string progressLine() const;
    double padSeconds (int pad) const;
    uint32_t padLength (int pad) const;
    void stopRepeat();
    void applyMix (int mix);

    Engine& eng;
    Host& host;
    ProjectState state;
    uint32_t now = 0;

    std::vector<std::pair<uint64_t, SamplePtr>> retired;
    SamplePtr previewing;
    bool needsResync = false;

    Prompt prompt;
    std::string typed;
    std::string msg1, msg2;
    uint32_t msgUntil = 0;

    bool songMode = false;
    int bank = 0, selected = 0, segment = 0, song = 0, songCursor = 0;
    FaderMode faders = FaderMode::Mix, fadersBeforeEdit = FaderMode::Mix;
    bool fadersControlDecay = false; ///< Set-up 18
    Multi multi;
    int editPad = 0;                 ///< pad being truncated / looped
    /** Set-up, Sample, Disk and Sync stay open between functions, as on the hardware: when a
        function ends the LCD returns to that menu's prompt until the menu button is pressed again. */
    Menu stickyMenu = Menu::None;
    void exitMenu();
    void reopenMenu (Menu m);
    std::array<float, kNumChannels> offFaders {}; ///< fader caps while no fader mode is lit
    /** "1▮2▮3▮…": every channel with a bar as high as its fader (custom LCD characters 1–7). */
    std::string channelBars() const;
    std::string faderModeName() const;
    int seenLoopStarts = 0;
    uint32_t loopFlashAt = 0;        ///< when the current pass began (ms), 0 = none
    /** Truncate: faders 1/2 = start coarse/fine, 3/4 = end coarse/fine. Loop: 1/2 = loop
        point coarse/fine. Positions 0…1; a fine fader at 0.5 adds nothing. */
    std::array<float, 4> editFaders {};
    uint32_t fineSpan (uint32_t length) const noexcept;
    uint32_t coarseFine (float coarse, float fine, uint32_t length) const noexcept;
    void syncEditFaders();
    int stepCursor = 0;              ///< Step Program position (ticks)
    bool stepProgram = false;
    bool eraseMode = false;
    int erasingPad = -1;

    std::set<int> heldPads;
    int lastHeldPad = -1;
    bool tapHeld = false;
    int repeatingPad = -1;
    bool recordArmed = false;
    bool wasPlaying = false;
    int seenMixChanges = 0;
    int sampleTarget = 0;            ///< Sample 2: Assign Voice
    int midiCh = 0, midiBase = 36;
    SyncMode syncMode = SyncMode::Internal;
    int inSource = 0;

    std::array<double, 4> taps {};
    int numTaps = 0;
};

} // namespace rk

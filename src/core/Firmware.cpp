// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Firmware.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace rk
{
namespace
{
std::string fmt (const char* f, ...)
{
    char buf[128];
    va_list args;
    va_start (args, f);
    std::vsnprintf (buf, sizeof (buf), f, args);
    va_end (args);
    return buf;
}

std::string fit (std::string s)
{
    s.resize (Firmware::kLcdColumns, ' ');
    return s;
}

std::string leftRight (const std::string& left, const std::string& right)
{
    const int room = Firmware::kLcdColumns - (int) right.size();
    std::string l = left.substr (0, (size_t) std::max (0, room - 1));
    l.resize ((size_t) std::max (0, room), ' ');
    return fit (l + right);
}

const std::vector<std::string> kMetronomeNames { "Off", "1/4", "1/8", "1/8T", "1/16", "1/16T" };
const std::vector<int> kMetronomeTicks { 0, kPpqn, kPpqn / 2, kPpqn / 3, kPpqn / 4, kPpqn / 6 };

// At most 13 characters so "NN Name" fits the 16-column display.
const char* const kSetupNames[] = {
    "Multi Pitch", "Multi Level", "Exit Multi", "Dynamic Btns", "Define Mix", "Select Mix",
    "Channel Asgn", "Decay/Tune", "Loop/Truncate", "Delete Sound", "1st Song Step",
    "MIDI Params", "Special"
};

constexpr uint32_t kLoopBlinkMs = 70;   ///< Run/Stop LED dark at the start of a pass
constexpr uint32_t kLoopFlashMs = 380;  ///< then flashing bright

const std::vector<std::string> kSpecialNames {
    "1 Clear All Mem", "2 Clear Seqs", "3 Clear Sounds", "4 Copy Sound", "5 Swap Sounds",
    "6 Reverse Sound", "7 Input Filter", "8 Memory Status", "9 Count-In"
};

const std::vector<std::string> kDiskNames {
    "0 Load All", "1 Save Seqs", "2 Save Sounds", "3 Load Seqs", "4 Load Segment",
    "5 Load Sounds", "6 Load Sound #", "7 Catalog Seqs", "8 Catalog Snds", "9 Format Disk"
};

const std::vector<std::string> kSampleNames {
    "1 VU Mode", "2 Assign Voice", "3 Level", "4 Threshold Set", "5 Sample Length",
    "6 Re-Sample", "7 Arm Sampling", "8 Load File", "9 Force Sampling"
};
} // namespace

Firmware::Firmware (Engine& e, Host& h) : eng (e), host (h)
{
    resyncEngine();
}

// ---------------------------------------------------------------------------
// Engine plumbing
// ---------------------------------------------------------------------------

bool Firmware::post (const Command& c)
{
    if (eng.postFromUi (c))
        return true;
    needsResync = true;
    return false;
}

void Firmware::postSimple (Command::Type t, float value, int index)
{
    Command c;
    c.type = t;
    c.value = value;
    c.index = index;
    post (c);
}

void Firmware::pushPad (int pad)
{
    Command c;
    c.type = Command::Type::SetPadParams;
    c.index = pad;
    c.pad = state.pads[(size_t) pad].params;
    post (c);
}

void Firmware::pushChannel (int ch)
{
    Command c;
    c.type = Command::Type::SetChannel;
    c.index = ch;
    c.channel = state.channels[(size_t) ch];
    post (c);
}

void Firmware::pushSample (int pad)
{
    Command c;
    c.type = Command::Type::SetSample;
    c.index = pad;
    c.sample = state.pads[(size_t) pad].sample.get();
    post (c);
}

void Firmware::resyncEngine()
{
    needsResync = false;
    for (int p = 0; p < kNumPads; ++p)
    {
        pushSample (p);
        pushPad (p);
    }
    for (int ch = 0; ch < kNumChannels; ++ch)
        pushChannel (ch);

    postSimple (Command::Type::SetTempo, (float) state.tempo);
    postSimple (Command::Type::SetMasterVolume, state.masterVolume);
    postSimple (Command::Type::SetMetronomeVolume, state.metronomeVolume);
    postSimple (Command::Type::SetMetronome, state.metronome ? 1.0f : 0.0f, state.metronomeTicks);
    postSimple (Command::Type::SetCountIn, 0.0f, state.countInBars);
    postSimple (Command::Type::SelectSegment, 0.0f, segment);
    postSimple (Command::Type::SelectSong, 0.0f, song);
    postSimple (Command::Type::SetPlayMode, 0.0f, (int) (songMode ? PlayMode::Song : PlayMode::Segment));
    postSimple (Command::Type::SetInputGain, state.inputGainDb);
    postSimple (Command::Type::SetThreshold, state.thresholdDb);
    for (int i = 0; i < kNumMixerParams; ++i)
        eng.setMixerParam (i, state.mixer[(size_t) i]);

    for (auto& r : retired)
        r.first = eng.uiCommandsPosted();
}

void Firmware::replaceSample (int pad, SamplePtr sample)
{
    auto& slot = state.pads[(size_t) pad];
    if (slot.sample != nullptr)
        retired.emplace_back (0, slot.sample);
    slot.sample = std::move (sample);
    pushSample (pad);
    for (auto& r : retired)
        if (r.first == 0)
            r.first = eng.uiCommandsPosted();
    changed();
}

void Firmware::previewSample (SamplePtr sample, float tuneSemitones)
{
    if (previewing != nullptr)
        retired.emplace_back (0, previewing);
    previewing = std::move (sample);
    Command c;
    c.type = Command::Type::PreviewSample;
    c.sample = previewing.get();
    c.value = tuneSemitones;
    post (c);
    for (auto& r : retired)
        if (r.first == 0)
            r.first = eng.uiCommandsPosted();
}

void Firmware::setPadTune (int pad, float semitones)
{
    if (pad < 0 || pad >= kNumPads)
        return;
    state.pads[(size_t) pad].params.tune = std::clamp (semitones, kMinTune, kMaxTune);
    pushPad (pad);
    changed();
}

void Firmware::clearSound (int pad)
{
    replaceSample (pad, nullptr);
    state.pads[(size_t) pad].params = PadParams {};
    pushPad (pad);
}

void Firmware::setMixerParam (int id, float value)
{
    if (id < 0 || id >= kNumMixerParams || state.mixer[(size_t) id] == value)
        return;
    state.mixer[(size_t) id] = value;
    eng.setMixerParam (id, value);
    changed();
}

void Firmware::loadProject (ProjectState newState, const SequenceStore* sequences)
{
    postSimple (Command::Type::Stop);
    for (auto& p : state.pads)
        if (p.sample != nullptr)
            retired.emplace_back (0, p.sample);

    state = std::move (newState);
    {
        auto& store = eng.sequences();
        auto fresh = SequenceStore::create();
        ScopedSpinLock sl (store.lock);
        store.copyFrom (sequences != nullptr ? *sequences : *fresh);
    }

    close();
    segment = song = songCursor = 0;
    multi = {};
    faders = FaderMode::Mix;
    recordArmed = false;
    postSimple (Command::Type::SetRecord, 0.0f);
    resyncEngine();
}

float Firmware::ledFlash (const std::string& id) const
{
    if (id != "runStopLed" || loopFlashAt == 0 || ! eng.status().playing.load())
        return 0.0f;
    const auto t = now - loopFlashAt;
    if (t < kLoopBlinkMs || t >= kLoopBlinkMs + kLoopFlashMs)
        return 0.0f;
    const float x = 1.0f - (float) (t - kLoopBlinkMs) / (float) kLoopFlashMs;
    return x * x; // bright at once, then fading
}

void Firmware::tick (uint32_t nowMs)
{
    now = nowMs;

    if (const int starts = eng.status().loopStarts.load (std::memory_order_relaxed); starts != seenLoopStarts)
    {
        seenLoopStarts = starts;
        loopFlashAt = now == 0 ? 1 : now;
    }

    if (needsResync)
        resyncEngine();

    if (! needsResync)
    {
        const auto processed = eng.status().uiCommandsProcessed.load (std::memory_order_acquire);
        retired.erase (std::remove_if (retired.begin(), retired.end(),
                                       [processed] (const auto& r) { return r.first <= processed; }),
                       retired.end());
    }

    // A song Mix Change moved the channel levels: make the faders follow.
    const int mixChanges = eng.status().mixChanges.load (std::memory_order_acquire);
    if (mixChanges != seenMixChanges)
    {
        seenMixChanges = mixChanges;
        const int m = eng.status().currentMix.load();
        if (m >= 0 && m < kNumMixes)
        {
            ScopedSpinLock sl (eng.sequences().lock);
            for (int ch = 0; ch < kNumChannels; ++ch)
                state.channels[(size_t) ch].volume = eng.sequences().mixes[(size_t) m].volume[(size_t) ch];
        }
    }

    if (eng.status().samplerState.load() == (int) SamplerState::Done)
        finishSampling();

    // The engine disarms recording when a song ends.
    const bool isPlaying = playing();
    if (wasPlaying && ! isPlaying)
        recordArmed = eng.status().recording.load();
    wasPlaying = isPlaying;
}

void Firmware::changed()
{
    host.projectChanged();
}

void Firmware::message (const std::string& line1, const std::string& line2, int ms)
{
    msg1 = line1;
    msg2 = line2;
    msgUntil = now + (uint32_t) ms;
}

bool Firmware::setInputSource (int source)
{
    std::string error;
    if (! host.selectInputSource (source, error))
    {
        message (source == 1 ? "PC Audio" : "Input", error.empty() ? std::string ("Not available") : error.substr (0, 16), 2200);
        return false;
    }
    inSource = source;
    message ("Sampling Source", source == 1 ? "Computer Audio" : "Audio Input", 1200);
    return true;
}

void Firmware::setMidiSettings (int channel, int baseNote)
{
    midiCh = std::clamp (channel, 0, 16);
    midiBase = std::clamp (baseNote, 0, 127 - kNumPads + 1);
    host.midiSettingsChanged (midiCh, midiBase);
}

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------

std::string Firmware::padLabel (int pad) const
{
    return fmt ("%c%d", 'A' + padBank (pad), padChannel (pad) + 1);
}

std::string Firmware::padName (int pad) const
{
    const auto& s = state.pads[(size_t) pad].sample;
    return padLabel (pad) + " " + (s != nullptr ? s->name : std::string ("(empty)"));
}

uint32_t Firmware::padLength (int pad) const
{
    const auto& s = state.pads[(size_t) pad].sample;
    return s != nullptr ? (uint32_t) s->size() : 0u;
}

double Firmware::padSeconds (int pad) const
{
    return padLength (pad) / kNativeSampleRate;
}

std::string Firmware::segmentPosition() const
{
    const auto& st = eng.status();
    int beats = 4;
    {
        ScopedSpinLock sl (eng.sequences().lock);
        beats = eng.sequences().segments[(size_t) st.segment.load()].beatsPerBar;
    }
    const int t = st.tick.load();
    return fmt ("Bar %02d.%d", t / (beats * kPpqn) + 1, (t / kPpqn) % beats + 1);
}

std::string Firmware::progressLine() const
{
    // A line across the LCD as long as the segment (4 cells per bar, at most the whole
    // display), filled up to the playhead, with a tick where each bar starts. The cells use
    // the custom characters 0x10–0x15 (fill 0–5 columns) and 0x18–0x1D (same, with a tick).
    const auto& st = eng.status();
    int bars = 2, len = 1;
    {
        ScopedSpinLock sl (eng.sequences().lock);
        const auto& seg = eng.sequences().segments[(size_t) std::clamp (st.segment.load(), 0, kNumSegments - 1)];
        bars = seg.bars;
        len = std::max (1, seg.lengthTicks());
    }
    const int cells = std::clamp (bars * 4, 4, kLcdColumns);
    const int dots = cells * 5;
    const int filled = std::clamp ((int) ((double) st.tick.load() / len * dots) + 1, 0, dots);

    std::vector<bool> barStart ((size_t) cells, false);
    if (bars <= kLcdColumns)
        for (int b = 0; b < bars; ++b)
            barStart[(size_t) std::min (cells - 1, (int) std::lround ((double) b * cells / bars))] = true;

    std::string s;
    for (int c = 0; c < cells; ++c)
    {
        const int k = std::clamp (filled - c * 5, 0, 5);
        s += (char) ((barStart[(size_t) c] ? 0x18 : 0x10) + k);
    }
    s.resize (kLcdColumns, ' ');
    return s;
}

std::string Firmware::idleLine (int line) const
{
    const auto& st = eng.status();
    const bool isPlaying = st.playing.load();
    const float tempo = isPlaying ? st.tempo.load() : (float) state.tempo;
    const std::string rec = st.recording.load() || recordArmed ? "Rec" : "";

    if (songMode)
    {
        int length = 0;
        std::string step;
        {
            ScopedSpinLock sl (eng.sequences().lock);
            const auto& s = eng.sequences().songs[(size_t) song];
            length = s.length;
            step = songCursor < s.length ? describe (s.steps[(size_t) songCursor]) : std::string ("-- End --");
        }

        if (line == 0)
        {
            if (isPlaying)
                return leftRight (fmt ("Song %02d", st.song.load()), fmt ("Step %02d", st.songStep.load() + 1));
            return leftRight (fmt ("Song %02d", song), fmt ("St %02d/%02d", songCursor + 1, length));
        }

        if (isPlaying)
        {
            if (st.waitingForTrigger.load())
                return fit ("Waiting: Tap");
            if (st.recording.load())
                return progressLine();
            return leftRight (fmt ("Seg %02d ", st.segment.load()) + segmentPosition().substr (4), rec);
        }
        return leftRight (step, rec);
    }

    if (const int beat = st.countInBeat.load(); isPlaying && beat > 0)
    {
        const int beats = std::max (1, st.countInBeats.load());
        if (line == 0)
            return leftRight ("Count-In", fmt ("%d/%d", beat, beats));
        // "1 2 3 4": the beats counted so far, the rest as dots (the last bar only, up to 8 beats).
        const int perBar = std::min (8, std::max (1, beats / std::max (1, state.countInBars)));
        const int inBar = (beat - 1) % perBar + 1;
        std::string s;
        for (int i = 1; i <= perBar; ++i)
            s += (i <= inBar ? std::to_string (i) : std::string (".")) + (i < perBar ? " " : "");
        return fit (s);
    }

    if (line == 0 && isPlaying && st.recording.load())
        return leftRight (fmt ("Rec %02d", st.segment.load()), segmentPosition());

    if (line == 0)
    {
        std::string tempoText = fmt ("%.1f", tempo);
        if (syncMode == SyncMode::MidiClock)
            tempoText = st.externalTempo.load() > 0.0f ? fmt ("m%.1f", st.externalTempo.load()) : "MIDI";
        else if (syncMode == SyncMode::Click)
            tempoText = st.syncTempo.load() > 0.0f ? fmt ("c%.1f", st.syncTempo.load()) : "Click";
        else if (syncMode == SyncMode::Smpte)
            tempoText = "SMPTE";
        return leftRight (fmt ("Segment %02d", isPlaying ? st.segment.load() : segment), tempoText);
    }

    if (isPlaying)
        return st.recording.load() ? progressLine() : leftRight (segmentPosition(), rec);
    return leftRight (padName (selected), rec);
}

std::string Firmware::lcdLine (int line) const
{
    if (now < msgUntil)
        return fit (line == 0 ? msg1 : msg2);

    if (prompt.kind == Prompt::Kind::None)
        return idleLine (line);

    if (line == 0)
        return fit (prompt.line1 ? prompt.line1() : prompt.title);

    switch (prompt.kind)
    {
        case Prompt::Kind::Number:
            if (! typed.empty())
                return fit (prompt.prefix + typed + "_");
            return fit (prompt.line2 ? prompt.line2() : prompt.prefix + "_");
        case Prompt::Kind::Choice:
            return fit (prompt.choices.empty() ? std::string() : prompt.choices[(size_t) prompt.choice]);
        case Prompt::Kind::YesNo:
            return fit (prompt.line2 ? prompt.line2() : std::string ("9=Yes 7=No"));
        case Prompt::Kind::Pad:
        case Prompt::Kind::Screen:
            return fit (prompt.line2 ? prompt.line2() : std::string());
        case Prompt::Kind::None:
            break;
    }
    return fit ({});
}

bool Firmware::ledOn (const std::string& id) const
{
    const auto& st = eng.status();
    const bool blink = (now / 300) % 2 == 0;

    if (id == "setupLed")      return prompt.menu == Menu::Setup;
    if (id == "diskLed")       return prompt.menu == Menu::Disk;
    if (id == "syncLed")       return prompt.menu == Menu::Sync;
    if (id == "sampleLed")     return prompt.menu == Menu::Sample;
    if (id == "songLed")       return songMode;
    if (id == "segmentLed")    return ! songMode;
    if (id == "tuneDecayLed")  return faders == FaderMode::TuneDecay || faders == FaderMode::Truncate || faders == FaderMode::Loop;
    if (id == "mixLed")        return faders == FaderMode::Mix;
    if (id == "multiLed")      return multi.active && (faders == FaderMode::Multi || (blink && faders != FaderMode::Off));
    if (id == "bankALed")      return bank == 0;
    if (id == "bankBLed")      return bank == 1;
    if (id == "bankCLed")      return bank == 2;
    if (id == "bankDLed")      return bank == 3;
    if (id == "runStopLed")
    {
        // A new pass of the loop: the LED blinks off for a moment, then flashes (ledFlash).
        if (loopFlashAt != 0 && now - loopFlashAt < kLoopBlinkMs)
            return false;
        return st.playing.load() && ! (st.waitingForTrigger.load() && ! blink);
    }
    if (id == "recordLed")
    {
        const bool armed = st.recording.load() || recordArmed;
        return armed && (st.playing.load() || blink);
    }
    return false;
}

// ---------------------------------------------------------------------------
// Prompts
// ---------------------------------------------------------------------------

void Firmware::open (Prompt p)
{
    if (stepProgram)
        stepProgram = false;
    if (eraseMode)
    {
        eraseMode = false;
        if (erasingPad >= 0)
            postSimple (Command::Type::EraseHold, 0.0f, -1);
        erasingPad = -1;
    }
    if (faders == FaderMode::Truncate || faders == FaderMode::Loop)
        faders = fadersBeforeEdit;
    if (p.menu != Menu::None && p.menu != stickyMenu)
        stickyMenu = Menu::None; // e.g. Tempo or a Programming button: the open menu is left

    prompt = std::move (p);
    typed.clear();
    msgUntil = 0;
}

void Firmware::close()
{
    const auto m = stickyMenu;
    open ({});
    if (m != Menu::None)
        reopenMenu (m); // back to "Set-up Function?" (etc.), the menu stays lit
}

void Firmware::exitMenu()
{
    stickyMenu = Menu::None;
    open ({});
}

void Firmware::reopenMenu (Menu m)
{
    switch (m)
    {
        case Menu::Setup:  openSetup(); break;
        case Menu::Disk:   openDisk(); break;
        case Menu::Sync:   openSync(); break;
        case Menu::Sample: openSample(); break;
        default:           stickyMenu = Menu::None; break;
    }
}

Firmware::Prompt Firmware::numberPrompt (Menu m, std::string title, std::string prefix, int digits, int lo, int hi,
                                         std::function<void (int)> fn)
{
    Prompt p;
    p.kind = Prompt::Kind::Number;
    p.menu = m;
    p.title = std::move (title);
    p.prefix = std::move (prefix);
    p.maxDigits = digits;
    p.minValue = lo;
    p.maxValue = hi;
    p.onNumber = std::move (fn);
    return p;
}

Firmware::Prompt Firmware::choicePrompt (Menu m, std::string title, std::vector<std::string> choices, int current,
                                         std::function<void (int)> fn, bool live)
{
    Prompt p;
    p.kind = Prompt::Kind::Choice;
    p.menu = m;
    p.title = std::move (title);
    p.choices = std::move (choices);
    p.choice = std::clamp (current, 0, std::max (0, (int) p.choices.size() - 1));
    p.onChoice = std::move (fn);
    p.liveChoice = live;
    return p;
}

Firmware::Prompt Firmware::yesNoPrompt (Menu m, std::string title, std::string question, std::function<void (bool)> fn)
{
    Prompt p;
    p.kind = Prompt::Kind::YesNo;
    p.menu = m;
    p.title = std::move (title);
    p.line2 = [question] { return question; };
    p.onYesNo = std::move (fn);
    return p;
}

Firmware::Prompt Firmware::padPrompt (Menu m, std::string title, std::string text, std::function<void (int)> fn)
{
    Prompt p;
    p.kind = Prompt::Kind::Pad;
    p.menu = m;
    p.title = std::move (title);
    p.line2 = [text] { return text; };
    p.onPad = std::move (fn);
    return p;
}

void Firmware::promptDigit (int d)
{
    switch (prompt.kind)
    {
        case Prompt::Kind::Number:
            if ((int) typed.size() >= prompt.maxDigits)
                typed.erase (0, 1);
            typed += (char) ('0' + d);
            if (prompt.autoCommit && (int) typed.size() == prompt.maxDigits)
                promptEnter();
            break;

        case Prompt::Kind::YesNo:
            if (d == 9 || d == 7)
            {
                auto p = std::move (prompt);
                close();
                p.onYesNo (d == 9);
            }
            break;

        case Prompt::Kind::Choice:
        {
            // Choices listed as "N Name" are picked by their number; others by position.
            int idx = -1;
            for (size_t i = 0; i < prompt.choices.size(); ++i)
                if (! prompt.choices[i].empty() && prompt.choices[i][0] == (char) ('0' + d)
                    && (prompt.choices[i].size() == 1 || prompt.choices[i][1] == ' '))
                    idx = (int) i;
            if (idx < 0 && d >= 1 && d <= (int) prompt.choices.size())
                idx = d - 1;
            if (idx >= 0)
            {
                prompt.choice = idx;
                if (prompt.liveChoice)
                    prompt.onChoice (idx);
                else
                    promptEnter();
            }
            break;
        }

        case Prompt::Kind::Screen:
            if (prompt.onDigit)
                prompt.onDigit (d);
            break;

        case Prompt::Kind::Pad:
        case Prompt::Kind::None:
            break;
    }
}

void Firmware::promptEnter()
{
    switch (prompt.kind)
    {
        case Prompt::Kind::Number:
        {
            if (typed.empty())
            {
                if (prompt.line2) // nothing typed: keep the shown value
                    close();
                return;
            }
            const int v = std::atoi (typed.c_str());
            if (v < prompt.minValue || v > prompt.maxValue)
            {
                typed.clear();
                message (prompt.title, fmt ("Range %d-%d", prompt.minValue, prompt.maxValue), 1200);
                return;
            }
            auto p = std::move (prompt);
            close();
            p.onNumber (v);
            break;
        }

        case Prompt::Kind::Choice:
        {
            auto p = std::move (prompt);
            close();
            if (! p.liveChoice || p.onEnter == nullptr)
                p.onChoice (p.choice);
            if (p.onEnter)
                p.onEnter();
            break;
        }

        case Prompt::Kind::YesNo:
        {
            auto p = std::move (prompt);
            close();
            p.onYesNo (true);
            break;
        }

        case Prompt::Kind::Screen:
            if (prompt.onEnter)
            {
                auto fn = prompt.onEnter;
                fn();
            }
            else
                close();
            break;

        case Prompt::Kind::Pad:
            close();
            break;

        case Prompt::Kind::None:
            break;
    }
}

void Firmware::promptArrow (int dir)
{
    if (prompt.onArrow)
    {
        typed.clear();
        prompt.onArrow (dir);
        return;
    }

    if (prompt.kind == Prompt::Kind::Choice && ! prompt.choices.empty())
    {
        const int n = (int) prompt.choices.size();
        prompt.choice = (prompt.choice + dir + n) % n;
        if (prompt.liveChoice)
            prompt.onChoice (prompt.choice);
    }
}

// ---------------------------------------------------------------------------
// Buttons
// ---------------------------------------------------------------------------

void Firmware::buttonDown (const std::string& id)
{
    if (id.rfind ("key", 0) == 0)
    {
        const int d = std::atoi (id.c_str() + 3);
        if (prompt.kind != Prompt::Kind::None)
            promptDigit (d);
        else
            idleDigit (d);
        return;
    }

    if (id == "left" || id == "right")
    {
        const int dir = id == "left" ? -1 : 1;
        if (prompt.kind != Prompt::Kind::None)
            promptArrow (dir);
        else
            idleArrow (dir);
        return;
    }

    if (id == "enter")
    {
        if (prompt.kind != Prompt::Kind::None)
            promptEnter();
        else
            idleEnter();
        return;
    }

    if (id == "runStop")
    {
        if (playing())
        {
            postSimple (Command::Type::Stop);
            stopRepeat();
        }
        else
        {
            if (songMode)
            {
                ScopedSpinLock sl (eng.sequences().lock);
                if (eng.sequences().songs[(size_t) song].isEmpty())
                {
                    message (fmt ("Song %02d", song), "is empty");
                    return;
                }
            }
            // The click follows the panel setting, whatever happened before.
            postSimple (Command::Type::SetMetronome, state.metronome ? 1.0f : 0.0f, state.metronomeTicks);
            postSimple (Command::Type::SetCountIn, 0.0f, state.countInBars);
            postSimple (Command::Type::Play);
            if (syncMode == SyncMode::Click)
                message ("Click Sync", "Waiting for click", 2000);
            else if (syncMode == SyncMode::Smpte)
                message ("SMPTE Sync", "Follows timecode", 1500);
            else if (syncMode == SyncMode::MidiClock)
                message ("MIDI Sync", "Waiting for Start", 1500);
        }
        return;
    }

    if (id == "record")
    {
        if (stickyMenu != Menu::None)
            exitMenu(); // back to the sequencer
        recordArmed = ! (eng.status().recording.load() || recordArmed);
        postSimple (Command::Type::SetRecord, recordArmed ? 1.0f : 0.0f);
        if (! playing())
            message ("Record", recordArmed ? (state.countInBars > 0 ? fmt ("Ready  Count %d", state.countInBars) : std::string ("Ready"))
                                           : std::string ("Off"), 900);
        return;
    }

    if (id == "tapRepeat")
    {
        tapHeld = true;
        if (lastHeldPad >= 0 && heldPads.count (lastHeldPad) != 0)
        {
            padDown (lastHeldPad, 127); // starts the repeat on the held pad
            return;
        }
        if (eng.status().waitingForTrigger.load())
        {
            postSimple (Command::Type::SongContinue);
            return;
        }
        tapTempo();
        return;
    }

    if (id == "bank")
    {
        setBank ((bank + 1) % kNumBanks);
        if (prompt.kind == Prompt::Kind::None)
            message (fmt ("Bank %c", 'A' + bank), padName (selected), 900);
        return;
    }

    if (id == "perfMode")
    {
        // Tune/Decay → Mix → Multi Mode (when one is set up) → all off → Tune/Decay …
        const auto from = faders;
        if (faders == FaderMode::TuneDecay)
            faders = FaderMode::Mix;
        else if (faders == FaderMode::Mix)
            faders = multi.active ? FaderMode::Multi : FaderMode::Off;
        else if (faders == FaderMode::Multi)
            faders = FaderMode::Off;
        else
            faders = FaderMode::TuneDecay;

        if (faders == FaderMode::Off)
        {
            // The caps stay where they are, but move nothing until a mode is chosen again.
            const auto keep = faders;
            faders = from;
            for (int i = 0; i < kNumChannels; ++i)
                offFaders[(size_t) i] = faderValue (i);
            faders = keep;
            message ("Faders Off", "", 900);
        }
        else
            message (faderModeName(), channelBars(), 2500);
        return;
    }

    if (id == "progMode")
    {
        exitMenu();
        songMode = ! songMode;
        postSimple (Command::Type::SetPlayMode, 0.0f, (int) (songMode ? PlayMode::Song : PlayMode::Segment));
        postSimple (Command::Type::SelectSong, 0.0f, song);
        message (songMode ? "Song Mode" : "Segment Mode", songMode ? fmt ("Song %02d", song) : fmt ("Segment %02d", segment), 900);
        return;
    }

    // Menu buttons toggle their menu.
    auto toggleMenu = [this] (Menu m, void (Firmware::*openFn)()) {
        if (prompt.menu == m || stickyMenu == m)
            exitMenu();
        else
            (this->*openFn)();
    };

    if (id == "setup")  { toggleMenu (Menu::Setup, &Firmware::openSetup); return; }
    if (id == "disk")   { toggleMenu (Menu::Disk, &Firmware::openDisk); return; }
    if (id == "sync")   { toggleMenu (Menu::Sync, &Firmware::openSync); return; }
    if (id == "sample") { toggleMenu (Menu::Sample, &Firmware::openSample); return; }
    if (id == "tempo")  { toggleMenu (Menu::Tempo, &Firmware::openTempo); return; }

    static const std::set<std::string> programming { "trigger", "repeat", "subsong", "end", "insert",
                                                     "delete", "tempoChange", "mixChange" };
    if (programming.count (id) != 0)
    {
        if (songMode)
            songButton (id);
        else
            segmentButton (id);
    }
}

void Firmware::buttonUp (const std::string& id)
{
    if (id == "tapRepeat")
    {
        tapHeld = false;
        stopRepeat();
    }
}

void Firmware::stopRepeat()
{
    if (repeatingPad >= 0)
    {
        postSimple (Command::Type::NoteRepeat, 0.0f, -1);
        repeatingPad = -1;
    }
}

// ---------------------------------------------------------------------------
// Idle keypad / arrows / enter
// ---------------------------------------------------------------------------

void Firmware::idleDigit (int d)
{
    if (songMode)
    {
        auto p = numberPrompt (Menu::Programming, fmt ("Step %02d", songCursor + 1), "Segment ", 2, 0, kNumSegments - 1,
                               [this] (int seg) {
                                   {
                                       auto& store = eng.sequences();
                                       ScopedSpinLock sl (store.lock);
                                       auto& s = store.songs[(size_t) song];
                                       if (songCursor < s.length)
                                           s.steps[(size_t) songCursor] = SongStep::segment (seg);
                                       else
                                           s.insert (s.length, SongStep::segment (seg));
                                       songCursor = std::min (songCursor + 1, s.length);
                                   }
                                   changed();
                               });
        open (std::move (p));
        promptDigit (d);
        return;
    }

    auto p = numberPrompt (Menu::Programming, "Select Segment", "Segment ", 2, 0, kNumSegments - 1,
                           [this] (int seg) { selectSegment (seg); });
    p.autoCommit = true;
    open (std::move (p));
    promptDigit (d);
}

void Firmware::idleArrow (int dir)
{
    if (songMode)
    {
        int length = 0;
        {
            ScopedSpinLock sl (eng.sequences().lock);
            length = eng.sequences().songs[(size_t) song].length;
        }
        songCursor = std::clamp (songCursor + dir, 0, length);
        return;
    }
    selectSegment (std::clamp (segment + dir, 0, kNumSegments - 1));
}

void Firmware::idleEnter()
{
    if (songMode)
    {
        auto p = numberPrompt (Menu::Programming, "Select Song", "Song ", 2, 0, kNumSongs - 1, [this] (int s) {
            song = s;
            songCursor = 0;
            postSimple (Command::Type::SelectSong, 0.0f, song);
        });
        p.autoCommit = true;
        open (std::move (p));
    }
}

void Firmware::selectSegment (int s)
{
    segment = std::clamp (s, 0, kNumSegments - 1);
    postSimple (Command::Type::SelectSegment, 0.0f, segment);
}

void Firmware::setBank (int b)
{
    bank = std::clamp (b, 0, kNumBanks - 1);
    selected = bank * kPadsPerBank + padChannel (selected);
}

void Firmware::selectPad (int pad)
{
    selected = std::clamp (pad, 0, kNumPads - 1);
    bank = padBank (selected);
}

// ---------------------------------------------------------------------------
// Pads, faders, knobs
// ---------------------------------------------------------------------------

void Firmware::auditionPad (int pad)
{
    Command c;
    c.type = Command::Type::TriggerPad;
    c.index = std::clamp (pad, 0, kNumPads - 1);
    c.live = false;
    post (c);
}

void Firmware::padDown (int padInBank, int velocity)
{
    padInBank = std::clamp (padInBank, 0, kPadsPerBank - 1);
    heldPads.insert (padInBank);
    lastHeldPad = padInBank;
    const int pad = absolutePad (padInBank);

    if (prompt.kind == Prompt::Kind::Pad)
    {
        auto p = std::move (prompt);
        close();
        auditionPad (pad);
        p.onPad (pad);
        return;
    }

    if (eraseMode)
    {
        if (playing())
        {
            erasingPad = pad;
            postSimple (Command::Type::EraseHold, 0.0f, pad);
            message (fmt ("Erasing %s", padLabel (pad).c_str()), "Hold pad", 600);
        }
        else
        {
            const int seg = segment;
            open (yesNoPrompt (Menu::Programming, fmt ("Erase %s in", padLabel (pad).c_str()), fmt ("Seg %02d? 9=Yes", seg),
                               [this, pad, seg] (bool yes) {
                                   if (! yes)
                                       return;
                                   {
                                       ScopedSpinLock sl (eng.sequences().lock);
                                       eng.sequences().segments[(size_t) seg].clearPad (pad);
                                   }
                                   changed();
                                   message (fmt ("Erased %s", padLabel (pad).c_str()), fmt ("Segment %02d", seg));
                               }));
        }
        return;
    }

    if (stepProgram)
    {
        const int target = multi.active ? multi.source : pad;
        bool added = false;
        {
            auto& store = eng.sequences();
            ScopedSpinLock sl (store.lock);
            auto& seg = store.segments[(size_t) segment];
            if (! seg.remove (stepCursor, target))
            {
                NoteEvent e;
                e.tick = stepCursor;
                e.pad = (uint8_t) target;
                e.velocity = 127;
                if (multi.active)
                {
                    if (multi.pitch)
                        e.tune = (int8_t) std::lround (multi.tune[(size_t) padInBank] * 10.0f);
                    else
                    {
                        e.velocity = (uint8_t) std::clamp ((int) std::lround (multi.level[(size_t) padInBank] * 127.0f), 1, 127);
                        e.flags = NoteEvent::fixedLevel;
                    }
                }
                added = seg.insert (e);
            }
        }
        if (added)
            auditionPad (target);
        changed();
        return;
    }

    selected = multi.active ? multi.source : pad;

    Command c;
    c.type = Command::Type::TriggerPad;
    c.index = pad;
    c.velocity = state.dynamicButtons ? velocity : 127;
    c.live = faders != FaderMode::Truncate && faders != FaderMode::Loop;

    if (multi.active)
    {
        c.index = multi.source;
        if (multi.pitch)
            c.tune = multi.tune[(size_t) padInBank];
        else
        {
            c.velocity = std::clamp ((int) std::lround (multi.level[(size_t) padInBank] * 127.0f), 1, 127);
            c.fixedLevel = true;
        }
    }

    if (tapHeld)
    {
        Command r = c;
        r.type = Command::Type::NoteRepeat;
        post (r);
        repeatingPad = padInBank;
        return;
    }

    post (c);
    if (c.live && eng.status().recording.load() && playing())
        changed();
}

void Firmware::padUp (int padInBank)
{
    heldPads.erase (padInBank);
    if (repeatingPad == padInBank)
        stopRepeat();
    if (erasingPad >= 0 && erasingPad == absolutePad (padInBank))
    {
        postSimple (Command::Type::EraseHold, 0.0f, -1);
        erasingPad = -1;
        changed();
    }
}

std::string Firmware::faderModeName() const
{
    switch (faders)
    {
        case FaderMode::Mix:       return "Mix Volume";
        case FaderMode::TuneDecay: return fmt ("%s  Bank %c", fadersControlDecay ? "Decay" : "Tune", 'A' + bank);
        case FaderMode::Multi:     return multi.pitch ? "Multi Pitch" : "Multi Level";
        case FaderMode::Truncate:  return "Truncate";
        case FaderMode::Loop:      return "Loop";
        case FaderMode::Off:       return "Faders Off";
    }
    return {};
}

std::string Firmware::channelBars() const
{
    // Characters 1–7 are bars 1–7 dots high; an empty channel shows '_' (as on the hardware).
    std::string s;
    for (int i = 0; i < kNumChannels; ++i)
    {
        const int h = (int) std::lround (std::clamp (faderValue (i), 0.0f, 1.0f) * 7.0f);
        s += (char) ('1' + i);
        s += h == 0 ? '_' : (char) h;
    }
    return s;
}

float Firmware::faderValue (int i) const
{
    if (i < 0 || i >= kNumChannels)
        return 0.0f;
    const auto& pad = state.pads[(size_t) absolutePad (i)].params;
    const auto norm = [] (float tune) { return (tune - kMinTune) / (kMaxTune - kMinTune); };

    switch (faders)
    {
        case FaderMode::Mix: return state.channels[(size_t) i].volume;
        case FaderMode::TuneDecay: return fadersControlDecay ? (float) pad.decay / kMaxDecay : norm (pad.tune);
        case FaderMode::Multi: return multi.pitch ? norm (multi.tune[(size_t) i]) : multi.level[(size_t) i];
        case FaderMode::Truncate: return i < 4 ? editFaders[(size_t) i] : 0.0f;
        case FaderMode::Loop:     return i < 2 ? editFaders[(size_t) i] : 0.0f;
        case FaderMode::Off:      return offFaders[(size_t) i];
    }
    return 0.0f;
}

void Firmware::setFader (int i, float v)
{
    if (i < 0 || i >= kNumChannels)
        return;
    v = std::clamp (v, 0.0f, 1.0f);
    const int pad = absolutePad (i);
    auto& params = state.pads[(size_t) pad].params;
    const bool showMessage = prompt.kind == Prompt::Kind::None;

    switch (faders)
    {
        case FaderMode::Mix:
            state.channels[(size_t) i].volume = v;
            pushChannel (i);
            if (showMessage)
                message (fmt ("Mix   Ch%d  %2d", i + 1, (int) std::lround (v * 99.0f)), channelBars(), 1500);
            break;

        case FaderMode::TuneDecay:
            if (fadersControlDecay)
            {
                params.decay = (int) std::lround (v * kMaxDecay);
                if (showMessage)
                    message (fmt ("Decay %s  ", padLabel (pad).c_str()) + (params.decay >= kMaxDecay ? std::string ("Off") : fmt ("%d", params.decay)),
                             channelBars(), 1500);
            }
            else
            {
                params.tune = std::round ((kMinTune + v * (kMaxTune - kMinTune)) * 10.0f) / 10.0f;
                if (showMessage)
                    message (fmt ("Tune %s  %+.1f", padLabel (pad).c_str(), params.tune), channelBars(), 1500);
            }
            pushPad (pad);
            break;

        case FaderMode::Multi:
            if (multi.pitch)
            {
                multi.tune[(size_t) i] = std::round ((kMinTune + v * (kMaxTune - kMinTune)) * 10.0f) / 10.0f;
                message (fmt ("M.Pitch %d %+.1f", i + 1, multi.tune[(size_t) i]), channelBars(), 1500);
            }
            else
            {
                multi.level[(size_t) i] = v;
                message (fmt ("M.Level %d  %2d", i + 1, (int) std::lround (v * 99.0f)), channelBars(), 1500);
            }
            return;

        case FaderMode::Truncate:
        {
            // Two faders per point, as on the hardware: coarse over the whole sound, fine
            // around it.
            if (i >= 4)
                return;
            msgUntil = 0; // show the points, not the hint
            editFaders[(size_t) i] = v;
            auto& p = state.pads[(size_t) editPad].params;
            const uint32_t len = padLength (editPad);
            if (i < 2)
            {
                const uint32_t end = p.end == 0 ? len : p.end;
                p.start = std::min (coarseFine (editFaders[0], editFaders[1], len), end - std::min<uint32_t> (1, end));
            }
            else
            {
                const uint32_t end = std::max (coarseFine (editFaders[2], editFaders[3], len), p.start + 1);
                p.end = end >= len ? 0 : end;
            }
            pushPad (editPad);
            break;
        }

        case FaderMode::Off:
            offFaders[(size_t) i] = v;
            return;

        case FaderMode::Loop:
        {
            if (i >= 2)
                return;
            msgUntil = 0;
            editFaders[(size_t) i] = v;
            auto& p = state.pads[(size_t) editPad].params;
            const uint32_t len = padLength (editPad);
            p.loopStart = std::min (coarseFine (editFaders[0], editFaders[1], len), len > 0 ? len - 1 : 0u);
            pushPad (editPad);
            break;
        }
    }
    changed();
}

float Firmware::knobValue (const std::string& id) const
{
    if (id == "gain")            return (state.inputGainDb + 12.0f) / 24.0f;
    if (id == "mixVolume")       return state.masterVolume;
    if (id == "metronomeVolume") return state.metronomeVolume;
    return 0.0f;
}

void Firmware::setKnob (const std::string& id, float v)
{
    v = std::clamp (v, 0.0f, 1.0f);
    if (id == "gain")
    {
        state.inputGainDb = std::round (v * 24.0f - 12.0f);
        postSimple (Command::Type::SetInputGain, state.inputGainDb);
        if (prompt.kind == Prompt::Kind::None)
            message ("Sampling Gain", fmt ("%+d dB", (int) state.inputGainDb), 900);
    }
    else if (id == "mixVolume")
    {
        state.masterVolume = v;
        postSimple (Command::Type::SetMasterVolume, v);
        message ("Mix Volume", fmt ("%d", (int) std::lround (v * 99.0f)), 900);
    }
    else if (id == "metronomeVolume")
    {
        state.metronomeVolume = v;
        postSimple (Command::Type::SetMetronomeVolume, v);
        message ("Metronome Volume", fmt ("%d", (int) std::lround (v * 99.0f)), 900);
    }
    else
    {
        return;
    }
    changed();
}

// ---------------------------------------------------------------------------
// Tempo
// ---------------------------------------------------------------------------

void Firmware::setTempo (double bpm)
{
    state.tempo = std::clamp (std::round (bpm * 10.0) / 10.0, kMinTempo, kMaxTempo);
    postSimple (Command::Type::SetTempo, (float) state.tempo);
    changed();
}

void Firmware::openTempo()
{
    auto p = numberPrompt (Menu::Tempo, "Tempo", "", 3, (int) kMinTempo, (int) kMaxTempo, [this] (int v) {
        setTempo (v);
        message ("Tempo", fmt ("%.1f BPM", state.tempo), 900);
    });
    p.line2 = [this] { return fmt ("%.1f BPM", state.tempo); };
    p.onArrow = [this] (int dir) { setTempo (state.tempo + dir); };
    open (std::move (p));
}

void Firmware::tapTempo()
{
    const double t = now / 1000.0;
    if (numTaps > 0 && t - taps[(size_t) (numTaps - 1) % taps.size()] > 2.0)
        numTaps = 0;
    taps[(size_t) numTaps % taps.size()] = t;
    ++numTaps;

    if (numTaps >= 2)
    {
        const int n = std::min (numTaps, (int) taps.size());
        const double first = taps[(size_t) (numTaps - n) % taps.size()];
        const double interval = (t - first) / (n - 1);
        if (interval > 0.0)
            setTempo (60.0 / interval);
    }
    message ("Tap Tempo", fmt ("%.1f BPM", state.tempo), 1000);
}

// ---------------------------------------------------------------------------
// Set-up
// ---------------------------------------------------------------------------

void Firmware::openSetup()
{
    auto p = numberPrompt (Menu::Setup, "Set-up Function?", "Function ", 2, 11, 23, [this] (int fn) { runSetup (fn); });
    p.autoCommit = true;
    p.line2 = [] { return std::string ("Select 11-23"); };
    stickyMenu = Menu::Setup;
    open (std::move (p));
}

void Firmware::startMulti (bool pitch, int source)
{
    multi.active = true;
    multi.pitch = pitch;
    multi.source = source;
    const float base = state.pads[(size_t) source].params.tune;
    for (int i = 0; i < kPadsPerBank; ++i)
    {
        multi.tune[(size_t) i] = std::clamp (base + (float) (i - 4), kMinTune, kMaxTune);
        multi.level[(size_t) i] = (float) (i + 1) / kPadsPerBank;
    }
    faders = FaderMode::Multi;
    message (pitch ? "Multi Pitch" : "Multi Level", padName (source));
}

void Firmware::applyMix (int m)
{
    {
        ScopedSpinLock sl (eng.sequences().lock);
        const auto& mix = eng.sequences().mixes[(size_t) m];
        for (int ch = 0; ch < kNumChannels; ++ch)
            state.channels[(size_t) ch].volume = mix.volume[(size_t) ch];
    }
    for (int ch = 0; ch < kNumChannels; ++ch)
        pushChannel (ch);
    changed();
}

void Firmware::runSetup (int fn)
{
    const std::string title = fmt ("%d %s", fn, kSetupNames[fn - 11]);

    switch (fn)
    {
        case 11:
        case 12:
            open (padPrompt (Menu::Setup, title, "Hit pad for sound", [this, fn] (int pad) { startMulti (fn == 11, pad); }));
            break;

        case 13:
            multi.active = false;
            if (faders == FaderMode::Multi)
                faders = FaderMode::Mix;
            message (title, "Multi Mode Off");
            break;

        case 14:
            open (yesNoPrompt (Menu::Setup, title, state.dynamicButtons ? "On  9=On 7=Off" : "Off 9=On 7=Off",
                               [this, title] (bool on) {
                                   state.dynamicButtons = on;
                                   message (title, on ? "On" : "Off");
                                   changed();
                               }));
            break;

        case 15:
            open (numberPrompt (Menu::Setup, title, "Mix # ", 1, 1, kNumMixes, [this, title] (int m) {
                {
                    ScopedSpinLock sl (eng.sequences().lock);
                    auto& mix = eng.sequences().mixes[(size_t) m - 1];
                    for (int ch = 0; ch < kNumChannels; ++ch)
                        mix.volume[(size_t) ch] = state.channels[(size_t) ch].volume;
                    mix.defined = true;
                }
                changed();
                message (title, fmt ("Mix %d stored", m));
            }));
            break;

        case 16:
            open (numberPrompt (Menu::Setup, title, "Mix # ", 1, 1, kNumMixes, [this, title] (int m) {
                bool defined = false;
                {
                    ScopedSpinLock sl (eng.sequences().lock);
                    defined = eng.sequences().mixes[(size_t) m - 1].defined;
                }
                if (! defined)
                {
                    message (title, fmt ("Mix %d is empty", m));
                    return;
                }
                applyMix (m - 1);
                faders = FaderMode::Mix;
                message (title, fmt ("Mix %d selected", m));
            }));
            break;

        case 17:
            open (padPrompt (Menu::Setup, title, "Hit pad", [this, title] (int pad) {
                const int current = Engine::channelFor (pad, state.pads[(size_t) pad].params) + 1;
                auto p = numberPrompt (Menu::Setup, title, padLabel (pad) + " to Ch ", 1, 1, kNumChannels, [this, pad] (int ch) {
                    auto& params = state.pads[(size_t) pad].params;
                    params.channel = ch - 1 == padChannel (pad) ? -1 : ch - 1;
                    pushPad (pad);
                    changed();
                    message ("Channel Assign", fmt ("%s -> Channel %d", padLabel (pad).c_str(), ch));
                });
                p.line2 = [this, pad, current] { return fmt ("%s to Ch %d", padLabel (pad).c_str(), current); };
                open (std::move (p));
            }));
            break;

        case 18:
            open (choicePrompt (Menu::Setup, title, { "1 Faders: Tune", "2 Faders: Decay" }, fadersControlDecay ? 1 : 0,
                                [this] (int c) {
                                    fadersControlDecay = c == 1;
                                    faders = FaderMode::TuneDecay;
                                    message ("Tune/Decay Faders", fadersControlDecay ? "Decay" : "Tune");
                                }));
            break;

        case 19:
            open (padPrompt (Menu::Setup, title, "Hit pad", [this, title] (int pad) {
                if (state.pads[(size_t) pad].sample == nullptr)
                {
                    message (title, padLabel (pad) + " is empty");
                    return;
                }
                open (choicePrompt (Menu::Setup, title, { "1 Truncate", "2 Loop" }, 0, [this, pad] (int c) {
                    if (c == 0)
                        openTruncate (pad);
                    else
                        openLoop (pad);
                }));
            }));
            break;

        case 20:
            open (padPrompt (Menu::Setup, title, "Hit pad", [this, title] (int pad) {
                if (state.pads[(size_t) pad].sample == nullptr)
                {
                    message (title, padLabel (pad) + " is empty");
                    return;
                }
                open (yesNoPrompt (Menu::Setup, "Delete " + padName (pad), "Sure? 9=Yes 7=No", [this, pad] (bool yes) {
                    if (! yes)
                        return;
                    clearSound (pad);
                    message ("Sound Deleted", padLabel (pad));
                }));
            }));
            break;

        case 21:
        {
            int length = 0, first = 0;
            {
                ScopedSpinLock sl (eng.sequences().lock);
                length = eng.sequences().songs[(size_t) song].length;
                first = eng.sequences().songs[(size_t) song].firstStep;
            }
            if (length == 0)
            {
                message (title, fmt ("Song %02d is empty", song));
                break;
            }
            auto p = numberPrompt (Menu::Setup, fmt ("Song %02d 1st Step", song), "Step ", 3, 1, length, [this] (int step) {
                {
                    ScopedSpinLock sl (eng.sequences().lock);
                    eng.sequences().songs[(size_t) song].firstStep = step - 1;
                }
                changed();
                message (fmt ("Song %02d", song), fmt ("Starts at step %d", step));
            });
            p.line2 = [first] { return fmt ("Step %d", first + 1); };
            open (std::move (p));
            break;
        }

        case 22:
            openMidiParams();
            break;

        case 23:
            openSpecial();
            break;

        default:
            break;
    }
}

void Firmware::openMidiParams()
{
    Prompt p;
    p.kind = Prompt::Kind::Screen;
    p.menu = Menu::Setup;
    p.title = "MIDI Channel";
    p.line2 = [this] { return midiCh == 0 ? std::string ("Omni (all)") : fmt ("Channel %d", midiCh); };
    p.onArrow = [this] (int dir) { setMidiSettings (midiCh + dir, midiBase); };
    p.onEnter = [this] {
        Prompt q;
        q.kind = Prompt::Kind::Screen;
        q.menu = Menu::Setup;
        q.title = "MIDI Base Note";
        q.line2 = [this] {
            static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            return fmt ("%d (%s%d) = A1", midiBase, names[midiBase % 12], midiBase / 12 - 1);
        };
        q.onArrow = [this] (int dir) { setMidiSettings (midiCh, midiBase + dir); };
        q.onEnter = [this] { close(); message ("MIDI Parameters", "Saved"); };
        open (std::move (q));
    };
    open (std::move (p));
}

uint32_t Firmware::fineSpan (uint32_t length) const noexcept
{
    // The fine fader's whole travel: a sixteenth of the sound, between 5 and 100 ms.
    const auto lo = (uint32_t) (kNativeSampleRate * 0.005), hi = (uint32_t) (kNativeSampleRate * 0.1);
    return std::min (length, std::clamp (length / 16, lo, hi));
}

uint32_t Firmware::coarseFine (float coarse, float fine, uint32_t length) const noexcept
{
    const double v = (double) coarse * length + ((double) fine - 0.5) * fineSpan (length);
    return (uint32_t) std::clamp (std::lround (v), 0L, (long) length);
}

void Firmware::syncEditFaders()
{
    // Coarse faders where the points are, fine faders centred.
    const auto& p = state.pads[(size_t) editPad].params;
    const auto len = (float) std::max<uint32_t> (1, padLength (editPad));
    if (faders == FaderMode::Loop)
        editFaders = { (float) p.loopStart / len, 0.5f, 0.0f, 0.0f };
    else
        editFaders = { (float) p.start / len, 0.5f, (float) (p.end == 0 ? len : (float) p.end) / len, 0.5f };
}

void Firmware::openTruncate (int pad)
{
    editPad = pad;
    selected = pad;
    fadersBeforeEdit = faders;

    Prompt p;
    p.kind = Prompt::Kind::Screen;
    p.menu = Menu::Setup;
    p.line1 = [this] {
        const auto& prm = state.pads[(size_t) editPad].params;
        return fmt ("%s Start %.4fs", padLabel (editPad).c_str(), prm.start / kNativeSampleRate);
    };
    p.line2 = [this] {
        const auto& prm = state.pads[(size_t) editPad].params;
        const uint32_t end = prm.end == 0 ? padLength (editPad) : prm.end;
        return fmt ("End %.4fs Ent", end / kNativeSampleRate);
    };
    p.onArrow = [this] (int dir) { // fine-adjust the end point by 1 ms
        auto& prm = state.pads[(size_t) editPad].params;
        const uint32_t len = padLength (editPad);
        const int step = (int) (kNativeSampleRate / 1000.0) * dir;
        const int end = std::clamp ((int) (prm.end == 0 ? len : prm.end) + step, (int) prm.start + 1, (int) len);
        prm.end = (uint32_t) end >= len ? 0 : (uint32_t) end;
        pushPad (editPad);
        syncEditFaders();
    };
    p.onEnter = [this] {
        const int pad = editPad;
        open (yesNoPrompt (Menu::Setup, "Truncate " + padLabel (pad) + "?", "9=Yes 7=Keep all", [this, pad] (bool yes) {
            if (! yes)
            {
                message ("Truncate", "Kept (not cut)");
                return;
            }
            const auto& src = state.pads[(size_t) pad].sample;
            auto& prm = state.pads[(size_t) pad].params;
            const uint32_t len = padLength (pad);
            const uint32_t start = std::min (prm.start, len), end = prm.end == 0 ? len : std::min (prm.end, len);
            auto cut = std::make_shared<SampleData>();
            cut->name = src->name;
            cut->pcm.assign (src->pcm.begin() + start, src->pcm.begin() + end);
            prm.loopStart = prm.loopStart > start ? prm.loopStart - start : 0;
            prm.start = 0;
            prm.end = 0;
            replaceSample (pad, std::move (cut));
            pushPad (pad);
            message ("Truncated", fmt ("%s %.3fs", padLabel (pad).c_str(), padSeconds (pad)));
        }));
    };
    open (std::move (p));
    faders = FaderMode::Truncate;
    syncEditFaders();
    message ("Start: Fader 1+2", "End:   Fader 3+4", 2200);
}

void Firmware::openLoop (int pad)
{
    editPad = pad;
    selected = pad;
    fadersBeforeEdit = faders;

    Prompt p;
    p.kind = Prompt::Kind::Screen;
    p.menu = Menu::Setup;
    p.line1 = [this] {
        return fmt ("Loop %s %s", padLabel (editPad).c_str(), state.pads[(size_t) editPad].params.loop ? "On" : "Off");
    };
    p.line2 = [this] {
        return fmt ("From %.4fs 9/7", state.pads[(size_t) editPad].params.loopStart / kNativeSampleRate);
    };
    p.onDigit = [this] (int d) {
        if (d == 9 || d == 7)
        {
            state.pads[(size_t) editPad].params.loop = d == 9;
            pushPad (editPad);
            changed();
        }
    };
    p.onArrow = [this] (int dir) {
        auto& prm = state.pads[(size_t) editPad].params;
        const int step = (int) (kNativeSampleRate / 1000.0) * dir;
        prm.loopStart = (uint32_t) std::clamp ((int) prm.loopStart + step, 0, (int) padLength (editPad) - 1);
        pushPad (editPad);
        syncEditFaders();
    };
    p.onEnter = [this] {
        close();
        message ("Loop " + padLabel (editPad), state.pads[(size_t) editPad].params.loop ? "On" : "Off");
    };
    state.pads[(size_t) pad].params.loop = true;
    pushPad (pad);
    open (std::move (p));
    faders = FaderMode::Loop;
    syncEditFaders();
    message ("Loop point", "Fader 1+2", 1600);
    changed();
}

void Firmware::openSpecial()
{
    open (choicePrompt (Menu::Setup, "23 Special", kSpecialNames, 0, [this] (int c) {
        switch (c)
        {
            case 0:
                open (yesNoPrompt (Menu::Setup, "Clear All Memory", "Sure? 9=Yes", [this] (bool yes) {
                    if (! yes)
                        return;
                    loadProject (ProjectState {}, nullptr);
                    changed();
                    message ("Memory Cleared");
                }));
                break;
            case 1:
                open (yesNoPrompt (Menu::Setup, "Clear Sequences", "Sure? 9=Yes", [this] (bool yes) {
                    if (! yes)
                        return;
                    postSimple (Command::Type::Stop);
                    {
                        auto fresh = SequenceStore::create();
                        ScopedSpinLock sl (eng.sequences().lock);
                        eng.sequences().copyFrom (*fresh);
                    }
                    songCursor = 0;
                    changed();
                    message ("Sequences Cleared");
                }));
                break;
            case 2:
                open (yesNoPrompt (Menu::Setup, "Clear Sounds", "Sure? 9=Yes", [this] (bool yes) {
                    if (! yes)
                        return;
                    for (int p = 0; p < kNumPads; ++p)
                        clearSound (p);
                    message ("Sounds Cleared");
                }));
                break;
            case 3:
                open (padPrompt (Menu::Setup, "Copy Sound", "Hit source pad", [this] (int from) {
                    open (padPrompt (Menu::Setup, "Copy " + padLabel (from) + " to", "Hit target pad", [this, from] (int to) {
                        if (to == from)
                            return;
                        auto params = state.pads[(size_t) from].params;
                        params.channel = -1;
                        replaceSample (to, state.pads[(size_t) from].sample);
                        state.pads[(size_t) to].params = params;
                        pushPad (to);
                        message ("Copied", padLabel (from) + " -> " + padLabel (to));
                    }));
                }));
                break;
            case 4:
                open (padPrompt (Menu::Setup, "Swap Sounds", "Hit first pad", [this] (int a) {
                    open (padPrompt (Menu::Setup, "Swap " + padLabel (a) + " with", "Hit second pad", [this, a] (int b) {
                        if (a == b)
                            return;
                        auto sa = state.pads[(size_t) a].sample, sb = state.pads[(size_t) b].sample;
                        std::swap (state.pads[(size_t) a].params, state.pads[(size_t) b].params);
                        replaceSample (a, sb);
                        replaceSample (b, sa);
                        pushPad (a);
                        pushPad (b);
                        message ("Swapped", padLabel (a) + " <> " + padLabel (b));
                    }));
                }));
                break;
            case 5:
                open (padPrompt (Menu::Setup, "Reverse Sound", "Hit pad", [this] (int pad) {
                    const auto& src = state.pads[(size_t) pad].sample;
                    if (src == nullptr)
                    {
                        message ("Reverse", padLabel (pad) + " is empty");
                        return;
                    }
                    auto rev = std::make_shared<SampleData> (*src);
                    std::reverse (rev->pcm.begin(), rev->pcm.end());
                    replaceSample (pad, std::move (rev));
                    message ("Reversed", padName (pad));
                }));
                break;
            case 6:
                open (choicePrompt (Menu::Setup, "Input Filter", { "1 On (clean)", "2 Off (aliasing)" }, state.inputFilter ? 0 : 1,
                                    [this] (int f) {
                                        state.inputFilter = f == 0;
                                        changed();
                                        message ("Input Filter", state.inputFilter ? "On" : "Off");
                                    }));
                break;
            case 8:
            {
                static const int bars[] = { 0, 1, 2, 4 };
                int current = 1;
                for (int i = 0; i < 4; ++i)
                    if (bars[i] == state.countInBars)
                        current = i;
                open (choicePrompt (Menu::Setup, "Count-In", { "0 Off", "1 1 Bar", "2 2 Bars", "4 4 Bars" }, current,
                                    [this] (int c) {
                                        const int n = bars[std::clamp (c, 0, 3)];
                                        state.countInBars = n;
                                        postSimple (Command::Type::SetCountIn, 0.0f, n);
                                        changed();
                                        message ("Count-In", n == 0 ? std::string ("Off") : fmt ("%d Bar%s", n, n > 1 ? "s" : ""));
                                    }));
                break;
            }
            case 7:
            {
                const double used = state.totalSampleSeconds();
                message ("Memory Status", fmt ("Used %.1f/%.0fs", used, kTotalMemorySeconds), 2500);
                break;
            }
            default:
                break;
        }
    }));
}

// ---------------------------------------------------------------------------
// Disk
// ---------------------------------------------------------------------------

void Firmware::openDisk()
{
    stickyMenu = Menu::Disk;
    open (choicePrompt (Menu::Disk, "Disk 0-9", kDiskNames, 1, [this] (int c) { runDisk (c); }));
}

void Firmware::runDisk (int fn)
{
    static const DiskAction actions[] = { DiskAction::LoadAll, DiskAction::SaveSequences, DiskAction::SaveSounds,
                                          DiskAction::LoadSequences, DiskAction::LoadSegment, DiskAction::LoadSounds,
                                          DiskAction::LoadSound, DiskAction::CatalogSequences, DiskAction::CatalogSounds };
    if (fn == 9)
    {
        message ("Format Disk", "Not needed on PC", 1800);
        return;
    }
    message (kDiskNames[(size_t) fn].substr (2), "Choose a file...", 60000);
    host.requestFile (actions[fn]);
}

void Firmware::fileSaved (DiskAction, const std::string& name)
{
    message ("Saved", name, 1800);
}

void Firmware::fileFailed (const std::string& text)
{
    message ("Disk Error", text, 2500);
}

void Firmware::openCatalog (DiskAction action, std::shared_ptr<LoadedFile> file)
{
    std::vector<std::string> items;
    std::vector<int> index;

    if (action == DiskAction::CatalogSounds || action == DiskAction::LoadSound)
    {
        for (int p = 0; p < kNumPads; ++p)
            if (const auto& s = file->state.pads[(size_t) p].sample)
            {
                items.push_back (fmt ("%c%d %s", 'A' + padBank (p), padChannel (p) + 1, s->name.c_str()));
                index.push_back (p);
            }
    }
    else
    {
        for (int s = 0; s < kNumSegments; ++s)
            if (! file->sequences->segments[(size_t) s].isEmpty())
            {
                items.push_back (fmt ("Seg %02d %d bars", s, file->sequences->segments[(size_t) s].bars));
                index.push_back (s);
            }
        if (action == DiskAction::CatalogSequences)
            for (int s = 0; s < kNumSongs; ++s)
                if (! file->sequences->songs[(size_t) s].isEmpty())
                {
                    items.push_back (fmt ("Song %02d %d steps", s, file->sequences->songs[(size_t) s].length));
                    index.push_back (-1);
                }
    }

    if (items.empty())
    {
        message (file->name, "Nothing in file", 2000);
        return;
    }

    auto p = choicePrompt (Menu::Disk, file->name, items, 0, [this, action, file, index] (int c) {
        if (action == DiskAction::LoadSound)
        {
            const int src = index[(size_t) c];
            open (padPrompt (Menu::Disk, "Load to pad?", "Hit target pad", [this, file, src] (int to) {
                auto params = file->state.pads[(size_t) src].params;
                params.channel = -1;
                replaceSample (to, file->state.pads[(size_t) src].sample);
                state.pads[(size_t) to].params = params;
                pushPad (to);
                message ("Sound Loaded", padName (to));
            }));
        }
        else if (action == DiskAction::LoadSegment)
        {
            const int src = index[(size_t) c];
            auto q = numberPrompt (Menu::Disk, fmt ("Load Seg %02d into", src), "Segment ", 2, 0, kNumSegments - 1,
                                   [this, file, src] (int to) {
                                       {
                                           ScopedSpinLock sl (eng.sequences().lock);
                                           eng.sequences().segments[(size_t) to] = file->sequences->segments[(size_t) src];
                                       }
                                       changed();
                                       message ("Segment Loaded", fmt ("Seg %02d -> %02d", src, to));
                                   });
            open (std::move (q));
        }
    });
    p.liveChoice = false;
    if (action == DiskAction::CatalogSequences || action == DiskAction::CatalogSounds)
        p.onChoice = [] (int) {}; // a catalogue only lists
    open (std::move (p));
}

void Firmware::fileLoaded (DiskAction action, std::unique_ptr<LoadedFile> loaded)
{
    msgUntil = 0;
    std::shared_ptr<LoadedFile> file (std::move (loaded));

    switch (action)
    {
        case DiskAction::LoadAll:
            loadProject (file->state, file->hasSequences ? file->sequences.get() : nullptr);
            message ("Loaded", file->name, 1800);
            break;

        case DiskAction::LoadSequences:
            if (! file->hasSequences)
            {
                message (file->name, "No sequences");
                return;
            }
            open (yesNoPrompt (Menu::Disk, "Replace all seqs?", "9=Yes 7=No", [this, file] (bool yes) {
                if (! yes)
                    return;
                postSimple (Command::Type::Stop);
                {
                    ScopedSpinLock sl (eng.sequences().lock);
                    eng.sequences().copyFrom (*file->sequences);
                }
                state.tempo = file->state.tempo;
                postSimple (Command::Type::SetTempo, (float) state.tempo);
                songCursor = 0;
                changed();
                message ("Sequences Loaded", file->name);
            }));
            break;

        case DiskAction::LoadSounds:
            if (! file->hasSounds)
            {
                message (file->name, "No sounds");
                return;
            }
            open (yesNoPrompt (Menu::Disk, "Replace all snds?", "9=Yes 7=No", [this, file] (bool yes) {
                if (! yes)
                    return;
                for (int p = 0; p < kNumPads; ++p)
                {
                    replaceSample (p, file->state.pads[(size_t) p].sample);
                    state.pads[(size_t) p].params = file->state.pads[(size_t) p].params;
                    pushPad (p);
                }
                message ("Sounds Loaded", file->name);
            }));
            break;

        case DiskAction::LoadSegment:
        case DiskAction::CatalogSequences:
            if (! file->hasSequences)
            {
                message (file->name, "No sequences");
                return;
            }
            openCatalog (action, file);
            break;

        case DiskAction::LoadSound:
        case DiskAction::CatalogSounds:
            if (! file->hasSounds)
            {
                message (file->name, "No sounds");
                return;
            }
            openCatalog (action, file);
            break;

        case DiskAction::SaveSequences:
        case DiskAction::SaveSounds:
        case DiskAction::SaveAll:
        case DiskAction::ImportSample:
            break;
    }
}

void Firmware::sampleImported (int pad, SamplePtr sample)
{
    msgUntil = 0;
    if (sample == nullptr)
        return;
    replaceSample (pad, std::move (sample));
    state.pads[(size_t) pad].params.start = 0;
    state.pads[(size_t) pad].params.end = 0;
    state.pads[(size_t) pad].params.loopStart = 0;
    pushPad (pad);
    selectPad (pad);
    const double total = state.totalSampleSeconds();
    message (padName (pad), fmt ("%.2fs  Mem %.1f%s", padSeconds (pad), total, total > kTotalMemorySeconds ? "!" : ""), 2200);
}

// ---------------------------------------------------------------------------
// Sync and Sample
// ---------------------------------------------------------------------------

void Firmware::openSync()
{
    stickyMenu = Menu::Sync;
    open (choicePrompt (Menu::Sync, "Sync 1-4", { "1 Internal", "2 MIDI", "3 SMPTE", "4 Click" }, (int) syncMode == 3 ? 3 : (int) syncMode,
                        [this] (int c) {
                            if (c <= 1)
                            {
                                syncMode = c == 1 ? SyncMode::MidiClock : SyncMode::Internal;
                                postSimple (Command::Type::SetSync, 0.0f, (int) syncMode);
                                message ("Sync", c == 1 ? "MIDI Clock" : "Internal");
                            }
                            else if (c == 2)
                            {
                                openSmpte();
                            }
                            else
                            {
                                const std::vector<int> ticks { kPpqn, kPpqn / 2, kPpqn / 4 };
                                int current = 0;
                                for (size_t i = 0; i < ticks.size(); ++i)
                                    if (ticks[i] == state.clickTicks)
                                        current = (int) i;
                                open (choicePrompt (Menu::Sync, "Click Sync", { "1 Click = 1/4", "2 Click = 1/8", "3 Click = 1/16" }, current,
                                                    [this, ticks] (int k) {
                                                        state.clickTicks = ticks[(size_t) k];
                                                        syncMode = SyncMode::Click;
                                                        postSimple (Command::Type::SetSync, (float) state.clickTicks, (int) SyncMode::Click);
                                                        postSimple (Command::Type::SetThreshold, state.thresholdDb);
                                                        changed();
                                                        message ("Click Sync", "Run, then clicks", 2000);
                                                    }));
                            }
                        }));
}

void Firmware::openSmpte()
{
    const std::vector<int> rates { 24, 25, 30 };
    int current = 1;
    for (size_t i = 0; i < rates.size(); ++i)
        if (rates[i] == state.smpteFps)
            current = (int) i;

    open (choicePrompt (Menu::Sync, "SMPTE Frame Rate", { "1 24 fps", "2 25 fps", "3 30 fps" }, current, [this, rates] (int c) {
        state.smpteFps = rates[(size_t) c];
        auto p = numberPrompt (Menu::Sync, "SMPTE Start", "", 8, 0, 23595929, [this] (int v) {
            const Timecode tc { v / 1000000, (v / 10000) % 100, (v / 100) % 100, v % 100 };
            if (tc.minutes > 59 || tc.seconds > 59 || tc.frames >= state.smpteFps)
            {
                message ("SMPTE Start", "Invalid time");
                return;
            }
            state.smpteStart = tc.toFrames (state.smpteFps);
            syncMode = SyncMode::Smpte;
            postSimple (Command::Type::SetSync, (float) state.smpteFps, (int) SyncMode::Smpte);
            postSimple (Command::Type::SetSmpteStart, 0.0f, state.smpteStart);
            changed();
            openSmpteMonitor();
        });
        p.line2 = [this] {
            const auto tc = Timecode::fromFrames (state.smpteStart, state.smpteFps);
            return fmt ("%02d:%02d:%02d:%02d", tc.hours, tc.minutes, tc.seconds, tc.frames);
        };
        open (std::move (p));
    }));
}

void Firmware::openSmpteMonitor()
{
    Prompt p;
    p.kind = Prompt::Kind::Screen;
    p.menu = Menu::Sync;
    p.line1 = [this] { return fmt ("SMPTE %d fps", state.smpteFps); };
    p.line2 = [this] {
        const auto& st = eng.status();
        if (! st.timecodeRunning.load())
            return std::string ("No timecode");
        const auto tc = Timecode::fromFrames (st.timecode.load(), state.smpteFps);
        return fmt ("In %02d:%02d:%02d:%02d", tc.hours, tc.minutes, tc.seconds, tc.frames);
    };
    p.onEnter = [this] { close(); message ("Sync", "SMPTE"); };
    open (std::move (p));
}

// ---------------------------------------------------------------------------
// Live sampling
// ---------------------------------------------------------------------------

float Firmware::inputDb() const
{
    const float level = eng.status().inputLevel.load();
    return level > 1.0e-6f ? 20.0f * std::log10 (level) : -99.0f;
}

std::string Firmware::vuBar (bool withThreshold) const
{
    // 16 cells, 3 dB each: -48 dB … 0 dB.
    const float db = inputDb();
    const int lit = std::clamp ((int) std::floor ((db + 48.0f) / 3.0f), 0, kLcdColumns);
    std::string bar (kLcdColumns, ' ');
    for (int i = 0; i < lit; ++i)
        bar[(size_t) i] = (char) 0x7F;
    if (withThreshold)
    {
        const int t = std::clamp ((int) std::floor ((state.thresholdDb + 48.0f) / 3.0f), 0, kLcdColumns - 1);
        bar[(size_t) t] = '|';
    }
    return bar;
}

void Firmware::openMeter (const std::string& title, bool thresholdEdit)
{
    Prompt p;
    p.kind = Prompt::Kind::Screen;
    p.menu = Menu::Sample;
    p.line1 = [this, title, thresholdEdit] {
        if (thresholdEdit)
            return fmt ("Threshold %+.0fdB", state.thresholdDb);
        const float db = inputDb();
        return leftRight (title + (inSource == 1 ? " PC" : " In"), db < -60.0f ? std::string ("---") : fmt ("%+.0fdB", db));
    };
    p.line2 = [this, thresholdEdit] { return vuBar (thresholdEdit); };
    if (! thresholdEdit) // ◀ ▶ switch between the audio input and the computer's audio
        p.onArrow = [this] (int) { setInputSource (inSource == 1 ? 0 : 1); };
    if (thresholdEdit)
    {
        p.onArrow = [this] (int dir) {
            state.thresholdDb = std::clamp (state.thresholdDb + dir, -48.0f, 0.0f);
            postSimple (Command::Type::SetThreshold, state.thresholdDb);
            changed();
        };
    }
    p.onEnter = [this] { close(); };
    open (std::move (p));
}

void Firmware::startSampling (bool force)
{
    postSimple (force ? Command::Type::ForceSampling : Command::Type::ArmSampling, state.sampleSeconds);

    Prompt p;
    p.kind = Prompt::Kind::Screen;
    p.menu = Menu::Sample;
    p.line1 = [this] {
        const auto& st = eng.status();
        const int s = st.samplerState.load();
        if (s == (int) SamplerState::Armed)
            return fmt ("Armed %s -> %s", inSource == 1 ? "PC" : "In", padLabel (sampleTarget).c_str());
        const int target = std::max (1, st.samplerTarget.load());
        return fmt ("Sampling %s %d%%", padLabel (sampleTarget).c_str(), st.samplerFrames.load() * 100 / target);
    };
    p.line2 = [this] { return vuBar (true); };
    p.onEnter = [this] { // cancel
        postSimple (Command::Type::CancelSampling);
        close();
        message ("Sampling", "Cancelled");
    };
    open (std::move (p));
}

void Firmware::finishSampling()
{
    std::vector<float> audio;
    if (! eng.takeCapture (audio))
        return;

    if (prompt.menu == Menu::Sample)
        close();

    SamplingOptions o;
    o.inputFilter = state.inputFilter;
    o.inputGainDb = 0.0f; // the Gain knob was already applied before the converter
    o.normalise = false;
    o.maxSeconds = state.sampleSeconds;
    auto sample = sampleFromAudio (audio.data(), audio.size(), eng.sampleRate(), o, "SAMPLE " + padLabel (sampleTarget));

    const int pad = sampleTarget;
    replaceSample (pad, std::move (sample));
    auto& prm = state.pads[(size_t) pad].params;
    prm.start = prm.end = prm.loopStart = 0;
    pushPad (pad);
    selectPad (pad);
    message ("Sampled " + padLabel (pad), fmt ("%.2fs  Mem %.1fs", padSeconds (pad), state.totalSampleSeconds()), 2200);
}

void Firmware::openSample()
{
    auto p = choicePrompt (Menu::Sample, fmt ("Sample -> %s", padLabel (sampleTarget).c_str()), kSampleNames, 7,
                           [this] (int c) { runSample (c + 1); });
    p.line1 = [this] { return fmt ("Sample -> %s", padLabel (sampleTarget).c_str()); };
    stickyMenu = Menu::Sample;
    open (std::move (p));
}

void Firmware::runSample (int fn)
{
    switch (fn)
    {
        case 2:
            open (padPrompt (Menu::Sample, "Assign Voice", "Hit pad", [this] (int pad) {
                sampleTarget = pad;
                message ("Sample To", padName (pad));
            }));
            break;

        case 1:
            openMeter ("VU", false);
            break;

        case 3:
            openMeter (fmt ("Gain %+d", (int) state.inputGainDb), false);
            break;

        case 4:
            openMeter ("Threshold", true);
            break;

        case 7:
            startSampling (false);
            break;

        case 9:
            startSampling (true);
            break;

        case 5:
        {
            auto p = numberPrompt (Menu::Sample, "Sample Length", "Tenths ", 2, 1, 25, [this] (int tenths) {
                state.sampleSeconds = tenths / 10.0f;
                changed();
                message ("Sample Length", fmt ("%.1f seconds", state.sampleSeconds));
            });
            p.line2 = [this] { return fmt ("%.1f sec (1-25)", state.sampleSeconds); };
            p.onArrow = [this] (int dir) {
                state.sampleSeconds = std::clamp (state.sampleSeconds + dir * 0.1f, 0.1f, (float) kMaxSampleSeconds);
            };
            open (std::move (p));
            break;
        }

        case 6:
            open (padPrompt (Menu::Sample, "Re-Sample", "Hit pad", [this] (int pad) {
                const auto& src = state.pads[(size_t) pad].sample;
                if (src == nullptr)
                {
                    message ("Re-Sample", padLabel (pad) + " is empty");
                    return;
                }
                const float tune = state.pads[(size_t) pad].params.tune;
                open (yesNoPrompt (Menu::Sample, fmt ("Re-sample %+.1f", tune), "into pitch? 9/7", [this, pad, tune] (bool yes) {
                    if (! yes)
                        return;
                    const auto& s = state.pads[(size_t) pad].sample;
                    const double ratio = std::pow (2.0, tune / 12.0);
                    const auto n = std::min ((size_t) (s->size() / ratio), (size_t) (kMaxSampleSeconds * kNativeSampleRate));
                    auto out = std::make_shared<SampleData>();
                    out->name = s->name;
                    out->pcm.resize (n);
                    for (size_t i = 0; i < n; ++i) // the same zero-order-hold reading as playback
                        out->pcm[i] = s->pcm[std::min (s->size() - 1, (size_t) ((double) i * ratio))];
                    auto& prm = state.pads[(size_t) pad].params;
                    prm.tune = 0.0f;
                    prm.start = prm.end = prm.loopStart = 0;
                    replaceSample (pad, std::move (out));
                    pushPad (pad);
                    message ("Re-Sampled", fmt ("%s %.2fs", padLabel (pad).c_str(), padSeconds (pad)));
                }));
            }));
            break;

        case 8:
            message ("Load File", "Choose a file...", 60000);
            host.requestFile (DiskAction::ImportSample);
            break;

        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// Programming: segment mode (lower labels)
// ---------------------------------------------------------------------------

void Firmware::copySegment (int from, int to, bool append)
{
    {
        auto& store = eng.sequences();
        ScopedSpinLock sl (store.lock);
        const auto src = store.segments[(size_t) from];
        auto& dst = store.segments[(size_t) to];

        if (! append || dst.isEmpty())
        {
            dst = src;
        }
        else
        {
            const int offset = dst.lengthTicks();
            dst.bars = std::min (kMaxBars, dst.bars + src.bars * src.beatsPerBar / std::max (1, dst.beatsPerBar));
            for (int i = 0; i < src.numEvents; ++i)
            {
                auto e = src.events[(size_t) i];
                e.tick += offset;
                if (e.tick < dst.lengthTicks())
                    dst.insert (e);
            }
        }
    }
    changed();
}

void Firmware::openStepProgram()
{
    stepProgram = false;
    Prompt p;
    p.kind = Prompt::Kind::Screen;
    p.menu = Menu::Programming;
    p.line1 = [this] {
        int beats = 4, grid = kPpqn / 4;
        {
            ScopedSpinLock sl (eng.sequences().lock);
            const auto& seg = eng.sequences().segments[(size_t) segment];
            beats = seg.beatsPerBar;
            grid = quantizeTicks (seg.quantize) > 0 ? quantizeTicks (seg.quantize) : kPpqn / 4;
        }
        const int bar = stepCursor / (beats * kPpqn) + 1;
        const int beat = (stepCursor / kPpqn) % beats + 1;
        const int sub = (stepCursor % kPpqn) / grid + 1;
        return fmt ("Step %02d %02d.%d.%d", segment, bar, beat, sub);
    };
    p.line2 = [this] {
        std::string pads;
        ScopedSpinLock sl (eng.sequences().lock);
        const auto& seg = eng.sequences().segments[(size_t) segment];
        for (int i = 0; i < seg.numEvents; ++i)
            if (seg.events[(size_t) i].tick == stepCursor)
                pads += padLabel (seg.events[(size_t) i].pad) + " ";
        return pads.empty() ? std::string ("- hit pads -") : pads;
    };
    p.onArrow = [this] (int dir) {
        ScopedSpinLock sl (eng.sequences().lock);
        const auto& seg = eng.sequences().segments[(size_t) segment];
        const int grid = quantizeTicks (seg.quantize) > 0 ? quantizeTicks (seg.quantize) : kPpqn / 4;
        const int len = seg.lengthTicks();
        stepCursor = ((stepCursor / grid + dir) * grid % len + len) % len;
    };
    p.onEnter = [this] {
        close();
        message ("Step Program", "Done", 800);
    };
    open (std::move (p));
    stepProgram = true;
    host.openStepEditor();
}

void Firmware::segmentButton (const std::string& id)
{
    if (id == "trigger") // Metronome
    {
        int current = 0;
        for (size_t i = 1; i < kMetronomeTicks.size(); ++i)
            if (state.metronome && kMetronomeTicks[i] == state.metronomeTicks)
                current = (int) i;
        // Whatever the engine had, it now follows what the LCD shows.
        postSimple (Command::Type::SetMetronome, state.metronome ? 1.0f : 0.0f, state.metronomeTicks);
        auto p = choicePrompt (Menu::Programming, "Metronome", kMetronomeNames, current, [this] (int c) {
            state.metronome = c > 0;
            if (c > 0)
                state.metronomeTicks = kMetronomeTicks[(size_t) c];
            postSimple (Command::Type::SetMetronome, state.metronome ? 1.0f : 0.0f, state.metronomeTicks);
            changed();
        }, true);
        // Pressing the button with the metronome off switches it straight on (1/4).
        if (! state.metronome)
        {
            p.choice = 1;
            p.onChoice (1);
        }
        open (std::move (p));
    }
    else if (id == "repeat") // Swing
    {
        int swing = 50;
        {
            ScopedSpinLock sl (eng.sequences().lock);
            swing = eng.sequences().segments[(size_t) segment].swing;
        }
        std::vector<std::string> names;
        int current = 0;
        for (size_t i = 0; i < kSwingValues.size(); ++i)
        {
            names.push_back (fmt ("%d %d%%", (int) i + 1, kSwingValues[i]));
            if (kSwingValues[i] == swing)
                current = (int) i;
        }
        open (choicePrompt (Menu::Programming, fmt ("Swing Seg %02d", segment), names, current, [this] (int c) {
            {
                ScopedSpinLock sl (eng.sequences().lock);
                eng.sequences().segments[(size_t) segment].swing = kSwingValues[(size_t) c];
            }
            changed();
        }, true));
    }
    else if (id == "subsong") // Copy
    {
        const int from = segment;
        open (numberPrompt (Menu::Programming, fmt ("Copy Seg %02d to", from), "Segment ", 2, 0, kNumSegments - 1,
                            [this, from] (int to) {
                                if (to == from)
                                {
                                    message ("Copy", "Same segment");
                                    return;
                                }
                                bool empty = true;
                                {
                                    ScopedSpinLock sl (eng.sequences().lock);
                                    empty = eng.sequences().segments[(size_t) to].isEmpty();
                                }
                                if (empty)
                                {
                                    copySegment (from, to, false);
                                    message ("Copied", fmt ("Seg %02d -> %02d", from, to));
                                    return;
                                }
                                open (choicePrompt (Menu::Programming, fmt ("Seg %02d not empty", to), { "1 Replace", "2 Append" }, 0,
                                                    [this, from, to] (int c) {
                                                        copySegment (from, to, c == 1);
                                                        message (c == 1 ? "Appended" : "Copied", fmt ("Seg %02d -> %02d", from, to));
                                                    }));
                            }));
    }
    else if (id == "end") // Time signature
    {
        auto p = numberPrompt (Menu::Programming, fmt ("Time Sig Seg %02d", segment), "", 2, 1, 16, [this] (int beats) {
            {
                ScopedSpinLock sl (eng.sequences().lock);
                auto& s = eng.sequences().segments[(size_t) segment];
                s.beatsPerBar = beats;
                s.trimToLength();
            }
            changed();
            message ("Time Signature", fmt ("%d/4", beats));
        });
        p.line2 = [this] {
            ScopedSpinLock sl (eng.sequences().lock);
            return fmt ("%d/4", eng.sequences().segments[(size_t) segment].beatsPerBar);
        };
        p.onArrow = [this] (int dir) {
            {
                ScopedSpinLock sl (eng.sequences().lock);
                auto& s = eng.sequences().segments[(size_t) segment];
                s.beatsPerBar = std::clamp (s.beatsPerBar + dir, 1, 16);
                s.trimToLength();
            }
            changed();
        };
        open (std::move (p));
    }
    else if (id == "insert") // Segment length
    {
        auto p = numberPrompt (Menu::Programming, fmt ("Seg %02d Length", segment), "Bars ", 2, 1, kMaxBars, [this] (int bars) {
            {
                ScopedSpinLock sl (eng.sequences().lock);
                auto& s = eng.sequences().segments[(size_t) segment];
                s.bars = bars;
                s.trimToLength();
            }
            changed();
            message (fmt ("Seg %02d Length", segment), fmt ("%d bars", bars));
        });
        p.line2 = [this] {
            ScopedSpinLock sl (eng.sequences().lock);
            return fmt ("Bars %02d", eng.sequences().segments[(size_t) segment].bars);
        };
        p.onArrow = [this] (int dir) {
            {
                ScopedSpinLock sl (eng.sequences().lock);
                auto& s = eng.sequences().segments[(size_t) segment];
                s.bars = std::clamp (s.bars + dir, 1, kMaxBars);
                s.trimToLength();
            }
            changed();
        };
        open (std::move (p));
    }
    else if (id == "delete") // Erase
    {
        Prompt p;
        p.kind = Prompt::Kind::Screen;
        p.menu = Menu::Programming;
        p.title = fmt ("Erase Seg %02d", segment);
        p.line2 = [this] { return playing() ? std::string ("Hold pads") : std::string ("Pad / Ent=All"); };
        p.onEnter = [this] {
            open (yesNoPrompt (Menu::Programming, fmt ("Erase Seg %02d?", segment), "All notes 9/7", [this] (bool yes) {
                if (! yes)
                    return;
                {
                    ScopedSpinLock sl (eng.sequences().lock);
                    eng.sequences().segments[(size_t) segment].clear();
                }
                changed();
                message ("Erased", fmt ("Segment %02d", segment));
            }));
        };
        open (std::move (p));
        eraseMode = true;
    }
    else if (id == "tempoChange") // Auto correct
    {
        Quantize q = Quantize::Sixteenth;
        {
            ScopedSpinLock sl (eng.sequences().lock);
            q = eng.sequences().segments[(size_t) segment].quantize;
        }
        std::vector<std::string> names;
        for (int i = 0; i < kNumQuantize; ++i)
            names.push_back (fmt ("%d %s", i + 1, i == 0 ? "Off" : quantizeName ((Quantize) i)));
        open (choicePrompt (Menu::Programming, fmt ("Auto Correct %02d", segment), names, (int) q, [this] (int c) {
            {
                ScopedSpinLock sl (eng.sequences().lock);
                eng.sequences().segments[(size_t) segment].quantize = (Quantize) c;
            }
            changed();
        }, true));
    }
    else if (id == "mixChange") // Step program
    {
        stepCursor = 0;
        openStepProgram();
    }
}

// ---------------------------------------------------------------------------
// Programming: song mode (upper labels)
// ---------------------------------------------------------------------------

void Firmware::insertSongStep (const SongStep& s)
{
    bool ok = false;
    {
        ScopedSpinLock sl (eng.sequences().lock);
        auto& sng = eng.sequences().songs[(size_t) song];
        songCursor = std::min (songCursor, sng.length);
        ok = sng.insert (songCursor, s);
    }
    if (! ok)
    {
        message ("Song Full");
        return;
    }
    message (fmt ("Step %02d", songCursor + 1), describe (s), 900);
    ++songCursor;
    changed();
}

void Firmware::songButton (const std::string& id)
{
    if (playing() && id != "trigger")
    {
        message ("Song Edit", "Stop first");
        return;
    }

    if (id == "trigger")
    {
        if (playing())
        {
            postSimple (Command::Type::SongContinue);
            return;
        }
        insertSongStep ({ SongStep::Type::Trigger, 0, 0 });
    }
    else if (id == "repeat")
    {
        open (choicePrompt (Menu::Programming, "Repeat", { "1 Repeat Start", "2 Repeat End" }, 0, [this] (int c) {
            if (c == 1)
            {
                insertSongStep ({ SongStep::Type::RepeatEnd, 0, 0 });
                return;
            }
            open (numberPrompt (Menu::Programming, "Repeat Start", "Times ", 2, 2, 99, [this] (int n) {
                insertSongStep ({ SongStep::Type::RepeatStart, (uint8_t) n, 0 });
            }));
        }));
    }
    else if (id == "subsong")
    {
        open (numberPrompt (Menu::Programming, "Subsong", "Song ", 2, 0, kNumSongs - 1, [this] (int s) {
            if (s == song)
            {
                message ("Subsong", "Not itself");
                return;
            }
            insertSongStep ({ SongStep::Type::Subsong, (uint8_t) s, 0 });
        }));
    }
    else if (id == "end")
    {
        open (choicePrompt (Menu::Programming, "End", { "1 End: Stop", "2 End: Loop" }, 0, [this] (int c) {
            insertSongStep ({ SongStep::Type::End, (uint8_t) c, 0 });
        }));
    }
    else if (id == "insert")
    {
        open (numberPrompt (Menu::Programming, fmt ("Insert at %02d", songCursor + 1), "Segment ", 2, 0, kNumSegments - 1,
                            [this] (int seg) { insertSongStep (SongStep::segment (seg)); }));
    }
    else if (id == "delete")
    {
        std::string what;
        {
            ScopedSpinLock sl (eng.sequences().lock);
            const auto& s = eng.sequences().songs[(size_t) song];
            if (songCursor >= s.length)
            {
                message ("Delete", "No step here");
                return;
            }
            what = describe (s.steps[(size_t) songCursor]);
        }
        open (yesNoPrompt (Menu::Programming, fmt ("Delete Step %02d", songCursor + 1), what + " 9/7", [this] (bool yes) {
            if (! yes)
                return;
            {
                ScopedSpinLock sl (eng.sequences().lock);
                eng.sequences().songs[(size_t) song].remove (songCursor);
            }
            changed();
            message ("Step Deleted", fmt ("Step %02d", songCursor + 1), 900);
        }));
    }
    else if (id == "tempoChange")
    {
        auto p = numberPrompt (Menu::Programming, "Tempo Change", "", 3, (int) kMinTempo, (int) kMaxTempo, [this] (int bpm) {
            insertSongStep ({ SongStep::Type::TempoChange, 0, (uint16_t) (bpm * 10) });
        });
        p.line2 = [this] { return fmt ("%.0f BPM", state.tempo); };
        open (std::move (p));
    }
    else if (id == "mixChange")
    {
        open (numberPrompt (Menu::Programming, "Mix Change", "Mix # ", 1, 1, kNumMixes, [this] (int m) {
            insertSongStep ({ SongStep::Type::MixChange, (uint8_t) (m - 1), 0 });
        }));
    }
}

} // namespace rk

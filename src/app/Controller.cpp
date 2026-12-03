// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Controller.h"

#include <algorithm>

namespace rk
{
namespace
{
juce::String fit (const juce::String& s)
{
    return s.substring (0, Controller::kLcdColumns).paddedRight (' ', Controller::kLcdColumns);
}

juce::String leftRight (const juce::String& left, const juce::String& right)
{
    const int space = juce::jmax (1, Controller::kLcdColumns - right.length());
    return fit (left.substring (0, space - 1).paddedRight (' ', space) + right);
}

juce::String two (int v) { return juce::String (v).paddedLeft ('0', 2); }

juce::String padLabel (int pad)
{
    return juce::String::charToString ((juce::juce_wchar) ('A' + padBank (pad))) + juce::String (padChannel (pad) + 1);
}

juce::String signedTune (float t)
{
    return (t >= 0.0f ? "+" : "") + juce::String (t, 1);
}

bool isSegmentButton (const juce::String& id)
{
    static const juce::StringArray ids { "trigger", "repeat", "subsong", "end", "insert", "delete", "tempoChange", "mixChange" };
    return ids.contains (id);
}
} // namespace

Controller::Controller (AudioHost& h) : host (h)
{
    host.onDeviceStarted = [this] { resyncEngine(); };
    resyncEngine();
    startTimerHz (20);
}

Controller::~Controller()
{
    host.onDeviceStarted = nullptr;
}

// ---------------------------------------------------------------------------
// Engine plumbing
// ---------------------------------------------------------------------------

bool Controller::post (const Command& c)
{
    if (engine().postFromUi (c))
        return true;
    needsResync = true;
    return false;
}

void Controller::pushPad (int pad)
{
    Command c;
    c.type = Command::Type::SetPadParams;
    c.index = pad;
    c.pad = state.pads[(size_t) pad].params;
    post (c);
}

void Controller::pushChannel (int channel)
{
    Command c;
    c.type = Command::Type::SetChannel;
    c.index = channel;
    c.channel = state.channels[(size_t) channel];
    post (c);
}

void Controller::pushSample (int pad)
{
    Command c;
    c.type = Command::Type::SetSample;
    c.index = pad;
    c.sample = state.pads[(size_t) pad].sample.get();
    post (c);
}

void Controller::resyncEngine()
{
    needsResync = false;

    for (int p = 0; p < kNumPads; ++p)
    {
        pushSample (p);
        pushPad (p);
    }
    for (int ch = 0; ch < kNumChannels; ++ch)
        pushChannel (ch);

    auto simple = [this] (Command::Type t, float value, int index = 0) {
        Command c;
        c.type = t;
        c.value = value;
        c.index = index;
        post (c);
    };
    simple (Command::Type::SetTempo, (float) state.tempo);
    simple (Command::Type::SetMasterVolume, state.masterVolume);
    simple (Command::Type::SetMetronomeVolume, state.metronomeVolume);
    simple (Command::Type::SetMetronome, state.metronome ? 1.0f : 0.0f);
    simple (Command::Type::SelectSegment, 0.0f, segment);

    // Anything retired before now may still be referenced until this resync is processed.
    for (auto& r : retired)
        r.first = engine().uiCommandsPosted();
}

void Controller::releaseRetiredSamples()
{
    if (needsResync)
        return;
    const auto processed = engine().status().uiCommandsProcessed.load (std::memory_order_acquire);
    retired.erase (std::remove_if (retired.begin(), retired.end(),
                                   [processed] (const auto& r) { return r.first <= processed; }),
                   retired.end());
}

void Controller::timerCallback()
{
    if (needsResync)
        resyncEngine();
    releaseRetiredSamples();
}

void Controller::markDirty()
{
    if (! dirty)
    {
        dirty = true;
        if (onStateChanged)
            onStateChanged();
    }
}

// ---------------------------------------------------------------------------
// LCD
// ---------------------------------------------------------------------------

void Controller::message (const juce::String& line1, const juce::String& line2, int ms)
{
    msgLine1 = line1;
    msgLine2 = line2;
    msgUntil = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
}

juce::String Controller::padName (int pad) const
{
    const auto& s = state.pads[(size_t) pad].sample;
    return padLabel (pad) + " " + (s != nullptr ? juce::String (s->name) : juce::String ("(EMPTY)"));
}

juce::String Controller::idleLine (int line) const
{
    const auto& st = engine().status();
    const bool playing = st.playing.load();

    if (line == 0)
    {
        juce::String tempoText = juce::String (state.tempo, 1) + "BPM";
        if (midiSync)
        {
            const float ext = st.externalTempo.load();
            tempoText = (ext > 0.0f ? juce::String (ext, 1) : juce::String ("---")) + "EXT";
        }

        if (songMode)
        {
            int length = 0;
            {
                ScopedSpinLock sl (engine().sequences().lock);
                length = engine().sequences().songLength;
            }
            const int step = playing ? st.songStep.load() + 1 : 0;
            return leftRight ("SONG " + two (step) + "/" + two (length), tempoText);
        }

        const int seg = playing ? st.segment.load() : segment;
        return leftRight ("SEG " + two (seg + 1), tempoText);
    }

    const bool rec = st.recording.load();
    if (playing)
    {
        int beats = 4;
        {
            ScopedSpinLock sl (engine().sequences().lock);
            beats = engine().sequences().segments[(size_t) st.segment.load()].beatsPerBar;
        }
        const int tick = st.tick.load();
        const int bar = tick / (beats * kPpqn) + 1;
        const int beat = (tick / kPpqn) % beats + 1;
        return leftRight ("BAR " + two (bar) + "." + juce::String (beat), rec ? "REC" : "");
    }

    return leftRight (padName (selected), rec ? "REC" : "");
}

juce::String Controller::lcdLine (int line) const
{
    if (juce::Time::getMillisecondCounter() < msgUntil)
        return fit (line == 0 ? msgLine1 : msgLine2);

    if (mode == Mode::Idle)
        return idleLine (line);

    const auto cursor = keypad + "_";
    Segment seg;
    {
        ScopedSpinLock sl (engine().sequences().lock);
        const auto& s = engine().sequences().segments[(size_t) segment];
        seg.bars = s.bars;
        seg.beatsPerBar = s.beatsPerBar;
    }

    juce::String l1 = modeLine1, l2 = modeLine2;
    switch (mode)
    {
        case Mode::Tempo:
            l2 = keypad.isEmpty() ? juce::String (state.tempo, 1) + " BPM" : cursor;
            break;
        case Mode::SegmentLength:
            l1 = "LENGTH SEG " + two (segment + 1);
            l2 = "BARS " + (keypad.isEmpty() ? two (seg.bars) : cursor);
            break;
        case Mode::TimeSignature:
            l1 = "TIME SIG SEG " + two (segment + 1);
            l2 = (keypad.isEmpty() ? juce::String (seg.beatsPerBar) : cursor) + "/4";
            break;
        case Mode::Copy:
            l1 = "COPY SEG " + two (copySource + 1) + " TO";
            l2 = "SEG #" + cursor;
            break;
        case Mode::SongInsert:
            l2 = "SEG #" + cursor;
            break;
        case Mode::SongRepeat:
            l2 = "TIMES " + cursor;
            break;
        case Mode::SelectSegment:
            l2 = "SEG #" + cursor;
            break;
        case Mode::MidiParams:
        {
            const int ch = host.midiChannel.load();
            l2 = "NOTE " + juce::String (host.midiBaseNote.load()) + " CH " + (ch == 0 ? juce::String ("OMNI") : juce::String (ch));
            break;
        }
        case Mode::Setup:
            l2 = keypad.isEmpty() ? modeLine2 : "FUNCTION " + cursor;
            break;
        case Mode::Erase:
            l1 = "ERASE SEG " + two (segment + 1);
            break;
        case Mode::Idle:
        case Mode::Disk:
        case Mode::Sync:
        case Mode::Sample:
            break;
    }

    return fit (line == 0 ? l1 : l2);
}

// ---------------------------------------------------------------------------
// Modes
// ---------------------------------------------------------------------------

void Controller::enterMode (Mode m, const juce::String& line1, const juce::String& line2)
{
    mode = m;
    modeLine1 = line1;
    modeLine2 = line2;
    keypad.clear();
    msgUntil = 0;
}

void Controller::leaveMode()
{
    mode = Mode::Idle;
    keypad.clear();
}

void Controller::buttonDown (const juce::String& id)
{
    if (id.startsWith ("key"))
    {
        keypadDigit (id.getTrailingIntValue());
        return;
    }

    if (id == "runStop")
    {
        Command c;
        c.type = engine().status().playing.load() ? Command::Type::Stop : Command::Type::Play;
        post (c);
        if (c.type == Command::Type::Play && songMode && engine().sequences().songLength == 0)
            message ("SONG IS EMPTY", "INSERT SEGMENTS");
        return;
    }

    if (id == "record")
    {
        Command c;
        c.type = Command::Type::SetRecord;
        c.value = engine().status().recording.load() ? 0.0f : 1.0f;
        post (c);
        return;
    }

    if (id == "tapRepeat")  { tapTempo(); return; }
    if (id == "left")       { arrow (-1); return; }
    if (id == "right")      { arrow (1); return; }
    if (id == "enter")      { enter(); return; }

    if (id == "bank")
    {
        bank = (bank + 1) % kNumBanks;
        selected = bank * kPadsPerBank + padChannel (selected);
        message ("BANK " + juce::String::charToString ((juce::juce_wchar) ('A' + bank)), padName (selected));
        return;
    }

    if (id == "perfMode")
    {
        faders = faders == FaderMode::Mix ? FaderMode::Tune : faders == FaderMode::Tune ? FaderMode::Decay : FaderMode::Mix;
        message ("FADERS:", faders == FaderMode::Mix ? "MIX VOLUME" : faders == FaderMode::Tune ? "TUNE BANK " : "DECAY BANK ");
        if (faders != FaderMode::Mix)
            msgLine2 << juce::String::charToString ((juce::juce_wchar) ('A' + bank));
        return;
    }

    if (id == "progMode")
    {
        songMode = ! songMode;
        Command c;
        c.type = Command::Type::SetPlayMode;
        c.index = (int) (songMode ? PlayMode::Song : PlayMode::Segment);
        post (c);
        leaveMode();
        message (songMode ? "SONG MODE" : "SEGMENT MODE");
        return;
    }

    if (id == "tempo")  { enterMode (Mode::Tempo, "TEMPO"); return; }
    if (id == "setup")  { enterMode (Mode::Setup, "SET-UP", "SELECT 11-23"); return; }
    if (id == "disk")   { enterMode (Mode::Disk, "DISK", "1 SAVE 3 LOAD 5 SND"); return; }
    if (id == "sync")
    {
        enterMode (Mode::Sync, "SYNC 1=INT 2=MIDI", "");
        return;
    }
    if (id == "sample")
    {
        enterMode (Mode::Sample, "SAMPLE TO " + padLabel (selected), "ENTER=LOAD FILE");
        return;
    }

    if (isSegmentButton (id))
    {
        if (songMode)
            handleSongButton (id);
        else
            handleSegmentButton (id);
    }
}

void Controller::buttonUp (const juce::String&) {}

void Controller::handleSegmentButton (const juce::String& id)
{
    leaveMode();

    if (id == "trigger") // Metronome
    {
        state.metronome = ! state.metronome;
        Command c;
        c.type = Command::Type::SetMetronome;
        c.value = state.metronome ? 1.0f : 0.0f;
        post (c);
        message ("METRONOME", state.metronome ? "ON" : "OFF");
    }
    else if (id == "repeat") // Swing
    {
        int swing = 50;
        editSegment ([&] (Segment& s) {
            auto it = std::find (kSwingValues.begin(), kSwingValues.end(), s.swing);
            const auto idx = it == kSwingValues.end() ? 0 : (size_t) (it - kSwingValues.begin() + 1) % kSwingValues.size();
            s.swing = kSwingValues[idx];
            swing = s.swing;
        });
        message ("SWING SEG " + two (segment + 1), juce::String (swing) + "%");
    }
    else if (id == "subsong") // Copy
    {
        copySource = segment;
        enterMode (Mode::Copy, "COPY");
    }
    else if (id == "end") // Time signature
    {
        enterMode (Mode::TimeSignature, "TIME SIGNATURE");
    }
    else if (id == "insert") // Segment length
    {
        enterMode (Mode::SegmentLength, "SEGMENT LENGTH");
    }
    else if (id == "delete") // Erase
    {
        enterMode (Mode::Erase, "ERASE", "HIT PADS TO ERASE");
    }
    else if (id == "tempoChange") // Auto correct
    {
        Quantize q = Quantize::Off;
        editSegment ([&] (Segment& s) {
            s.quantize = (Quantize) (((int) s.quantize + 1) % ((int) Quantize::ThirtySecondTriplet + 1));
            q = s.quantize;
        });
        message ("AUTO CORRECT", quantizeName (q));
    }
    else if (id == "mixChange") // Step program
    {
        if (onOpenStepEditor)
            onOpenStepEditor();
        message ("STEP PROGRAM", "SEG " + two (segment + 1));
    }
}

void Controller::handleSongButton (const juce::String& id)
{
    leaveMode();
    auto& store = engine().sequences();

    if (id == "insert")
    {
        enterMode (Mode::SongInsert, "SONG INSERT");
    }
    else if (id == "delete")
    {
        int len = 0;
        {
            ScopedSpinLock sl (store.lock);
            if (store.songLength > 0)
                --store.songLength;
            len = store.songLength;
        }
        markDirty();
        message ("DELETED LAST", "SONG STEPS " + two (len));
    }
    else if (id == "repeat")
    {
        enterMode (Mode::SongRepeat, "REPEAT LAST STEP");
    }
    else if (id == "end")
    {
        juce::String summary;
        {
            ScopedSpinLock sl (store.lock);
            for (int i = 0; i < store.songLength && summary.length() < 16; ++i)
                summary << two (store.song[(size_t) i].segment + 1) << "x" << (int) store.song[(size_t) i].repeats << " ";
        }
        message ("SONG", summary.isEmpty() ? juce::String ("(EMPTY)") : summary, 2500);
    }
    else
    {
        message ("NOT AVAILABLE", "IN THIS VERSION");
    }
}

void Controller::keypadDigit (int digit)
{
    switch (mode)
    {
        case Mode::Idle:
            enterMode (Mode::SelectSegment, "SELECT SEGMENT");
            keypad = juce::String (digit);
            return;

        case Mode::Setup:
        {
            keypad << digit;
            if (keypad.length() < 2)
                return;
            const int fn = keypad.getIntValue();
            leaveMode();
            switch (fn)
            {
                case 14:
                    dynamicPads = ! dynamicPads;
                    message ("DYNAMIC BUTTONS", dynamicPads ? "ON" : "OFF");
                    break;
                case 18:
                    faders = faders == FaderMode::Decay ? FaderMode::Tune : FaderMode::Decay;
                    message ("FADERS SELECT", faders == FaderMode::Tune ? "TUNE" : "DECAY");
                    break;
                case 20:
                    clearPad (selected);
                    message ("DELETE SOUND", padLabel (selected) + " CLEARED");
                    break;
                case 22:
                    enterMode (Mode::MidiParams, "MIDI BASE NOTE");
                    break;
                case 23:
                    inputFilter = ! inputFilter;
                    message ("INPUT FILTER", inputFilter ? "ON (CLEAN)" : "OFF (ALIASING)");
                    break;
                default:
                    message ("SET-UP " + juce::String (fn), "NOT AVAILABLE");
                    break;
            }
            return;
        }

        case Mode::Disk:
            leaveMode();
            if (digit == 1 || digit == 2 || digit == 0)      saveProject (false);
            else if (digit == 3)                             openProject();
            else if (digit == 5 || digit == 6)               chooseSoundForPad (selected);
            else                                             message ("DISK " + juce::String (digit), "NOT AVAILABLE");
            return;

        case Mode::Sync:
        {
            leaveMode();
            if (digit == 1 || digit == 2)
            {
                Command c;
                c.type = Command::Type::SetSync;
                c.index = (int) (digit == 2 ? SyncMode::MidiClock : SyncMode::Internal);
                post (c);
                midiSync = digit == 2;
                message ("SYNC", digit == 2 ? "MIDI CLOCK" : "INTERNAL");
            }
            else
            {
                message ("SYNC " + juce::String (digit), "NOT AVAILABLE");
            }
            return;
        }

        case Mode::Tempo:
            if (keypad.length() < 3)
                keypad << digit;
            return;

        case Mode::SegmentLength:
        case Mode::TimeSignature:
        case Mode::Copy:
        case Mode::SongInsert:
        case Mode::SongRepeat:
        case Mode::SelectSegment:
            if (keypad.length() < 2)
                keypad << digit;
            return;

        case Mode::Sample:
        case Mode::Erase:
        case Mode::MidiParams:
            return;
    }
}

void Controller::enter()
{
    const int n = keypadNumber();
    auto& store = engine().sequences();

    switch (mode)
    {
        case Mode::Tempo:
            if (n > 0)
                setTempo (n);
            break;

        case Mode::SegmentLength:
            if (n > 0)
                editSegment ([&] (Segment& s) { s.bars = juce::jlimit (1, kMaxBars, n); s.trimToLength(); });
            break;

        case Mode::TimeSignature:
            if (n > 0)
                editSegment ([&] (Segment& s) { s.beatsPerBar = juce::jlimit (1, 12, n); s.trimToLength(); });
            break;

        case Mode::Copy:
            if (n >= 1 && n <= kNumSegments)
            {
                {
                    ScopedSpinLock sl (store.lock);
                    store.segments[(size_t) n - 1] = store.segments[(size_t) copySource];
                }
                markDirty();
                leaveMode();
                message ("COPIED SEG " + two (copySource + 1), "TO SEG " + two (n));
                return;
            }
            break;

        case Mode::SongInsert:
            if (n >= 1 && n <= kNumSegments)
            {
                int len = 0;
                {
                    ScopedSpinLock sl (store.lock);
                    if (store.songLength < kMaxSongSteps)
                        store.song[(size_t) store.songLength++] = { (uint8_t) (n - 1), 1 };
                    len = store.songLength;
                }
                markDirty();
                keypad.clear();
                message ("STEP " + two (len) + " = SEG " + two (n), "NEXT SEG # / ENTER", 900);
                return; // stay in insert mode for the next step
            }
            break;

        case Mode::SongRepeat:
            if (n >= 1)
            {
                {
                    ScopedSpinLock sl (store.lock);
                    if (store.songLength > 0)
                        store.song[(size_t) store.songLength - 1].repeats = (uint8_t) juce::jlimit (1, 99, n);
                }
                markDirty();
            }
            break;

        case Mode::SelectSegment:
            if (n >= 1 && n <= kNumSegments)
                selectSegment (n - 1);
            break;

        case Mode::Sample:
            leaveMode();
            chooseSoundForPad (selected);
            return;

        case Mode::Idle:
        case Mode::Setup:
        case Mode::Disk:
        case Mode::Sync:
        case Mode::Erase:
        case Mode::MidiParams:
            break;
    }

    leaveMode();
}

void Controller::arrow (int direction)
{
    switch (mode)
    {
        case Mode::Idle:
            selectSegment (juce::jlimit (0, kNumSegments - 1, segment + direction));
            break;
        case Mode::Tempo:
            keypad.clear();
            setTempo (state.tempo + direction);
            break;
        case Mode::SegmentLength:
            keypad.clear();
            editSegment ([&] (Segment& s) { s.bars = juce::jlimit (1, kMaxBars, s.bars + direction); s.trimToLength(); });
            break;
        case Mode::TimeSignature:
            keypad.clear();
            editSegment ([&] (Segment& s) { s.beatsPerBar = juce::jlimit (1, 12, s.beatsPerBar + direction); s.trimToLength(); });
            break;
        case Mode::MidiParams:
            host.midiBaseNote = juce::jlimit (0, 127 - kNumPads + 1, host.midiBaseNote.load() + direction);
            break;
        case Mode::Setup:
        case Mode::Disk:
        case Mode::Sync:
        case Mode::Sample:
        case Mode::Copy:
        case Mode::Erase:
        case Mode::SongInsert:
        case Mode::SongRepeat:
        case Mode::SelectSegment:
            break;
    }
}

void Controller::setTempo (double bpm)
{
    state.tempo = juce::jlimit (kMinTempo, kMaxTempo, std::round (bpm * 10.0) / 10.0);
    Command c;
    c.type = Command::Type::SetTempo;
    c.value = (float) state.tempo;
    post (c);
    markDirty();
}

void Controller::tapTempo()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (numTaps > 0 && now - taps[(size_t) (numTaps - 1) % taps.size()] > 2.0)
        numTaps = 0;

    taps[(size_t) numTaps % taps.size()] = now;
    ++numTaps;

    if (numTaps >= 2)
    {
        const int n = juce::jmin (numTaps, (int) taps.size());
        const double first = taps[(size_t) (numTaps - n) % taps.size()];
        const double interval = (now - first) / (n - 1);
        if (interval > 0.0)
            setTempo (60.0 / interval);
    }
    message ("TAP TEMPO", juce::String (state.tempo, 1) + " BPM", 1000);
}

void Controller::selectSegment (int s)
{
    segment = juce::jlimit (0, kNumSegments - 1, s);
    Command c;
    c.type = Command::Type::SelectSegment;
    c.index = segment;
    post (c);
}

// ---------------------------------------------------------------------------
// Pads, faders, knobs, LEDs
// ---------------------------------------------------------------------------

void Controller::selectPad (int pad)
{
    selected = juce::jlimit (0, kNumPads - 1, pad);
    bank = padBank (selected);
}

void Controller::padDown (int padInBank, int velocity)
{
    const int pad = bank * kPadsPerBank + juce::jlimit (0, kPadsPerBank - 1, padInBank);
    selected = pad;

    if (mode == Mode::Erase)
    {
        editSegment ([pad] (Segment& s) { s.clearPad (pad); });
        message ("ERASED " + padLabel (pad), "SEG " + two (segment + 1), 800);
        return;
    }

    Command c;
    c.type = Command::Type::TriggerPad;
    c.index = pad;
    c.velocity = dynamicPads ? velocity : 127;
    c.live = true;
    post (c);

    if (engine().status().recording.load() && engine().status().playing.load())
        markDirty();
}

void Controller::padUp (int) {}

void Controller::auditionPad (int pad)
{
    Command c;
    c.type = Command::Type::TriggerPad;
    c.index = juce::jlimit (0, kNumPads - 1, pad);
    c.velocity = 127;
    c.live = false; // never recorded
    post (c);
}

float Controller::faderValue (int index) const
{
    if (index < 0 || index >= kNumChannels)
        return 0.0f;
    const auto& pad = state.pads[(size_t) (bank * kPadsPerBank + index)].params;
    switch (faders)
    {
        case FaderMode::Mix:   return state.channels[(size_t) index].volume;
        case FaderMode::Tune:  return (pad.tune - kMinTune) / (kMaxTune - kMinTune);
        case FaderMode::Decay: return (float) pad.decay / (float) kMaxDecay;
    }
    return 0.0f;
}

void Controller::setFader (int index, float value)
{
    if (index < 0 || index >= kNumChannels)
        return;
    value = juce::jlimit (0.0f, 1.0f, value);
    const int pad = bank * kPadsPerBank + index;
    auto& params = state.pads[(size_t) pad].params;

    switch (faders)
    {
        case FaderMode::Mix:
            state.channels[(size_t) index].volume = value;
            pushChannel (index);
            message ("VOLUME CH " + juce::String (index + 1), juce::String (juce::roundToInt (value * 100.0f)) + "%", 900);
            break;
        case FaderMode::Tune:
            params.tune = std::round ((kMinTune + value * (kMaxTune - kMinTune)) * 10.0f) / 10.0f;
            pushPad (pad);
            message ("TUNE " + padLabel (pad), signedTune (params.tune) + " SEMI", 900);
            break;
        case FaderMode::Decay:
            params.decay = juce::roundToInt (value * kMaxDecay);
            pushPad (pad);
            message ("DECAY " + padLabel (pad), params.decay >= kMaxDecay ? juce::String ("31 (OFF)") : juce::String (params.decay), 900);
            break;
    }
    markDirty();
}

float Controller::knobValue (const juce::String& id) const
{
    if (id == "gain")            return (inputGainDb + 12.0f) / 24.0f;
    if (id == "mixVolume")       return state.masterVolume;
    if (id == "metronomeVolume") return state.metronomeVolume;
    return 0.0f;
}

void Controller::setKnob (const juce::String& id, float value)
{
    value = juce::jlimit (0.0f, 1.0f, value);
    Command c;

    if (id == "gain")
    {
        inputGainDb = std::round (value * 24.0f - 12.0f);
        message ("SAMPLING GAIN", (inputGainDb >= 0 ? "+" : "") + juce::String ((int) inputGainDb) + " DB", 900);
        return;
    }
    if (id == "mixVolume")
    {
        state.masterVolume = value;
        c.type = Command::Type::SetMasterVolume;
        message ("MIX VOLUME", juce::String (juce::roundToInt (value * 100.0f)) + "%", 900);
    }
    else if (id == "metronomeVolume")
    {
        state.metronomeVolume = value;
        c.type = Command::Type::SetMetronomeVolume;
        message ("METRONOME VOLUME", juce::String (juce::roundToInt (value * 100.0f)) + "%", 900);
    }
    else
    {
        return;
    }
    c.value = value;
    post (c);
    markDirty();
}

bool Controller::isLedOn (const juce::String& id) const
{
    const auto& st = engine().status();
    if (id == "sampleLed")     return mode == Mode::Sample;
    if (id == "songLed")       return songMode;
    if (id == "segmentLed")    return ! songMode;
    if (id == "tuneDecayLed")  return faders != FaderMode::Mix;
    if (id == "mixLed")        return faders == FaderMode::Mix;
    if (id == "multiLed")      return false;
    if (id == "bankALed")      return bank == 0;
    if (id == "bankBLed")      return bank == 1;
    if (id == "bankCLed")      return bank == 2;
    if (id == "bankDLed")      return bank == 3;
    if (id == "recordLed")
    {
        if (! st.recording.load())
            return false;
        // Steady while recording, blinking while armed and stopped.
        return st.playing.load() || (juce::Time::getMillisecondCounter() / 300) % 2 == 0;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

SamplingOptions Controller::samplingOptions() const
{
    SamplingOptions o;
    o.inputFilter = inputFilter;
    o.inputGainDb = inputGainDb;
    o.normalise = false;
    o.maxSeconds = kMaxSampleSeconds;
    return o;
}

void Controller::importSound (int pad, const juce::File& file)
{
    juce::String error;
    auto sample = ProjectIO::importAudioFile (file, samplingOptions(), error);
    if (sample == nullptr)
    {
        message ("LOAD FAILED", file.getFileName().toUpperCase(), 2500);
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", error);
        return;
    }

    auto& slot = state.pads[(size_t) pad];
    if (slot.sample != nullptr)
        retired.emplace_back (0, slot.sample);
    slot.sample = std::move (sample);
    slot.params.start = 0;
    slot.params.end = 0;
    pushSample (pad);
    pushPad (pad);
    for (auto& r : retired)
        if (r.first == 0)
            r.first = engine().uiCommandsPosted();

    selectPad (pad);
    markDirty();

    const double total = state.totalSampleSeconds();
    message (padName (pad),
             juce::String (slot.sample->seconds(), 2) + "S MEM " + juce::String (total, 1)
                 + (total > kTotalMemorySeconds ? "!" : ""), 2200);
}

void Controller::clearPad (int pad)
{
    auto& slot = state.pads[(size_t) pad];
    if (slot.sample == nullptr)
        return;
    retired.emplace_back (0, slot.sample);
    slot.sample.reset();
    pushSample (pad);
    retired.back().first = engine().uiCommandsPosted();
    markDirty();
}

void Controller::chooseSoundForPad (int pad)
{
    chooser = std::make_unique<juce::FileChooser> ("Load sound into pad " + padLabel (pad),
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, pad] (const juce::FileChooser& fc) {
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                                  importSound (pad, f);
                          });
}

void Controller::exportPadSound (int pad)
{
    const auto sample = state.pads[(size_t) pad].sample;
    if (sample == nullptr)
    {
        message ("NOTHING TO SAVE", padLabel (pad) + " IS EMPTY");
        return;
    }

    chooser = std::make_unique<juce::FileChooser> ("Export pad " + padLabel (pad),
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                                                       .getChildFile (juce::String (sample->name).trim() + ".wav"),
                                                   "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, sample] (const juce::FileChooser& fc) {
                              auto f = fc.getResult();
                              if (f == juce::File())
                                  return;
                              const auto result = ProjectIO::exportSample (*sample, f.withFileExtension ("wav"));
                              message (result.wasOk() ? "EXPORTED" : "EXPORT FAILED", f.getFileName().toUpperCase());
                          });
}

void Controller::newProject()
{
    for (auto& p : state.pads)
        if (p.sample != nullptr)
            retired.emplace_back (0, p.sample);

    state = ProjectState {};
    {
        auto& store = engine().sequences();
        auto fresh = SequenceStore::create();
        ScopedSpinLock sl (store.lock);
        store.segments = fresh->segments;
        store.song = fresh->song;
        store.songLength = 0;
    }

    Command stop;
    stop.type = Command::Type::Stop;
    post (stop);

    projectFile = juce::File();
    segment = 0;
    resyncEngine();
    dirty = false;
    if (onStateChanged)
        onStateChanged();
    message ("NEW PROJECT");
}

void Controller::openProject()
{
    chooser = std::make_unique<juce::FileChooser> ("Open RK-1200 project",
                                                   projectFile.existsAsFile() ? projectFile.getParentDirectory()
                                                                              : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                   juce::String ("*") + ProjectIO::kFileExtension);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc) {
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                                  openProject (f);
                          });
}

void Controller::openProject (const juce::File& file)
{
    Command stop;
    stop.type = Command::Type::Stop;
    post (stop);

    std::vector<SamplePtr> old;
    for (auto& p : state.pads)
        if (p.sample != nullptr)
            old.push_back (p.sample);

    const auto result = ProjectIO::load (file, state, engine().sequences());
    if (result.failed())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Open failed",
                                                result.getErrorMessage());
        return;
    }

    for (auto& s : old)
        retired.emplace_back (0, std::move (s));

    projectFile = file;
    segment = 0;
    resyncEngine();
    dirty = false;
    if (onStateChanged)
        onStateChanged();
    message ("LOADED", file.getFileNameWithoutExtension().toUpperCase());
}

void Controller::saveProject (bool saveAs)
{
    auto write = [this] (juce::File f) {
        f = f.withFileExtension (ProjectIO::kFileExtension);
        const auto result = ProjectIO::save (f, state, engine().sequences());
        if (result.failed())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save failed",
                                                    result.getErrorMessage());
            return;
        }
        projectFile = f;
        dirty = false;
        if (onStateChanged)
            onStateChanged();
        message ("SAVED", f.getFileNameWithoutExtension().toUpperCase());
    };

    if (! saveAs && projectFile != juce::File())
    {
        write (projectFile);
        return;
    }

    chooser = std::make_unique<juce::FileChooser> ("Save RK-1200 project",
                                                   projectFile != juce::File()
                                                       ? projectFile
                                                       : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                             .getChildFile (juce::String ("Untitled") + ProjectIO::kFileExtension),
                                                   juce::String ("*") + ProjectIO::kFileExtension);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [write] (const juce::FileChooser& fc) {
                              const auto f = fc.getResult();
                              if (f != juce::File())
                                  write (f);
                          });
}

} // namespace rk

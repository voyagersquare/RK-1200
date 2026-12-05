// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
// Front-panel tests: press buttons like a user would and check the LCD, LEDs and data.
#include "core/Firmware.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace
{
int failures = 0;
int checks = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++checks;                                                                      \
        if (! (cond)) {                                                                \
            ++failures;                                                            \
            std::printf ("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                              \
    } while (0)

struct TestHost : rk::Firmware::Host
{
    std::vector<rk::DiskAction> requests;
    int stepEditorOpened = 0;
    int changes = 0;
    void requestFile (rk::DiskAction a) override { requests.push_back (a); }
    void openStepEditor() override { ++stepEditorOpened; }
    void projectChanged() override { ++changes; }
    bool computerAudio = false;
    bool selectInputSource (int source, std::string& error) override
    {
        if (source == 1 && ! computerAudio)
        {
            error = "Windows only";
            return false;
        }
        return true;
    }
};

/** A panel with an engine that is processed after every action, like the audio thread. */
struct Rig
{
    rk::Engine engine;
    TestHost host;
    rk::Firmware fw { engine, host };
    uint32_t clock = 10000;

    Rig()
    {
        engine.prepare (48000.0);
        settle();
    }

    void settle (int blocks = 2)
    {
        float l[256], r[256];
        for (int i = 0; i < blocks; ++i)
            engine.process (l, r, 256);
        clock += 2000; // let any LCD message expire
        fw.tick (clock);
    }

    void press (const std::string& id)
    {
        fw.setTime (clock);
        fw.buttonDown (id);
        fw.buttonUp (id);
        settle();
    }

    /** Opens a menu unless it is already open (menus stay open between functions). */
    void menu (const std::string& id)
    {
        if (! fw.ledOn (id + "Led"))
            press (id);
    }

    void keys (const std::string& digits)
    {
        for (char c : digits)
            press (std::string ("key") + c);
    }

    void pad (int i)
    {
        fw.setTime (clock);
        fw.padDown (i, 127);
        fw.padUp (i);
        settle();
    }

    void feed (const std::vector<float>& input)
    {
        std::vector<float> l (256), r (256);
        for (size_t done = 0; done < input.size(); done += 256)
        {
            const int n = (int) std::min<size_t> (256, input.size() - done);
            engine.process (input.data() + done, l.data(), r.data(), n);
        }
        clock += 50;
        fw.tick (clock);
    }

    std::string lcd (int line) const { return fw.lcdLine (line); }
    std::string screen() const { return "[" + lcd (0) + "|" + lcd (1) + "]"; }

    rk::Segment segment (int s) const
    {
        rk::ScopedSpinLock sl (engine.sequences().lock);
        return engine.sequences().segments[(size_t) s];
    }

    void loadSound (int padIndex, size_t frames, const char* name = "TEST")
    {
        auto s = std::make_shared<rk::SampleData>();
        s->name = name;
        s->pcm.resize (frames);
        for (size_t i = 0; i < frames; ++i)
            s->pcm[i] = (int16_t) (i % 2000);
        fw.sampleImported (padIndex, s);
        settle();
    }
};

bool startsWith (const std::string& s, const std::string& prefix)
{
    return s.rfind (prefix, 0) == 0;
}

void testIdleScreen()
{
    Rig r;
    std::printf ("  idle %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Segment 00"));
    CHECK (r.lcd (0).find ("90.0") != std::string::npos);
    CHECK (startsWith (r.lcd (1), "A1 (empty)"));
    CHECK (r.lcd (0).size() == 16 && r.lcd (1).size() == 16);
    CHECK (r.fw.ledOn ("segmentLed") && ! r.fw.ledOn ("songLed"));
    CHECK (r.fw.ledOn ("mixLed") && r.fw.ledOn ("bankALed"));
}

void testSetupMenuAndLed()
{
    Rig r;
    r.press ("setup");
    std::printf ("  set-up %s\n", r.screen().c_str());
    CHECK (r.lcd (0) == "Set-up Function?");
    CHECK (startsWith (r.lcd (1), "Select 11-23"));
    CHECK (r.fw.ledOn ("setupLed"));
    CHECK (! r.fw.ledOn ("diskLed"));

    r.keys ("14");
    std::printf ("  set-up 14 %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "14 Dynamic"));
    r.press ("key9");
    CHECK (r.fw.project().dynamicButtons);
    CHECK (r.fw.ledOn ("setupLed"));               // the menu stays open …
    CHECK (r.lcd (0) == "Set-up Function?");      // … back at its prompt
    r.keys ("14");                                 // straight into the next function
    CHECK (startsWith (r.lcd (0), "14 Dynamic"));
    r.press ("enter");
    CHECK (r.lcd (0) == "Set-up Function?");

    r.press ("setup"); // pressing it again leaves the menu
    CHECK (! r.fw.ledOn ("setupLed"));
    CHECK (startsWith (r.lcd (0), "Segment 00"));
}

void testOtherMenuLeds()
{
    Rig r;
    r.menu ("disk");
    CHECK (r.fw.ledOn ("diskLed"));
    r.menu ("sync");
    CHECK (r.fw.ledOn ("syncLed") && ! r.fw.ledOn ("diskLed"));
    r.menu ("sample");
    CHECK (r.fw.ledOn ("sampleLed") && ! r.fw.ledOn ("syncLed"));
    std::printf ("  sample %s\n", r.screen().c_str());
}

void testMetronome()
{
    Rig r;
    r.press ("trigger");
    std::printf ("  metronome %s\n", r.screen().c_str());
    CHECK (r.fw.project().metronome);
    CHECK (r.fw.project().metronomeTicks == rk::kPpqn);
    CHECK (startsWith (r.lcd (0), "Metronome"));
    CHECK (startsWith (r.lcd (1), "1/4"));
    r.press ("right");
    CHECK (startsWith (r.lcd (1), "1/8"));
    CHECK (r.fw.project().metronomeTicks == rk::kPpqn / 2);
    r.press ("enter");
    CHECK (startsWith (r.lcd (0), "Segment"));

    r.press ("trigger");
    r.press ("key1"); // "Off" is choice 1
    r.press ("enter");
    CHECK (! r.fw.project().metronome);
}

void testSegmentSettings()
{
    Rig r;
    r.press ("insert"); // Segment Length
    std::printf ("  length %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Seg 00 Length"));
    r.keys ("4");
    r.press ("enter");
    CHECK (r.segment (0).bars == 4);

    r.press ("end"); // Time Signature
    r.keys ("3");
    r.press ("enter");
    CHECK (r.segment (0).beatsPerBar == 3);

    r.press ("repeat"); // Swing
    r.press ("key3");
    r.press ("enter");
    CHECK (r.segment (0).swing == 58);

    r.press ("tempoChange"); // Auto Correct
    r.press ("key2");
    r.press ("enter");
    CHECK (r.segment (0).quantize == rk::Quantize::Eighth);

    r.keys ("12"); // select segment 12 straight from the keypad
    CHECK (r.fw.currentSegment() == 12);
    CHECK (startsWith (r.lcd (0), "Segment 12"));

    r.press ("tempo");
    r.keys ("120");
    r.press ("enter");
    CHECK (r.fw.project().tempo == 120.0);
    r.press ("tempo");
    r.press ("right");
    r.press ("enter");
    CHECK (r.fw.project().tempo == 121.0);
}

void testCopyAndErase()
{
    Rig r;
    {
        rk::ScopedSpinLock sl (r.engine.sequences().lock);
        r.engine.sequences().segments[0].insert ({ 0, 1, 127, 0, rk::kPadTune });
        r.engine.sequences().segments[0].insert ({ 96, 2, 127, 0, rk::kPadTune });
    }
    r.press ("subsong"); // Copy
    r.keys ("05");
    r.press ("enter");
    CHECK (r.segment (5).numEvents == 2);

    r.keys ("05");
    r.press ("delete"); // Erase
    std::printf ("  erase %s\n", r.screen().c_str());
    r.pad (1);          // pad 2 (A2) → confirm
    r.press ("key9");
    CHECK (r.segment (5).numEvents == 1);
    r.press ("delete");
    r.press ("enter");  // erase everything
    r.press ("key9");
    CHECK (r.segment (5).numEvents == 0);
    CHECK (r.segment (0).numEvents == 2);
}

void testStepProgram()
{
    Rig r;
    r.press ("mixChange"); // Step Program
    CHECK (r.host.stepEditorOpened == 1);
    std::printf ("  step %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Step 00 01.1.1"));
    r.pad (0);
    r.press ("right");
    CHECK (startsWith (r.lcd (0), "Step 00 01.1.2"));
    r.pad (2);
    r.press ("right");
    r.press ("left");
    CHECK (startsWith (r.lcd (1), "A3"));
    r.press ("enter");

    const auto seg = r.segment (0);
    CHECK (seg.numEvents == 2);
    CHECK (seg.contains (0, 0) && seg.contains (24, 2));
}

void testSongEditing()
{
    Rig r;
    r.press ("progMode");
    CHECK (r.fw.inSongMode() && r.fw.ledOn ("songLed"));
    std::printf ("  song %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Song 00"));

    r.press ("repeat");          // Repeat → 1 Repeat Start → times
    r.press ("key1");
    r.keys ("4");
    r.press ("enter");
    r.keys ("03");               // keypad: segment for the next step
    r.press ("enter");
    r.press ("repeat");
    r.press ("key2");            // Repeat End
    r.press ("tempoChange");
    r.keys ("140");
    r.press ("enter");
    r.press ("end");
    r.press ("key1");            // End: stop

    std::vector<std::string> steps;
    {
        rk::ScopedSpinLock sl (r.engine.sequences().lock);
        const auto& s = r.engine.sequences().songs[0];
        for (int i = 0; i < s.length; ++i)
            steps.push_back (rk::describe (s.steps[(size_t) i]));
    }
    for (auto& s : steps)
        std::printf ("    %s\n", s.c_str());
    CHECK (steps.size() == 5);
    if (steps.size() == 5)
    {
        CHECK (steps[0] == "REPEAT X4");
        CHECK (steps[1] == "SEG 03");
        CHECK (steps[2] == "END REPEAT");
        CHECK (steps[3] == "TEMPO 140.0");
        CHECK (steps[4] == "END");
    }

    r.press ("left");
    r.press ("left");
    r.press ("delete");
    r.press ("key9");
    {
        rk::ScopedSpinLock sl (r.engine.sequences().lock);
        CHECK (r.engine.sequences().songs[0].length == 4);
    }

    r.press ("enter"); // select a song
    r.keys ("07");
    CHECK (r.fw.currentSong() == 7);
}

void testMixes()
{
    Rig r;
    r.fw.setFader (0, 0.3f);
    r.menu ("setup");
    r.keys ("15");
    r.keys ("2");
    r.press ("enter");
    r.fw.setFader (0, 0.9f);
    r.menu ("setup");
    r.keys ("16");
    r.keys ("2");
    r.press ("enter");
    CHECK (std::abs (r.fw.project().channels[0].volume - 0.3f) < 1.0e-6f);

    r.menu ("setup");
    r.keys ("16");
    r.keys ("5");
    r.press ("enter");
    std::printf ("  empty mix %s\n", r.screen().c_str());
}

void testSoundFunctions()
{
    Rig r;
    r.loadSound (0, 1000, "KICK");
    CHECK (r.fw.project().pads[0].sample != nullptr);

    // 17 Channel Assign: A1 → channel 8
    r.menu ("setup");
    r.keys ("17");
    r.pad (0);
    r.keys ("8");
    r.press ("enter");
    CHECK (r.fw.project().pads[0].params.channel == 7);

    // 19 Loop/Truncate → Truncate, start at 50 % with fader 1, confirm cut.
    r.menu ("setup");
    r.keys ("19");
    r.pad (0);
    r.press ("key1");
    CHECK (r.fw.faderMode() == rk::Firmware::FaderMode::Truncate);
    r.fw.setFader (0, 0.5f);
    std::printf ("  truncate %s\n", r.screen().c_str());
    r.press ("enter");
    r.press ("key9");
    CHECK (r.fw.project().pads[0].sample->size() == 500);
    CHECK (r.fw.faderMode() == rk::Firmware::FaderMode::Mix);

    // 23 Special → 6 Reverse
    const int16_t last = r.fw.project().pads[0].sample->pcm.back();
    r.menu ("setup");
    r.keys ("23");
    r.press ("key6");
    r.pad (0);
    CHECK (r.fw.project().pads[0].sample->pcm.front() == last);

    // 23 Special → 4 Copy Sound A1 → A2
    r.menu ("setup");
    r.keys ("23");
    r.press ("key4");
    r.pad (0);
    r.pad (1);
    CHECK (r.fw.project().pads[1].sample == r.fw.project().pads[0].sample);
    CHECK (r.fw.project().pads[1].params.channel == -1);

    // 20 Delete Sound
    r.menu ("setup");
    r.keys ("20");
    r.pad (0);
    r.press ("key9");
    CHECK (r.fw.project().pads[0].sample == nullptr);

    // 23 Special → 8 Memory status
    r.menu ("setup");
    r.keys ("23");
    r.fw.setTime (r.clock);
    r.fw.buttonDown ("key8");
    std::printf ("  memory %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Memory Status"));
}

void testMultiPitch()
{
    Rig r;
    r.loadSound (3, 2000, "SNARE");
    r.menu ("setup");
    r.keys ("11");
    r.pad (3);
    CHECK (r.fw.faderMode() == rk::Firmware::FaderMode::Multi);
    CHECK (r.fw.ledOn ("multiLed"));
    // Fader 8 sets the pitch of multi pad 8.
    r.fw.setFader (7, 1.0f);
    CHECK (std::abs (r.fw.faderValue (7) - 1.0f) < 1.0e-6f);

    r.menu ("setup");
    r.keys ("13");
    CHECK (r.fw.faderMode() == rk::Firmware::FaderMode::Mix);
    CHECK (! r.fw.ledOn ("multiLed"));
}

void testDiskRequests()
{
    Rig r;
    r.menu ("disk");
    std::printf ("  disk %s\n", r.screen().c_str());
    r.press ("key1");
    r.menu ("disk");
    r.press ("key0");
    r.menu ("disk");
    r.press ("key6");
    CHECK (r.host.requests.size() == 3);
    if (r.host.requests.size() == 3)
    {
        CHECK (r.host.requests[0] == rk::DiskAction::SaveSequences);
        CHECK (r.host.requests[1] == rk::DiskAction::LoadAll);
        CHECK (r.host.requests[2] == rk::DiskAction::LoadSound);
    }

    // Load Sound #: pick the second sound in the file, put it on pad A5.
    auto file = std::make_unique<rk::LoadedFile>();
    file->name = "KIT";
    file->hasSounds = true;
    for (int p : { 0, 9 })
    {
        auto s = std::make_shared<rk::SampleData>();
        s->name = p == 0 ? "ONE" : "TWO";
        s->pcm.assign (100, 1);
        file->state.pads[(size_t) p].sample = s;
    }
    r.fw.fileLoaded (rk::DiskAction::LoadSound, std::move (file));
    std::printf ("  catalog %s\n", r.screen().c_str());
    r.press ("right");
    r.press ("enter");
    r.pad (4);
    CHECK (r.fw.project().pads[4].sample != nullptr && r.fw.project().pads[4].sample->name == "TWO");
}

void testRecordLedAndTransport()
{
    Rig r;
    r.fw.project().countInBars = 0; // straight into recording
    r.press ("record");
    r.fw.tick (r.clock + 100);
    const bool a = r.fw.ledOn ("recordLed");
    r.fw.tick (r.clock + 400);
    const bool b = r.fw.ledOn ("recordLed");
    CHECK (a != b); // blinks while armed and stopped
    r.press ("runStop");
    CHECK (r.engine.status().playing.load());
    r.fw.tick (r.clock + 500); // after the start-of-pass blink
    CHECK (r.fw.ledOn ("runStopLed"));
    CHECK (startsWith (r.lcd (0), "Rec 00  Bar 01.1")); // recording: position on top, progress line below
    r.press ("runStop");
    CHECK (! r.engine.status().playing.load());
}

void testLiveSampling()
{
    Rig r;
    r.menu ("sample");
    r.press ("key2"); // Assign Voice
    r.pad (5);        // → A6

    r.menu ("sample");
    r.press ("key1"); // VU mode
    std::vector<float> tone (9600);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = 0.5f * (float) std::sin ((double) i * 0.2);
    r.feed (tone);
    std::printf ("  vu %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "VU"));
    CHECK (r.lcd (1)[0] == (char) 0x7F && r.lcd (1)[12] == (char) 0x7F); // about -6 dB
    r.press ("enter");

    r.menu ("sample");
    r.press ("key4"); // Threshold
    r.press ("left");
    r.press ("left");
    CHECK (r.fw.project().thresholdDb == -32.0f);
    r.press ("enter");

    r.menu ("sample");
    r.press ("key5"); // Sample Length 0.5 s
    r.keys ("5");
    r.press ("enter");

    r.menu ("sample");
    r.press ("key7"); // Arm
    r.feed (std::vector<float> (4800, 0.0f));
    std::printf ("  armed %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Armed In -> A6"));
    std::vector<float> loud (48000);
    for (size_t i = 0; i < loud.size(); ++i)
        loud[i] = 0.7f * (float) std::sin ((double) i * 0.05);
    r.feed (loud);
    std::printf ("  sampled %s\n", r.screen().c_str());
    const auto& s = r.fw.project().pads[5].sample;
    CHECK (s != nullptr);
    if (s != nullptr)
        CHECK (std::abs ((double) s->size() - 0.5 * rk::kNativeSampleRate) < 3.0);
    CHECK (r.fw.selectedPad() == 5);

    r.menu ("sample");
    r.press ("key9"); // Force, then cancel with Enter
    r.press ("enter");
    CHECK (r.engine.status().samplerState.load() == (int) rk::SamplerState::Idle);
}

void testRecordProgressLine()
{
    Rig r;
    r.fw.project().countInBars = 0;
    r.press ("insert"); // 4-bar segment
    r.keys ("4");
    r.press ("enter");
    r.press ("record");
    r.press ("runStop");

    // Play about one bar at 90 BPM (2.67 s).
    std::vector<float> silence (48000 * 8 / 3, 0.0f);
    r.feed (silence);
    const auto line = r.lcd (1);
    std::printf ("  rec %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Rec 00"));
    int cells = 0, full = 0, ticks = 0;
    for (char c : line)
    {
        const int v = (unsigned char) c;
        if (v >= 0x10 && v <= 0x1D) { ++cells; if ((v & 7) == 5) ++full; if (v >= 0x18) ++ticks; }
    }
    CHECK (cells == 16);   // 4 bars fill the whole line
    CHECK (ticks == 4);    // one tick per bar
    CHECK (full >= 3 && full <= 5); // about a quarter done

    r.press ("runStop");
    r.press ("insert");     // 2-bar segment → 8 cells
    r.keys ("2");
    r.press ("enter");
    r.press ("runStop");
    r.feed (std::vector<float> (4800, 0.0f));
    cells = 0;
    for (char c : r.lcd (1))
        cells += ((unsigned char) c >= 0x10 && (unsigned char) c <= 0x1D) ? 1 : 0;
    CHECK (cells == 8);
}

void testSamplingSource()
{
    Rig r;
    r.menu ("sample");
    r.press ("key1"); // VU
    CHECK (startsWith (r.lcd (0), "VU In"));
    r.fw.setTime (r.clock);
    r.fw.buttonDown ("right"); // try the computer's audio: refused by this host
    std::printf ("  refused %s\n", r.screen().c_str());
    CHECK (r.lcd (1).find ("Windows only") != std::string::npos);
    CHECK (r.fw.inputSource() == 0);

    r.host.computerAudio = true;
    r.press ("right");
    std::printf ("  pc %s\n", r.screen().c_str());
    CHECK (r.fw.inputSource() == 1);
    CHECK (startsWith (r.lcd (0), "VU PC"));
    r.press ("left");
    CHECK (r.fw.inputSource() == 0);
}

void testSyncMenus()
{
    Rig r;
    r.menu ("sync");
    r.press ("key3");   // SMPTE
    r.press ("key2");   // 25 fps
    std::printf ("  smpte start %s\n", r.screen().c_str());
    r.keys ("01000000");
    r.press ("enter");
    std::printf ("  monitor %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (1), "No timecode"));
    CHECK (r.fw.ledOn ("syncLed"));

    rk::LtcEncoder enc (48000.0, 25);
    std::vector<float> ltc;
    for (int i = 0; i < 20; ++i)
        enc.appendFrame (rk::Timecode::fromFrames (90000 - 50 + i, 25), ltc);
    r.feed (ltc);
    std::printf ("  monitor %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (1), "In 00:59:58:"));
    r.press ("enter");
    CHECK (startsWith (r.lcd (0), "Sync"));    // back at the Sync prompt
    r.press ("sync");                          // leave the menu
    CHECK (r.lcd (0).find ("SMPTE") != std::string::npos);

    r.menu ("sync");
    r.press ("key4");   // Click
    r.press ("key2");   // click = 1/8
    CHECK (r.engine.status().syncMode.load() == (int) rk::SyncMode::Click);
    CHECK (r.fw.project().clickTicks == rk::kPpqn / 2);

    r.menu ("sync");
    r.press ("key1");
    CHECK (r.engine.status().syncMode.load() == (int) rk::SyncMode::Internal);
}


void testMixerSettings()
{
    Rig rig;
    using namespace rk;
    const int id = stripParam (2, StripParam::HfGain);
    const int before = rig.host.changes;
    rig.fw.setMixerParam (id, 6.0f);
    CHECK (rig.fw.mixerParam (id) == 6.0f);
    CHECK (rig.engine.mixerParam (id) == 6.0f);
    CHECK (rig.host.changes > before);   // the project is now unsaved

    // A loaded project brings its console settings to the engine.
    ProjectState loaded;
    loaded.mixer[(size_t) masterParam (MasterParam::Fader)] = -6.0f;
    rig.fw.loadProject (loaded, nullptr);
    rig.settle();
    CHECK (rig.engine.mixerParam (masterParam (MasterParam::Fader)) == -6.0f);
    CHECK (rig.engine.mixerParam (id) == 0.0f);
}


void testCountInAndMetronome()
{
    {
        Rig r;
        r.press ("record");
        r.press ("runStop");
        std::printf ("  count-in %s\n", r.screen().c_str());
        CHECK (startsWith (r.lcd (0), "Count-In"));
        CHECK (startsWith (r.lcd (1), "1"));
        r.press ("runStop");
    }

    // Set-up 23 / 9: count-in off.
    Rig r;
    r.menu ("setup");
    r.keys ("23");
    r.press ("key9");
    r.press ("key0");
    CHECK (r.fw.project().countInBars == 0);
    r.press ("record");
    r.press ("runStop");
    std::printf ("  no count-in %s\n", r.screen().c_str());
    CHECK (startsWith (r.lcd (0), "Rec"));
}


void testTruncateCoarseFine()
{
    Rig r;
    r.loadSound (0, 26040, "ONE SECOND"); // fine fader spans 1/16 of it: 1627 frames
    r.menu ("setup");
    r.keys ("19");
    r.pad (0);
    r.press ("key1");
    CHECK (r.fw.faderMode() == rk::Firmware::FaderMode::Truncate);
    CHECK (r.fw.faderValue (1) == 0.5f && r.fw.faderValue (3) == 0.5f); // fine faders centred

    r.fw.setFader (0, 0.5f);            // start, coarse
    CHECK (r.fw.project().pads[0].params.start == 13020);
    r.fw.setFader (1, 1.0f);            // start, fine: + half its span
    CHECK (r.fw.project().pads[0].params.start == 13020 + 814);
    r.fw.setFader (2, 0.75f);           // end, coarse
    r.fw.setFader (3, 0.0f);            // end, fine: - half its span
    std::printf ("  coarse/fine %s\n", r.screen().c_str());
    CHECK (r.fw.project().pads[0].params.end == 19530 - 813);
    CHECK (startsWith (r.lcd (0), "A1 Start 0.5313s"));

    // Loop: faders 1 and 2.
    r.press ("enter");
    r.press ("key7");
    r.menu ("setup");
    r.keys ("19");
    r.pad (0);
    r.press ("key2");
    CHECK (r.fw.faderMode() == rk::Firmware::FaderMode::Loop);
    r.fw.setFader (0, 0.25f);
    r.fw.setFader (1, 0.0f);
    CHECK (r.fw.project().pads[0].params.loopStart == 6510 - 813);
}


void testLoopFlash()
{
    Rig r;
    r.press ("runStop"); // play starts a pass: blink, then flash
    r.fw.tick (r.clock + 10);
    CHECK (! r.fw.ledOn ("runStopLed"));
    r.fw.tick (r.clock + 100);
    CHECK (r.fw.ledOn ("runStopLed"));
    CHECK (r.fw.ledFlash ("runStopLed") > 0.5f);
    r.fw.tick (r.clock + 1000);
    CHECK (r.fw.ledOn ("runStopLed") && r.fw.ledFlash ("runStopLed") == 0.0f);

    // At the end of the segment it starts again: another flash.
    const int before = r.engine.status().loopStarts.load();
    float l[256], rr[256];
    for (int i = 0; i < 48000 * 6 / 256 && r.engine.status().loopStarts.load() == before; ++i)
        r.engine.process (l, rr, 256);
    CHECK (r.engine.status().loopStarts.load() == before + 1);
    r.clock += 5000;
    r.fw.tick (r.clock);
    CHECK (! r.fw.ledOn ("runStopLed"));
    r.fw.tick (r.clock + 120);
    std::printf ("  loop flash %.2f\n", r.fw.ledFlash ("runStopLed"));
    CHECK (r.fw.ledFlash ("runStopLed") > 0.5f);
}


void testFaderModeCycle()
{
    // The hardware's order: Tune/Decay → Mix → Multi Mode → all off → Tune/Decay. Start in Mix.
    Rig r;
    using FM = rk::Firmware::FaderMode;
    CHECK (r.fw.faderMode() == FM::Mix);
    r.fw.setFader (0, 0.0f);
    r.fw.setFader (1, 1.0f);
    std::printf ("  mix %s\n", r.screen().c_str());
    CHECK (r.lcd (1)[0] == '1' && r.lcd (1)[1] == '_' && r.lcd (1)[2] == '2' && r.lcd (1)[3] == 7); // ch 1 down, ch 2 up
    r.clock += 3000;
    r.fw.tick (r.clock);

    r.press ("perfMode"); // no multi set up: straight to all off
    CHECK (r.fw.faderMode() == FM::Off);
    CHECK (! r.fw.ledOn ("tuneDecayLed") && ! r.fw.ledOn ("mixLed") && ! r.fw.ledOn ("multiLed"));
    const float vol = r.fw.project().channels[2].volume;
    r.fw.setFader (2, 0.1f);                              // moves the cap, changes nothing
    CHECK (r.fw.project().channels[2].volume == vol);
    CHECK (r.fw.faderValue (2) == 0.1f);

    r.fw.setTime (r.clock);
    r.fw.buttonDown ("perfMode");
    std::printf ("  tune/decay %s\n", r.screen().c_str());
    CHECK (r.fw.faderMode() == FM::TuneDecay && r.fw.ledOn ("tuneDecayLed"));
    CHECK (startsWith (r.lcd (0), "Tune"));
    const auto bars = r.lcd (1);
    CHECK (bars[0] == '1' && bars[2] == '2' && bars[14] == '8');
    for (int i = 1; i < 16; i += 2)
        CHECK (bars[(size_t) i] == '_' || (bars[(size_t) i] >= 1 && bars[(size_t) i] <= 7));
    r.fw.buttonUp ("perfMode");

    r.press ("perfMode");
    CHECK (r.fw.faderMode() == FM::Mix && r.fw.ledOn ("mixLed"));

    // With a Multi Pitch set up the cycle includes Multi Mode.
    r.loadSound (0, 1000, "KICK");
    r.menu ("setup");
    r.keys ("11");
    r.pad (0);
    r.press ("setup");
    while (r.fw.faderMode() != FM::Mix)
        r.press ("perfMode");
    r.press ("perfMode");
    CHECK (r.fw.faderMode() == FM::Multi && r.fw.ledOn ("multiLed"));
    r.press ("perfMode");
    CHECK (r.fw.faderMode() == FM::Off && ! r.fw.ledOn ("multiLed"));
}

} // namespace

int main()
{
    const std::vector<std::pair<const char*, std::function<void()>>> tests {
        { "idle screen", testIdleScreen },
        { "set-up menu", testSetupMenuAndLed },
        { "menu leds", testOtherMenuLeds },
        { "metronome", testMetronome },
        { "segment settings", testSegmentSettings },
        { "copy and erase", testCopyAndErase },
        { "step program", testStepProgram },
        { "song editing", testSongEditing },
        { "mixes", testMixes },
        { "sound functions", testSoundFunctions },
        { "multi pitch", testMultiPitch },
        { "disk", testDiskRequests },
        { "record led and transport", testRecordLedAndTransport },
        { "live sampling", testLiveSampling },
        { "sync menus", testSyncMenus },
        { "sampling source", testSamplingSource },
        { "record progress line", testRecordProgressLine },
        { "mixer settings", testMixerSettings },
        { "count-in and metronome", testCountInAndMetronome },
        { "truncate coarse/fine", testTruncateCoarseFine },
        { "loop flash", testLoopFlash },
        { "fader mode cycle", testFaderModeCycle },
    };

    for (const auto& [name, fn] : tests)
    {
        std::printf ("[%s]\n", name);
        fn();
    }

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

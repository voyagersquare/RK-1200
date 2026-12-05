// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
// Dependency-free tests for the DSP/sequencer core.
#include "core/Engine.h"
#include "core/OfflineRender.h"

#include <chrono>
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
            ++failures;                                                                \
            std::printf ("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                              \
    } while (0)

std::vector<float> sine (double freq, double rate, double seconds, float amp = 0.9f)
{
    std::vector<float> v ((size_t) (rate * seconds));
    for (size_t i = 0; i < v.size(); ++i)
        v[i] = amp * (float) std::sin (2.0 * 3.14159265358979 * freq * (double) i / rate);
    return v;
}

double rms (const std::vector<float>& v, size_t from = 0)
{
    double s = 0.0;
    for (size_t i = from; i < v.size(); ++i)
        s += (double) v[i] * v[i];
    return std::sqrt (s / std::max<size_t> (1, v.size() - from));
}

std::vector<float> render (rk::Engine& e, int frames, std::vector<float>* right = nullptr)
{
    std::vector<float> l ((size_t) frames), r ((size_t) frames);
    for (int done = 0; done < frames; done += 256)
    {
        const int n = std::min (256, frames - done);
        e.process (l.data() + done, r.data() + done, n);
    }
    if (right != nullptr)
        *right = r;
    return l;
}

rk::Command cmd (rk::Command::Type t, int index = 0, float value = 0.0f)
{
    rk::Command c;
    c.type = t;
    c.index = index;
    c.value = value;
    return c;
}

void testQuantise()
{
    CHECK (rk::quantise12 (0.0f) == 0);
    CHECK (rk::quantise12 (1.0f) == 2047);
    CHECK (rk::quantise12 (-1.0f) == -2048);
    CHECK (rk::quantise12 (5.0f) == 2047);
    CHECK (rk::quantise12 (-0.0001f) == -1); // truncation toward -inf like a plain ADC
}

void testSampling()
{
    rk::SamplingOptions opt;
    auto in = sine (1000.0, 44100.0, 1.0);
    auto s = rk::sampleFromAudio (in.data(), in.size(), 44100.0, opt, "sine");
    CHECK (std::abs ((double) s->size() - 26040.0) < 2.0);
    CHECK (s->name == "sine");

    int peak = 0;
    for (auto v : s->pcm)
        peak = std::max (peak, std::abs ((int) v));
    CHECK (peak > 1700 && peak <= 2048);

    // Max length is enforced.
    auto longIn = sine (100.0, 48000.0, 5.0);
    auto clipped = rk::sampleFromAudio (longIn.data(), longIn.size(), 48000.0, opt, "long");
    CHECK (clipped->size() == (size_t) (rk::kMaxSampleSeconds * rk::kNativeSampleRate));

    // With the input filter, a 20 kHz tone (above the 13 kHz Nyquist) is removed;
    // without it, it aliases down and survives.
    auto hf = sine (20000.0, 96000.0, 0.5);
    auto filtered = rk::sampleFromAudio (hf.data(), hf.size(), 96000.0, opt, "hf");
    rk::SamplingOptions raw = opt;
    raw.inputFilter = false;
    auto aliased = rk::sampleFromAudio (hf.data(), hf.size(), 96000.0, raw, "hf");

    auto toFloat = [] (const rk::SampleData& d) {
        std::vector<float> f (d.pcm.size());
        for (size_t i = 0; i < f.size(); ++i)
            f[i] = d.pcm[i] / 2048.0f;
        return f;
    };
    const double rFiltered = rms (toFloat (*filtered), 200);
    const double rAliased = rms (toFloat (*aliased), 200);
    std::printf ("  20 kHz tone rms: filtered %.4f, unfiltered %.4f\n", rFiltered, rAliased);
    CHECK (rFiltered < 0.02);
    CHECK (rAliased > 0.3);

    // Normalise scales the peak to full scale.
    auto quiet = sine (200.0, 44100.0, 0.2, 0.1f);
    rk::SamplingOptions norm = opt;
    norm.normalise = true;
    auto n = rk::sampleFromAudio (quiet.data(), quiet.size(), 44100.0, norm, "q");
    int npeak = 0;
    for (auto v : n->pcm)
        npeak = std::max (npeak, std::abs ((int) v));
    CHECK (npeak > 1900);
}

void testSegmentEditing()
{
    rk::Segment seg;
    CHECK (seg.lengthTicks() == 2 * 4 * rk::kPpqn);
    CHECK (seg.insert ({ 96, 1, 100, 0 }));
    CHECK (seg.insert ({ 0, 2, 100, 0 }));
    CHECK (seg.insert ({ 48, 3, 100, 0 }));
    CHECK (seg.numEvents == 3);
    CHECK (seg.events[0].tick == 0 && seg.events[1].tick == 48 && seg.events[2].tick == 96);

    CHECK (seg.insert ({ 48, 3, 50, 0 })); // replace, not duplicate
    CHECK (seg.numEvents == 3 && seg.events[1].velocity == 50);
    CHECK (seg.contains (96, 1));
    CHECK (seg.remove (96, 1));
    CHECK (! seg.contains (96, 1));

    seg.insert ({ 700, 4, 100, 0 });
    seg.bars = 1;
    seg.trimToLength();
    CHECK (! seg.contains (700, 4));

    seg.insert ({ 10, 5, 100, 0 });
    seg.insert ({ 20, 5, 100, 0 });
    seg.clearPad (5);
    CHECK (! seg.contains (10, 5) && ! seg.contains (20, 5));

    // Swing moves only the off-beat sixteenths.
    seg.swing = 67;
    CHECK (seg.swungTick (0) == 0);
    CHECK (seg.swungTick (24) == 24 + (int) std::lround (48 * 0.67 - 24));
    CHECK (seg.swungTick (48) == 48);
}

std::shared_ptr<const rk::SampleData> impulseSample()
{
    auto s = std::make_shared<rk::SampleData>();
    s->name = "click";
    s->pcm.assign (2000, 0);
    for (int i = 0; i < 200; ++i)
        s->pcm[(size_t) i] = 2000;
    return s;
}

void testEnginePlaysPad()
{
    rk::Engine e;
    e.prepare (48000.0);
    auto s = impulseSample();

    auto c = cmd (rk::Command::Type::SetSample, 7);
    c.sample = s.get();
    e.postFromUi (c);

    auto silent = render (e, 2048);
    CHECK (rms (silent) < 1e-6);

    auto t = cmd (rk::Command::Type::TriggerPad, 7);
    e.postFromUi (t);
    auto out = render (e, 2048);
    CHECK (rms (out) > 0.01);
    CHECK (e.status().padHits[7].load() == 1);
    CHECK (e.status().uiCommandsProcessed.load() == e.uiCommandsPosted());
}

double firstOnsetMs (const std::vector<float>& v, double rate, float threshold = 0.05f)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (std::abs (v[i]) > threshold)
            return 1000.0 * (double) i / rate;
    return -1.0;
}

void testTunePitchesByClock()
{
    // A pad tuned +7 semitones plays the same material faster: a held sample ends sooner.
    auto measureLength = [] (float tune) {
        rk::Engine e;
        e.prepare (48000.0);
        auto s = std::make_shared<rk::SampleData>();
        s->pcm.assign (2604, 1500); // 100 ms of DC at native rate
        auto c = cmd (rk::Command::Type::SetSample, 6);
        c.sample = s.get();
        e.postFromUi (c);
        auto p = cmd (rk::Command::Type::SetPadParams, 6);
        p.pad.tune = tune;
        e.postFromUi (p);
        e.postFromUi (cmd (rk::Command::Type::TriggerPad, 6));
        auto out = render (e, 48000);
        size_t last = 0;
        for (size_t i = 0; i < out.size(); ++i)
            if (std::abs (out[i]) > 0.05f)
                last = i;
        return 1000.0 * (double) last / 48000.0;
    };

    const double base = measureLength (0.0f);
    const double up = measureLength (7.0f);
    const double down = measureLength (-8.0f);
    std::printf ("  held length: -8 st %.1f ms, 0 st %.1f ms, +7 st %.1f ms\n", down, base, up);
    CHECK (std::abs (base - 100.0) < 3.0);
    CHECK (std::abs (up - 100.0 / std::pow (2.0, 7.0 / 12.0)) < 3.0);
    CHECK (std::abs (down - 100.0 * std::pow (2.0, 8.0 / 12.0)) < 4.0);
}

void testSequencerTiming()
{
    rk::Engine e;
    const double rate = 48000.0;
    e.prepare (rate);
    auto s = impulseSample();

    auto c = cmd (rk::Command::Type::SetSample, 7);
    c.sample = s.get();
    e.postFromUi (c);
    e.postFromUi (cmd (rk::Command::Type::SetTempo, 0, 120.0f));

    {
        auto& seg = e.sequences().segments[0];
        rk::ScopedSpinLock sl (e.sequences().lock);
        seg.bars = 1;
        seg.insert ({ rk::kPpqn, 7, 127, 0 }); // beat 2 → 500 ms at 120 BPM
    }

    e.postFromUi (cmd (rk::Command::Type::Play));
    auto out = render (e, (int) (rate * 1.2));
    const double onset = firstOnsetMs (out, rate);
    std::printf ("  sequenced hit at %.2f ms (expected 500)\n", onset);
    CHECK (std::abs (onset - 500.0) < 4.0); // allows for decimator group delay
    CHECK (e.status().playing.load());

    e.postFromUi (cmd (rk::Command::Type::Stop));
    render (e, 256);
    CHECK (! e.status().playing.load());
}

void testRecordingQuantises()
{
    rk::Engine e;
    e.prepare (48000.0);
    e.postFromUi (cmd (rk::Command::Type::SetTempo, 0, 120.0f));
    e.postFromUi (cmd (rk::Command::Type::SetCountIn, 0));
    e.postFromUi (cmd (rk::Command::Type::SetRecord, 0, 1.0f));
    e.postFromUi (cmd (rk::Command::Type::Play));

    // Run ~130 ms (≈ 25 ticks at 120 BPM) and hit pad 3: should land on the 1/16 at 24.
    render (e, (int) (48000 * 0.130));
    e.postFromUi (cmd (rk::Command::Type::TriggerPad, 3));
    render (e, 256);

    const auto& seg = e.sequences().segments[0];
    CHECK (seg.numEvents == 1);
    if (seg.numEvents == 1)
    {
        std::printf ("  recorded at tick %d\n", seg.events[0].tick);
        CHECK (seg.events[0].tick == 24);
        CHECK (seg.events[0].pad == 3);
    }
}

void testSamplingSpeed()
{
    // A 2 s sine sampled at double speed: half as long, an octave up.
    const auto src = sine (440.0, 48000.0, 2.0, 0.5f);
    rk::SamplingOptions o;
    o.maxSeconds = 0.0;
    o.speed = 2.0;
    const auto s = rk::sampleFromAudio (src.data(), src.size(), 48000.0, o, "fast");
    std::printf ("  x2: %.3f s\n", s->seconds());
    CHECK (std::fabs (s->seconds() - 1.0) < 0.01);
    o.speed = std::pow (2.0, -5.0 / 12.0);
    const auto slow = rk::sampleFromAudio (src.data(), src.size(), 48000.0, o, "slow");
    CHECK (std::fabs (slow->seconds() - 2.0 / o.speed) < 0.01);
    // Unlimited: longer than the 2.5 s of the live sampler.
    CHECK (slow->seconds() > 2.5);
}

void testCountIn()
{
    // 120 BPM, 4/4, one bar of count-in: the sequence (a hit on beat 1) starts after 2 s.
    rk::Engine e;
    e.prepare (48000.0);
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.assign (2000, 1000);
    auto c = cmd (rk::Command::Type::SetSample, 0);
    c.sample = s.get();
    e.postFromUi (c);
    {
        rk::ScopedSpinLock sl (e.sequences().lock);
        rk::NoteEvent ev;
        ev.tick = 0;
        ev.pad = 0;
        e.sequences().segments[0].insert (ev);
    }
    e.postFromUi (cmd (rk::Command::Type::SetTempo, 0, 120.0f));
    e.postFromUi (cmd (rk::Command::Type::SetCountIn, 1));
    e.postFromUi (cmd (rk::Command::Type::SetRecord, 0, 1.0f));
    e.postFromUi (cmd (rk::Command::Type::Play));

    std::vector<float> l (256), r (256);
    int beatsSeen = 0, lastBeat = 0, firstHitBlock = -1, clicks = 0;
    for (int b = 0; b < 48000 * 3 / 256; ++b)
    {
        e.process (l.data(), r.data(), 256);
        const int beat = e.status().countInBeat.load();
        if (beat != lastBeat && beat > 0)
            ++beatsSeen;
        lastBeat = beat;
        if (firstHitBlock < 0 && e.status().padHits[0].load() > 0)
            firstHitBlock = b;
        if (beat > 0)
            for (float x : l)
                if (std::fabs (x) > 0.05f) { ++clicks; break; }

        // A hit just before the downbeat (in the last 1/16 of the count-in) is recorded on beat 1.
        if (b == (int) (48000 * 1.97 / 256))
            e.postFromUi (cmd (rk::Command::Type::TriggerPad, 3));
    }
    const double at = firstHitBlock * 256 / 48000.0;
    std::printf ("  count-in beats %d, first segment hit at %.3f s\n", beatsSeen, at);
    CHECK (beatsSeen == 4);
    CHECK (e.status().countInBeats.load() == 4);
    CHECK (std::fabs (at - 2.0) < 0.02);
    CHECK (clicks > 0);
    bool early = false;
    for (int i = 0; i < e.sequences().segments[0].numEvents; ++i)
        early = early || (e.sequences().segments[0].events[(size_t) i].pad == 3 && e.sequences().segments[0].events[(size_t) i].tick == 0);
    CHECK (early);

    // No count-in when not recording.
    rk::Engine p;
    p.prepare (48000.0);
    p.postFromUi (cmd (rk::Command::Type::Play));
    render (p, 512);
    CHECK (p.status().countInBeat.load() == 0);
}

void testSongMode()
{
    // Song 00: REPEAT x2 [SEG 00] END REPEAT, TEMPO 120, MIX 2, SEG 01, END.
    rk::Engine e;
    e.prepare (48000.0);
    {
        auto& st = e.sequences();
        rk::ScopedSpinLock sl (st.lock);
        st.segments[0].bars = 1;
        st.segments[1].bars = 1;
        auto& song = st.songs[0];
        song.insert (0, { rk::SongStep::Type::RepeatStart, 2, 0 });
        song.insert (1, rk::SongStep::segment (0));
        song.insert (2, { rk::SongStep::Type::RepeatEnd, 0, 0 });
        song.insert (3, { rk::SongStep::Type::TempoChange, 0, 1200 });
        song.insert (4, { rk::SongStep::Type::MixChange, 1, 0 });
        song.insert (5, rk::SongStep::segment (1));
        song.insert (6, { rk::SongStep::Type::End, 0, 0 });
        st.mixes[1].defined = true;
        st.mixes[1].volume.fill (0.25f);
    }
    e.postFromUi (cmd (rk::Command::Type::SetTempo, 0, 240.0f)); // 1 bar = 1 s
    e.postFromUi (cmd (rk::Command::Type::SetPlayMode, (int) rk::PlayMode::Song));
    e.postFromUi (cmd (rk::Command::Type::Play));

    render (e, (int) (48000 * 0.5));
    CHECK (e.status().segment.load() == 0);
    render (e, 48000);
    CHECK (e.status().segment.load() == 0); // second repeat
    render (e, 48000);
    CHECK (e.status().segment.load() == 1);
    CHECK (std::abs (e.status().tempo.load() - 120.0f) < 0.01f); // tempo change step
    CHECK (e.status().currentMix.load() == 1);                    // mix change step
    render (e, 48000 * 2 + 4800);                                 // 1 bar at 120 BPM = 2 s
    CHECK (! e.status().playing.load());                          // END stops the song
}

void testSubsongAndTrigger()
{
    rk::Engine e;
    e.prepare (48000.0);
    {
        auto& st = e.sequences();
        rk::ScopedSpinLock sl (st.lock);
        for (auto& s : st.segments)
            s.bars = 1;
        st.songs[0].insert (0, rk::SongStep::segment (5));
        st.songs[0].insert (1, { rk::SongStep::Type::Subsong, 1, 0 });
        st.songs[0].insert (2, { rk::SongStep::Type::Trigger, 0, 0 });
        st.songs[0].insert (3, rk::SongStep::segment (7));
        st.songs[1].insert (0, rk::SongStep::segment (6));
    }
    e.postFromUi (cmd (rk::Command::Type::SetTempo, 0, 240.0f));
    e.postFromUi (cmd (rk::Command::Type::SetPlayMode, (int) rk::PlayMode::Song));
    e.postFromUi (cmd (rk::Command::Type::Play));

    render (e, 24000);
    CHECK (e.status().segment.load() == 5);
    render (e, 48000);
    CHECK (e.status().segment.load() == 6);     // inside the subsong
    CHECK (e.status().song.load() == 1);
    render (e, 48000);
    CHECK (e.status().waitingForTrigger.load()); // back in song 00 at the Trigger step
    render (e, 48000);
    CHECK (e.status().waitingForTrigger.load()); // still waiting
    e.postFromUi (cmd (rk::Command::Type::SongContinue));
    render (e, 24000);
    CHECK (! e.status().waitingForTrigger.load());
    CHECK (e.status().segment.load() == 7);
}

void testNoteRepeatAndErase()
{
    rk::Engine e;
    e.prepare (48000.0);
    e.postFromUi (cmd (rk::Command::Type::SetTempo, 0, 120.0f));
    e.postFromUi (cmd (rk::Command::Type::SetCountIn, 0));
    e.postFromUi (cmd (rk::Command::Type::SetRecord, 0, 1.0f));
    e.postFromUi (cmd (rk::Command::Type::Play));
    auto rep = cmd (rk::Command::Type::NoteRepeat, 2);
    e.postFromUi (rep);
    render (e, 47000); // just under 2 beats at 120 BPM: sixteenths at 0, 24 … 168
    e.postFromUi (cmd (rk::Command::Type::NoteRepeat, -1));
    render (e, 256);

    int hits = 0;
    {
        const auto& seg = e.sequences().segments[0];
        for (int i = 0; i < seg.numEvents; ++i)
            hits += seg.events[(size_t) i].pad == 2 ? 1 : 0;
    }
    std::printf ("  note repeat recorded %d hits\n", hits);
    CHECK (hits == 8);

    // Holding erase removes that pad's hits as the playhead passes over them.
    e.postFromUi (cmd (rk::Command::Type::SetRecord, 0, 0.0f));
    e.postFromUi (cmd (rk::Command::Type::EraseHold, 2));
    render (e, 48000 * 4); // full 2-bar loop
    e.postFromUi (cmd (rk::Command::Type::EraseHold, -1));
    render (e, 256);
    CHECK (e.sequences().segments[0].numEvents == 0);
}

void testChannelAssignAndLoop()
{
    rk::Engine e;
    e.prepare (48000.0);
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.assign (2604, 1500); // 100 ms

    auto c = cmd (rk::Command::Type::SetSample, 0);
    c.sample = s.get();
    e.postFromUi (c);
    auto p = cmd (rk::Command::Type::SetPadParams, 0);
    p.pad.channel = 7;      // A1 → channel 8
    p.pad.loop = true;      // loops until retriggered
    p.pad.loopStart = 1000;
    e.postFromUi (p);
    e.postFromUi (cmd (rk::Command::Type::TriggerPad, 0));
    render (e, 48000);      // 1 s: much longer than the sound
    auto tail = render (e, 4800);
    CHECK (rms (tail) > 0.2); // still sounding thanks to the loop
    CHECK (e.status().channelLevel[7].load() > 0.1f);
    CHECK (e.status().channelLevel[0].load() < 1.0e-6f);
}

double toneRmsThroughChannel (int pad, float tune)
{
    // A 12 kHz tone at the native rate, played on the given pad's channel.
    rk::Engine e;
    e.prepare (48000.0);
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.resize (26040);
    for (size_t i = 0; i < s->pcm.size(); ++i)
        s->pcm[i] = (int16_t) (1800.0 * std::sin (2.0 * 3.14159265358979 * 9000.0 * (double) i / 26040.0));
    auto c = cmd (rk::Command::Type::SetSample, pad);
    c.sample = s.get();
    e.postFromUi (c);
    auto p = cmd (rk::Command::Type::SetPadParams, pad);
    p.pad.tune = tune;
    e.postFromUi (p);
    e.postFromUi (cmd (rk::Command::Type::TriggerPad, pad));
    auto out = render (e, 24000);
    return rms (out, 4000);
}

void testTrackingFilter()
{
    // Channel 1 tracks pitch: a 9 kHz tone tuned down 8 semitones (5.7 kHz) passes,
    // and its level stays similar to the untuned case because the filter follows.
    const double ch1Down = toneRmsThroughChannel (0, -8.0f);
    const double ch1 = toneRmsThroughChannel (0, 0.0f);
    const double ch3 = toneRmsThroughChannel (2, 0.0f);
    const double ch7 = toneRmsThroughChannel (6, 0.0f);
    std::printf ("  9 kHz tone rms: ch1 %.3f (-8 st %.3f), ch3 %.3f, ch7 %.3f\n", ch1, ch1Down, ch3, ch7);
    CHECK (ch7 > ch3);           // unfiltered is brightest
    CHECK (ch1Down > 0.1);
    CHECK (ch1 > 0.1);
}

void testMidiClockSync()
{
    rk::Engine e;
    e.prepare (48000.0);
    e.postFromUi (cmd (rk::Command::Type::SetSync, (int) rk::SyncMode::MidiClock));
    e.postFromMidi (cmd (rk::Command::Type::MidiStart));
    render (e, 64);
    CHECK (e.status().playing.load());

    for (int i = 0; i < 24; ++i) // one quarter note of clock
    {
        e.postFromMidi (cmd (rk::Command::Type::MidiClock, 0, i == 0 ? 0.0f : 0.0208333f));
        render (e, 64);
    }
    CHECK (e.status().tick.load() == rk::kPpqn);
    CHECK (std::abs (e.status().externalTempo.load() - 120.0f) < 1.0f);

    e.postFromMidi (cmd (rk::Command::Type::MidiStop));
    render (e, 64);
    CHECK (! e.status().playing.load());
}

void testRetriggerCutsSameChannel()
{
    rk::Engine e;
    e.prepare (48000.0);
    auto loud = std::make_shared<rk::SampleData>();
    loud->pcm.assign (26040, 1800);
    auto c = cmd (rk::Command::Type::SetSample, 0); // A1, channel 1
    c.sample = loud.get();
    e.postFromUi (c);
    // B1 (pad 8) shares channel 1 and has no sound: triggering it must not cut A1
    // because an empty pad does not start a voice, but an assigned one would.
    auto b = cmd (rk::Command::Type::SetSample, 8);
    auto quiet = std::make_shared<rk::SampleData>();
    quiet->pcm.assign (100, 0);
    b.sample = quiet.get();
    e.postFromUi (b);

    e.postFromUi (cmd (rk::Command::Type::TriggerPad, 0));
    render (e, 4800);
    e.postFromUi (cmd (rk::Command::Type::TriggerPad, 8));
    render (e, 4800);
    auto tail = render (e, 4800);
    CHECK (rms (tail) < 1e-3); // channel 1 now plays the short silent sound
}

std::vector<float> renderWithInput (rk::Engine& e, const std::vector<float>& input)
{
    std::vector<float> l (input.size()), r (input.size());
    for (size_t done = 0; done < input.size(); done += 256)
    {
        const int n = (int) std::min<size_t> (256, input.size() - done);
        e.process (input.data() + done, l.data() + done, r.data() + done, n);
    }
    return l;
}

void testLtcRoundTrip()
{
    for (int fps : { 24, 25, 30 })
    {
        rk::LtcEncoder enc (48000.0, fps);
        std::vector<float> audio;
        rk::Timecode tc { 1, 2, 3, 4 };
        for (int i = 0; i < 12; ++i)
            enc.appendFrame (rk::Timecode::fromFrames (tc.toFrames (fps) + i, fps), audio);

        rk::LtcDecoder dec;
        dec.setSampleRate (48000.0);
        int frames = 0;
        for (auto x : audio)
            frames += dec.process (x) ? 1 : 0;
        const auto last = dec.lastTimecode();
        std::printf ("  %d fps: %d frames decoded, last %02d:%02d:%02d:%02d\n", fps, frames, last.hours, last.minutes, last.seconds, last.frames);
        CHECK (frames >= 10);
        // The final frame's last bit only ends at the next transition, so 11 of 12 complete.
        CHECK (last == rk::Timecode::fromFrames (tc.toFrames (fps) + 10, fps));
    }
}

void testSamplerArmAndForce()
{
    rk::Engine e;
    e.prepare (48000.0);
    e.postFromUi (cmd (rk::Command::Type::SetThreshold, 0, -20.0f)); // 0.1
    e.postFromUi (cmd (rk::Command::Type::ArmSampling, 0, 0.5f));

    // 0.2 s of quiet, then a loud tone: recording must begin at the tone.
    std::vector<float> in (48000, 0.0f);
    for (size_t i = 0; i < in.size(); ++i)
        in[i] = i < 9600 ? 0.01f : 0.8f * (float) std::sin ((double) i * 0.1);
    renderWithInput (e, in);
    CHECK (e.status().samplerState.load() == (int) rk::SamplerState::Done);

    std::vector<float> got;
    CHECK (e.takeCapture (got));
    CHECK (got.size() == 24000);
    float early = 0.0f;
    for (size_t i = 0; i < 100; ++i)
        early = std::max (early, std::abs (got[i]));
    CHECK (early > 0.1f); // starts with the tone, not the quiet part
    CHECK (e.status().samplerState.load() == (int) rk::SamplerState::Idle);
    CHECK (e.status().inputLevel.load() > 0.5f);

    e.postFromUi (cmd (rk::Command::Type::ForceSampling, 0, 0.1f));
    renderWithInput (e, std::vector<float> (6000, 0.0f));
    CHECK (e.takeCapture (got) && got.size() == 4800);
}

std::vector<float> clickTrack (double bpm, double seconds, double rate = 48000.0)
{
    std::vector<float> v ((size_t) (seconds * rate), 0.0f);
    const double period = 60.0 / bpm * rate;
    for (double t = 0.0; t < (double) v.size(); t += period)
        for (int i = 0; i < 200 && (size_t) t + (size_t) i < v.size(); ++i)
            v[(size_t) t + (size_t) i] = 0.9f * (float) std::exp (-i / 40.0);
    return v;
}

void testClickSync()
{
    rk::Engine e;
    e.prepare (48000.0);
    e.postFromUi (cmd (rk::Command::Type::SetSync, (int) rk::SyncMode::Click, (float) rk::kPpqn));
    e.postFromUi (cmd (rk::Command::Type::Play)); // waits for the first click
    renderWithInput (e, std::vector<float> (4800, 0.0f));
    CHECK (! e.status().playing.load());

    auto track = clickTrack (100.0, 6.0);
    renderWithInput (e, track);
    std::printf ("  click tempo %.2f, tick %d\n", e.status().syncTempo.load(), e.status().tick.load());
    CHECK (e.status().playing.load());
    CHECK (std::abs (e.status().syncTempo.load() - 100.0f) < 1.0f);
    // 6 s at 100 BPM = 10 beats; the 2-bar segment (8 beats) has wrapped once: about beat 2.
    const int tick = e.status().tick.load();
    CHECK (std::abs (tick - 2 * rk::kPpqn) < 24);

    renderWithInput (e, std::vector<float> (48000 * 3, 0.0f)); // clicks stop → transport stops
    CHECK (! e.status().playing.load());
}

void testSmpteChase()
{
    rk::Engine e;
    e.prepare (48000.0);
    e.postFromUi (cmd (rk::Command::Type::SetTempo, 0, 120.0f));
    e.postFromUi (cmd (rk::Command::Type::SetSync, (int) rk::SyncMode::Smpte, 25.0f));
    rk::Timecode start { 1, 0, 0, 0 };
    auto c = cmd (rk::Command::Type::SetSmpteStart, start.toFrames (25));
    e.postFromUi (c);

    // Timecode from 00:59:59:00 for 4 seconds: the sequencer starts at 01:00:00:00.
    rk::LtcEncoder enc (48000.0, 25);
    std::vector<float> audio;
    const int from = start.toFrames (25) - 25;
    for (int i = 0; i < 100; ++i)
        enc.appendFrame (rk::Timecode::fromFrames (from + i, 25), audio);

    std::vector<float> first (audio.begin(), audio.begin() + 48000 / 2);
    renderWithInput (e, first);
    CHECK (! e.status().playing.load());
    CHECK (e.status().timecodeRunning.load());

    std::vector<float> rest (audio.begin() + 48000 / 2, audio.end());
    renderWithInput (e, rest);
    // 3 s after the start point at 120 BPM = 6 beats = 576 ticks.
    std::printf ("  smpte tick %d (expected about 576), tc %d\n", e.status().tick.load(), e.status().timecode.load());
    CHECK (e.status().playing.load());
    CHECK (std::abs (e.status().tick.load() - 576) < 30);

    renderWithInput (e, std::vector<float> (48000, 0.0f)); // timecode stops → stop
    CHECK (! e.status().playing.load());
}

void testFifoResampler()
{
    // 48 kHz producer → 44.1 kHz consumer, in blocks of different sizes, like a loopback
    // capture thread feeding the audio callback.
    rk::FifoResampler fifo;
    fifo.prepare (48000.0, 44100.0, 1.0);

    std::vector<float> produced (48000 * 2);
    for (size_t i = 0; i < produced.size(); ++i)
        produced[i] = 0.5f * (float) std::sin (2.0 * 3.14159265358979 * 1000.0 * (double) i / 48000.0);

    std::vector<float> consumed;
    size_t fed = 0;
    std::vector<float> block (441);
    while (fed < produced.size())
    {
        const size_t n = std::min<size_t> (480, produced.size() - fed);
        fifo.push (produced.data() + fed, (int) n);
        fed += n;
        fifo.pull (block.data(), 441);
        consumed.insert (consumed.end(), block.begin(), block.end());
    }

    // Count zero crossings over the second half: 1 kHz at 44.1 kHz.
    const size_t from = consumed.size() / 2;
    int crossings = 0;
    for (size_t i = from + 1; i < consumed.size(); ++i)
        crossings += (consumed[i - 1] < 0.0f) != (consumed[i] < 0.0f) ? 1 : 0;
    const double seconds = (double) (consumed.size() - from) / 44100.0;
    const double freq = crossings / 2.0 / seconds;
    std::printf ("  resampled tone %.1f Hz, rms %.3f, buffered %d\n", freq, rms (consumed, from), fifo.available());
    CHECK (std::abs (freq - 1000.0) < 5.0);
    CHECK (std::abs (rms (consumed, from) - 0.3536) < 0.02);
}

void testPreviewVoice()
{
    rk::Engine e;
    e.prepare (48000.0);
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.assign (2604, 1500); // 100 ms
    auto c = cmd (rk::Command::Type::PreviewSample);
    c.sample = s.get();
    e.postFromUi (c);
    auto out = render (e, 6000);             // 125 ms: the sound plus the output filter's delay
    CHECK (rms (out) > 0.3);                 // plays without being on a pad
    auto after = render (e, 4800);
    CHECK (rms (after) < 1.0e-3);            // and ends with the sound
    e.postFromUi (c);
    render (e, 512);
    e.postFromUi (cmd (rk::Command::Type::PreviewSample)); // nullptr stops it
    CHECK (rms (render (e, 2048), 512) < 1.0e-3);
}

void testOfflineRender()
{
    rk::ProjectState project;
    project.tempo = 120.0;
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.assign (2604, 1800); // 100 ms
    project.pads[0].sample = s;

    auto store = rk::SequenceStore::create();
    store->segments[3].bars = 1;                     // 1 bar at 120 BPM = 2 s
    store->segments[3].insert ({ 0, 0, 127, 0, rk::kPadTune });
    store->songs[2].insert (0, { rk::SongStep::Type::RepeatStart, 3, 0 });
    store->songs[2].insert (1, rk::SongStep::segment (3));
    store->songs[2].insert (2, { rk::SongStep::Type::RepeatEnd, 0, 0 });
    store->songs[2].insert (3, { rk::SongStep::Type::End, 1, 0 }); // loops: must still end

    auto run = [&] (rk::RenderRequest req, std::vector<double>& onsets) {
        std::vector<float> all;
        auto r = rk::renderOffline (project, *store, req, [&] (const float* l, const float*, int n) {
            all.insert (all.end(), l, l + n);
        });
        bool on = false;
        for (size_t i = 0; i < all.size(); ++i)
        {
            const bool loud = std::abs (all[i]) > 0.1f;
            if (loud && ! on)
                onsets.push_back ((double) i / req.sampleRate);
            on = loud;
        }
        return std::make_pair (r, (double) all.size() / req.sampleRate);
    };

    rk::RenderRequest seg;
    seg.index = 3;
    seg.loops = 2;
    std::vector<double> segOnsets;
    auto [r1, len1] = run (seg, segOnsets);
    std::printf ("  segment x2: %.2f s, %d hits\n", len1, (int) segOnsets.size());
    CHECK (r1.ok);
    CHECK (segOnsets.size() == 2);
    if (segOnsets.size() == 2)
        CHECK (std::abs (segOnsets[1] - segOnsets[0] - 2.0) < 0.01);
    CHECK (len1 > 4.0 && len1 < 4.8); // two bars plus a short tail (stops on silence)

    rk::RenderRequest song;
    song.song = true;
    song.index = 2;
    song.sampleRate = 48000.0;
    std::vector<double> songOnsets;
    auto [r2, len2] = run (song, songOnsets);
    std::printf ("  song: %.2f s, %d hits\n", len2, (int) songOnsets.size());
    CHECK (r2.ok);
    CHECK (songOnsets.size() == 3);   // repeat x3, and the looping End stops the render
    CHECK (len2 > 6.0 && len2 < 7.0);

    rk::RenderRequest empty;
    empty.song = true;
    empty.index = 9;
    std::vector<double> none;
    CHECK (! run (empty, none).first.ok);
}

void testPerformance()
{
    // Eight voices sounding continuously (looping retriggers) for 10 s at 48 kHz.
    rk::Engine e;
    e.prepare (48000.0);
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.resize (26040);
    for (size_t i = 0; i < s->pcm.size(); ++i)
        s->pcm[i] = (int16_t) (1500.0 * std::sin ((double) i * 0.05));
    for (int p = 0; p < 8; ++p)
    {
        auto c = cmd (rk::Command::Type::SetSample, p);
        c.sample = s.get();
        e.postFromUi (c);
    }

    std::vector<float> l (512), r (512);
    const int blocks = 48000 * 10 / 512;
    const auto start = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
    {
        if (b % 90 == 0)
            for (int p = 0; p < 8; ++p)
                e.postFromUi (cmd (rk::Command::Type::TriggerPad, p));
        e.process (l.data(), r.data(), 512);
    }
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    const double factor = 10.0 / secs;
    std::printf ("  8 voices: %.1fx real time (%.1f%% of one core)\n", factor, 100.0 / factor);
    CHECK (factor > 5.0);
}

// ---------------------------------------------------------------------------
// Console
// ---------------------------------------------------------------------------

using rk::StripParam;
using rk::MasterParam;

/** Runs `in` on sampler channel `ch` through a mixer with `settings`; returns L (and R). */
std::vector<float> mix (rk::MixerSettings settings, int ch, const std::vector<float>& in,
                        std::vector<float>* right = nullptr, double tempo = 120.0, rk::Mixer** keep = nullptr)
{
    static rk::Mixer m; // large buffers: keep one around
    m.prepare (48000.0);
    m.setTempo (tempo);
    m.update (settings);
    m.reset();
    std::vector<float> l (in.size()), r (in.size());
    float frame[rk::kNumChannels] = {};
    for (size_t i = 0; i < in.size(); ++i)
    {
        frame[ch] = in[i];
        m.processFrame (frame, l[i], r[i]);
    }
    if (right != nullptr)
        *right = r;
    if (keep != nullptr)
        *keep = &m;
    return l;
}

double db (double ratio) { return 20.0 * std::log10 (std::max (ratio, 1.0e-12)); }

void testMixerParams()
{
    using namespace rk;
    CHECK (kNumMixerParams == kNumStrips * kStripParams + kMasterParams);
    CHECK (formatMixerParam (stripParam (0, StripParam::Ratio), 21.0f) == "inf:1");
    CHECK (formatMixerParam (stripParam (3, StripParam::Fader), -90.0f) == "-inf dB");
    CHECK (formatMixerParam (masterParam (MasterParam::DelayTime), 3.0f) == "1/8D");
    CHECK (formatMixerParam (stripParam (0, StripParam::Pan), -0.5f) == "L50");
    for (float pos : { 0.0f, 0.2f, 0.5f, 0.72f, 0.9f, 1.0f })
    {
        CHECK (std::fabs (faderDbToPosition (faderPositionToDb (pos)) - pos) < 1.0e-4f);
        for (int id : { stripParam (1, StripParam::HfFreq), stripParam (1, StripParam::Ratio),
                        stripParam (1, StripParam::CompThreshold), masterParam (MasterParam::BusThreshold) })
            CHECK (std::fabs (mixerParamToPosition (id, mixerPositionToParam (id, pos)) - pos) < 1.0e-4f);
    }
    CHECK (std::fabs (faderPositionToDb (0.72f)) < 0.01f);
    // Thresholds: clockwise lowers them.
    CHECK (mixerPositionToParam (stripParam (0, StripParam::CompThreshold), 1.0f) == -20.0f);
}

void testMixerFlat()
{
    using namespace rk;
    std::vector<float> r;
    const auto in = sine (1000.0, 48000.0, 0.5, 0.5f);
    const auto l = mix (defaultMixerSettings(), 0, in, &r);
    // Centre pan, unity fader: each side carries the input level.
    CHECK (std::fabs (db (rms (l, 4800) / rms (in, 4800))) < 0.1);
    CHECK (std::fabs (db (rms (r, 4800) / rms (in, 4800))) < 0.1);

    auto s = defaultMixerSettings();
    s[(size_t) stripParam (0, StripParam::Pan)] = -1.0f;
    const auto hardLeft = mix (s, 0, in, &r);
    CHECK (rms (r, 4800) < 1.0e-4);
    CHECK (std::fabs (db (rms (hardLeft, 4800) / rms (in, 4800)) - 3.01) < 0.1); // -3 dB pan law, centre = 0 dB
}

void testMixerFiltersAndEq()
{
    using namespace rk;
    auto s = defaultMixerSettings();
    s[(size_t) stripParam (2, StripParam::Hpf)] = 200.0f;
    const auto low = sine (50.0, 48000.0, 1.0);
    const auto out = mix (s, 2, low);
    std::printf ("  HPF 200 Hz at 50 Hz: %.1f dB\n", db (rms (out, 24000) / rms (low, 24000)));
    CHECK (db (rms (out, 24000) / rms (low, 24000)) < -25.0);

    s = defaultMixerSettings();
    s[(size_t) stripParam (2, StripParam::LmfGain)] = 12.0f;
    s[(size_t) stripParam (2, StripParam::LmfFreq)] = 1000.0f;
    const auto mid = sine (1000.0, 48000.0, 0.5, 0.1f);
    const double gain = db (rms (mix (s, 2, mid), 4800) / rms (mid, 4800));
    std::printf ("  LMF +12 dB at 1 kHz: %.2f dB\n", gain);
    CHECK (std::fabs (gain - 12.0) < 0.3);

    // EQ IN off: flat again.
    s[(size_t) stripParam (2, StripParam::EqIn)] = 0.0f;
    CHECK (std::fabs (db (rms (mix (s, 2, mid), 4800) / rms (mid, 4800))) < 0.1);

    // DYN S-C: the EQ shapes only the side-chain, the audio stays flat.
    s[(size_t) stripParam (2, StripParam::EqIn)] = 1.0f;
    s[(size_t) stripParam (2, StripParam::DynSc)] = 1.0f;
    CHECK (std::fabs (db (rms (mix (s, 2, mid), 4800) / rms (mid, 4800))) < 0.1);

    // HF shelf, both characters.
    for (float black : { 0.0f, 1.0f })
    {
        s = defaultMixerSettings();
        s[(size_t) stripParam (2, StripParam::HfGain)] = -10.0f;
        s[(size_t) stripParam (2, StripParam::HfFreq)] = 3000.0f;
        s[(size_t) stripParam (2, StripParam::EqBlack)] = black;
        const auto hi = sine (14000.0, 48000.0, 0.5, 0.1f);
        const double g = db (rms (mix (s, 2, hi), 4800) / rms (hi, 4800));
        CHECK (std::fabs (g + 10.0) < 1.0);
    }
}

void testMixerDynamics()
{
    using namespace rk;
    rk::Mixer* m = nullptr;
    auto s = defaultMixerSettings();
    s[(size_t) stripParam (0, StripParam::CompIn)] = 1.0f;
    s[(size_t) stripParam (0, StripParam::CompThreshold)] = -20.0f;
    s[(size_t) stripParam (0, StripParam::Ratio)] = 21.0f; // limiter
    const auto loud = sine (200.0, 48000.0, 1.0, 1.0f);
    const auto out = mix (s, 0, loud, nullptr, 120.0, &m);
    MixerMeters meters;
    m->publish (meters);
    const double change = db (rms (out, 24000) / rms (loud, 24000));
    std::printf ("  compressor -20 dB, inf:1: %.1f dB, GR %.1f dB\n", change, meters.compGr[0].load());
    CHECK (change < -6.0 && change > -14.0); // 20 dB reduction, partly made up again
    CHECK (meters.compGr[0].load() > 17.0f);

    // Gate: a quiet signal under the threshold is pulled down by the range.
    s = defaultMixerSettings();
    s[(size_t) stripParam (0, StripParam::GateIn)] = 1.0f;
    s[(size_t) stripParam (0, StripParam::GateMode)] = 1.0f;
    s[(size_t) stripParam (0, StripParam::GateThreshold)] = -10.0f;
    s[(size_t) stripParam (0, StripParam::GateRange)] = 40.0f;
    s[(size_t) stripParam (0, StripParam::GateRelease)] = 0.1f;
    const auto quiet = sine (200.0, 48000.0, 1.5, 0.05f);
    const double gated = db (rms (mix (s, 0, quiet), 48000) / rms (quiet, 48000));
    std::printf ("  gate: %.1f dB\n", gated);
    CHECK (gated < -35.0);
    // … and a loud one passes.
    CHECK (std::fabs (db (rms (mix (s, 0, loud), 24000) / rms (loud, 24000))) < 0.5);
}

void testMixerRouting()
{
    using namespace rk;
    const auto in = sine (440.0, 48000.0, 0.3, 0.5f);

    // Solo strip 2: strip 1 goes quiet.
    auto s = defaultMixerSettings();
    s[(size_t) stripParam (1, StripParam::Solo)] = 1.0f;
    CHECK (rms (mix (s, 0, in), 4800) < 1.0e-4);
    CHECK (rms (mix (s, 1, in), 4800) > 0.3);

    // Cut.
    s = defaultMixerSettings();
    s[(size_t) stripParam (4, StripParam::Cut)] = 1.0f;
    CHECK (rms (mix (s, 4, in), 4800) < 1.0e-4);

    // An unplugged individual output lands on the Mix Out strip.
    s = defaultMixerSettings();
    s[(size_t) stripParam (5, StripParam::Plugged)] = 0.0f;
    s[(size_t) stripParam (5, StripParam::Fader)] = -90.0f;  // its own strip no longer matters
    CHECK (rms (mix (s, 5, in), 4800) > 0.3);
    s[(size_t) stripParam (kMixOutStrip, StripParam::Cut)] = 1.0f;
    CHECK (rms (mix (s, 5, in), 4800) < 1.0e-4);
}

void testMixerEffects()
{
    using namespace rk;
    std::vector<float> impulse (48000 * 2, 0.0f), r;
    impulse[0] = 1.0f;

    // Delay at 120 BPM, 1/4: the first echo is 0.5 s later on the left, then bounces right.
    auto s = defaultMixerSettings();
    s[(size_t) stripParam (0, StripParam::Aux2)] = 1.0f;
    s[(size_t) masterParam (MasterParam::DelayTime)] = 5.0f;
    s[(size_t) masterParam (MasterParam::DelayReturn)] = 1.0f;
    s[(size_t) stripParam (0, StripParam::Cut)] = 0.0f;
    const auto l = mix (s, 0, impulse, &r, 120.0);
    auto loudest = [] (const std::vector<float>& v, size_t from, size_t to) {
        size_t at = from;
        for (size_t i = from; i < to; ++i)
            if (std::fabs (v[i]) > std::fabs (v[at]))
                at = i;
        return at;
    };
    const size_t echo = loudest (l, 1000, 40000);
    std::printf ("  delay echo at %.3f s (left), %.3f s (right)\n", echo / 48000.0, loudest (r, 30000, 90000) / 48000.0);
    CHECK (echo > 23900 && echo < 24100);
    CHECK (std::fabs ((double) loudest (r, 30000, 90000) - 48000.0) < 200.0);

    // Reverb: a tail long after the dry hit.
    s = defaultMixerSettings();
    s[(size_t) stripParam (0, StripParam::Aux1)] = 1.0f;
    const auto wet = mix (s, 0, impulse, &r);
    CHECK (rms (wet, 9600) > 1.0e-4);
    CHECK (rms (r, 9600) > 1.0e-4);

    // Bus compressor squeezes a loud mix.
    s = defaultMixerSettings();
    s[(size_t) masterParam (MasterParam::BusIn)] = 1.0f;
    s[(size_t) masterParam (MasterParam::BusThreshold)] = -20.0f;
    const auto loud = sine (200.0, 48000.0, 1.0, 1.0f);
    CHECK (db (rms (mix (s, 0, loud), 24000) / rms (loud, 24000)) < -6.0);
}

void testEngineThroughMixer()
{
    // A pad on channel 1 is silenced by strip 1's fader, and the meters see it.
    rk::Engine e;
    e.prepare (48000.0);
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.assign (26040, 0);
    for (size_t i = 0; i < s->pcm.size(); ++i)
        s->pcm[i] = (int16_t) (1500.0 * std::sin ((double) i * 0.1));
    auto c = cmd (rk::Command::Type::SetSample, 0);
    c.sample = s.get();
    e.postFromUi (c);
    e.postFromUi (cmd (rk::Command::Type::TriggerPad, 0));
    const auto on = render (e, 4800);
    CHECK (rms (on, 480) > 0.05);
    CHECK (e.mixerMeters().level[0].load() > 0.05f);

    e.setMixerParam (rk::stripParam (0, StripParam::Fader), -90.0f);
    render (e, 9600); // fader glide
    const auto off = render (e, 4800);
    CHECK (rms (off) < 1.0e-4);
}

void testMixerPerformance()
{
    // Every strip with filters, both dynamics, EQ and sends, plus reverb, delay and bus comp.
    rk::Engine e;
    e.prepare (48000.0);
    using namespace rk;
    for (int st = 0; st < kNumStrips; ++st)
    {
        e.setMixerParam (stripParam (st, StripParam::Hpf), 80.0f);
        e.setMixerParam (stripParam (st, StripParam::Lpf), 12000.0f);
        e.setMixerParam (stripParam (st, StripParam::CompIn), 1.0f);
        e.setMixerParam (stripParam (st, StripParam::GateIn), 1.0f);
        e.setMixerParam (stripParam (st, StripParam::Drive), 1.0f);
        e.setMixerParam (stripParam (st, StripParam::HmfGain), 4.0f);
        e.setMixerParam (stripParam (st, StripParam::Aux1), 0.5f);
        e.setMixerParam (stripParam (st, StripParam::Aux2), 0.5f);
    }
    e.setMixerParam (masterParam (MasterParam::BusIn), 1.0f);
    auto s = std::make_shared<rk::SampleData>();
    s->pcm.resize (26040);
    for (size_t i = 0; i < s->pcm.size(); ++i)
        s->pcm[i] = (int16_t) (1500.0 * std::sin ((double) i * 0.05));
    for (int p = 0; p < 8; ++p)
    {
        auto c = cmd (rk::Command::Type::SetSample, p);
        c.sample = s.get();
        e.postFromUi (c);
    }
    std::vector<float> l (512), r (512);
    const int blocks = 48000 * 10 / 512;
    const auto start = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
    {
        if (b % 90 == 0)
            for (int p = 0; p < 8; ++p)
                e.postFromUi (cmd (rk::Command::Type::TriggerPad, p));
        e.process (l.data(), r.data(), 512);
    }
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    std::printf ("  full console: %.1fx real time (%.1f%% of one core)\n", 10.0 / secs, 10.0 * secs);
    CHECK (10.0 / secs > 4.0);
}

} // namespace

int main()
{
    const std::vector<std::pair<const char*, std::function<void()>>> tests {
        { "quantise", testQuantise },
        { "sampling", testSampling },
        { "segment editing", testSegmentEditing },
        { "engine plays pad", testEnginePlaysPad },
        { "tune by clock", testTunePitchesByClock },
        { "sequencer timing", testSequencerTiming },
        { "recording quantises", testRecordingQuantises },
        { "count-in", testCountIn },
        { "sampling speed", testSamplingSpeed },
        { "song mode", testSongMode },
        { "subsong and trigger", testSubsongAndTrigger },
        { "note repeat and erase", testNoteRepeatAndErase },
        { "channel assign and loop", testChannelAssignAndLoop },
        { "tracking filter", testTrackingFilter },
        { "midi clock sync", testMidiClockSync },
        { "retrigger cuts channel", testRetriggerCutsSameChannel },
        { "ltc round trip", testLtcRoundTrip },
        { "sampler arm and force", testSamplerArmAndForce },
        { "click sync", testClickSync },
        { "smpte chase", testSmpteChase },
        { "fifo resampler", testFifoResampler },
        { "preview voice", testPreviewVoice },
        { "offline render", testOfflineRender },
        { "performance", testPerformance },
        { "mixer parameters", testMixerParams },
        { "mixer flat", testMixerFlat },
        { "mixer filters and eq", testMixerFiltersAndEq },
        { "mixer dynamics", testMixerDynamics },
        { "mixer routing", testMixerRouting },
        { "mixer effects", testMixerEffects },
        { "engine through mixer", testEngineThroughMixer },
        { "mixer performance", testMixerPerformance },
    };

    for (const auto& [name, fn] : tests)
    {
        std::printf ("[%s]\n", name);
        fn();
    }

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

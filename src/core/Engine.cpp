// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Engine.h"

#include <algorithm>
#include <cmath>

namespace rk
{
namespace
{
/** Output-channel filter character. Values are approximations to be calibrated against
    recordings of the hardware; see docs/ARCHITECTURE.md. */
struct ChannelFilterSpec
{
    enum class Kind { Tracking, Fixed, Open } kind;
    float cutoffHz;  ///< Fixed cutoff, or the cutoff at 0 semitones for Tracking.
    float resonance;
};

/** Channels 1–2: the filter follows the playback clock (pitch), so the images of the
    zero-order-hold output move with the sound and are removed at any tuning.
    Channels 3–6: fixed low-pass. Channels 7–8: unfiltered. */
constexpr std::array<ChannelFilterSpec, kNumChannels> kChannelFilters { {
    { ChannelFilterSpec::Kind::Tracking, 12200.0f, 0.2f },
    { ChannelFilterSpec::Kind::Tracking, 12200.0f, 0.2f },
    { ChannelFilterSpec::Kind::Fixed,    10000.0f, 0.15f },
    { ChannelFilterSpec::Kind::Fixed,    10000.0f, 0.15f },
    { ChannelFilterSpec::Kind::Fixed,    10000.0f, 0.15f },
    { ChannelFilterSpec::Kind::Fixed,    10000.0f, 0.15f },
    { ChannelFilterSpec::Kind::Open,     20000.0f, 0.0f },
    { ChannelFilterSpec::Kind::Open,     20000.0f, 0.0f },
} };

double decaySeconds (int decay) noexcept
{
    // 0 → 20 ms … 30 → ~3.6 s; 31 means "no decay".
    return 0.02 * std::pow (2.0, decay * 7.5 / 30.0);
}
} // namespace

Engine::Engine() : store (SequenceStore::create())
{
    const auto defaults = defaultMixerSettings();
    for (int i = 0; i < kNumMixerParams; ++i)
        mixerBank[(size_t) i].store (defaults[(size_t) i], std::memory_order_relaxed);
    prepare (44100.0);
}

void Engine::prepare (double hostSampleRate)
{
    hostRate = hostSampleRate > 0.0 ? hostSampleRate : 44100.0;
    internalRate = hostRate * kOversampling;

    for (int ch = 0; ch < kNumChannels; ++ch)
    {
        ladders[(size_t) ch].setSampleRate (internalRate);
        ladders[(size_t) ch].setCutoff (kChannelFilters[(size_t) ch].cutoffHz);
        ladders[(size_t) ch].reset();
        outputStage[(size_t) ch].setup (internalRate, kChannelFilters[(size_t) ch].cutoffHz);
        outputStage[(size_t) ch].reset();
        voices[(size_t) ch] = {};
    }

    for (auto& d : channelDecimators)
        d.setup (kOversampling, 128);
    directDecimator.setup (kOversampling, 128);
    mixer.prepare (hostRate);
    mixerSeen = ~0u;
    syncMixer();
    mixer.reset();

    // Room for the longest sound at the host rate, allocated here and never on the audio thread.
    capture.assign ((size_t) std::ceil (hostRate * (kMaxSampleSeconds + 0.1)), 0.0f);
    capturePos = 0;
    state.samplerState.store ((int) SamplerState::Idle);
    clicks.setSampleRate (hostRate);
    clicks.setThreshold (threshold);
    ltc.setSampleRate (hostRate);
}

bool Engine::takeCapture (std::vector<float>& out)
{
    if (state.samplerState.load (std::memory_order_acquire) != (int) SamplerState::Done)
        return false;
    out.assign (capture.begin(), capture.begin() + std::min<size_t> ((size_t) capturePos, capture.size()));
    state.samplerState.store ((int) SamplerState::Idle, std::memory_order_release);
    return true;
}

bool Engine::postFromUi (const Command& c) noexcept
{
    if (! uiQueue.push (c))
        return false;
    ++uiPosted;
    return true;
}

bool Engine::postFromMidi (const Command& c) noexcept
{
    return midiQueue.push (c);
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

void Engine::handle (const Command& c) noexcept
{
    using T = Command::Type;

    switch (c.type)
    {
        case T::TriggerPad:
            if (c.index >= 0 && c.index < kNumPads)
            {
                triggerPad (c.index, c.velocity, c.tune, c.fixedLevel);
                if (c.live && recording && playing && ! waitingForTrigger)
                {
                    // During the count-in only a hit just ahead of the downbeat counts (on beat 1).
                    if (countInLeft <= 0.0)
                        recordHit (c.index, c.velocity, c.tune, c.fixedLevel, tickPos, false);
                    else if (countInLeft <= kPpqn / 4)
                        recordHit (c.index, c.velocity, c.tune, c.fixedLevel, -countInLeft, false);
                }
            }
            break;

        case T::SetPadParams:
            if (c.index >= 0 && c.index < kNumPads)
            {
                // A changed channel assignment must not leave the old voice reading this pad.
                const int oldCh = channelFor (c.index, pads[(size_t) c.index]);
                pads[(size_t) c.index] = c.pad;
                if (oldCh != channelFor (c.index, c.pad) && voices[(size_t) oldCh].pad == c.index)
                    voices[(size_t) oldCh].active = false;
            }
            break;

        case T::SetChannel:
            if (c.index >= 0 && c.index < kNumChannels)
                channels[(size_t) c.index] = c.channel;
            break;

        case T::SetSample:
            if (c.index >= 0 && c.index < kNumPads)
            {
                for (auto& v : voices)
                    if (v.active && v.pad == c.index)
                        v.active = false;
                samples[(size_t) c.index] = c.sample;
            }
            break;

        case T::Play:
            if (syncMode == SyncMode::Internal)
                startTransport();
            else if (syncMode == SyncMode::Click)
                startOnClick = true; // the first click starts the sequencer
            break;

        case T::Stop:
            startOnClick = false;
            if (syncMode != SyncMode::MidiClock)
                stopTransport();
            break;

        case T::SetRecord:   recording = c.value != 0.0f; break;
        case T::SetTempo:    tempo = std::clamp ((double) c.value, kMinTempo, kMaxTempo); break;
        case T::SetMasterVolume: masterVolume = std::clamp (c.value, 0.0f, 2.0f); break;
        case T::SetMetronomeVolume: metronomeVolume = std::clamp (c.value, 0.0f, 1.0f); break;

        case T::SetCountIn:
            countInBars = std::clamp (c.index, 0, 4);
            break;

        case T::SetMetronome:
            metronome = c.value != 0.0f;
            if (c.index > 0)
                metronomeTicks = c.index;
            break;

        case T::SelectSegment:
            selectedSegment = std::clamp (c.index, 0, kNumSegments - 1);
            if (! playing || playMode == PlayMode::Segment)
            {
                playingSegment = selectedSegment;
                if (playing)
                {
                    const auto len = (double) store->segments[(size_t) playingSegment].lengthTicks();
                    tickPos = std::fmod (tickPos, len);
                }
            }
            break;

        case T::SelectSong:
            selectedSong = std::clamp (c.index, 0, kNumSongs - 1);
            if (! playing)
                song = selectedSong;
            break;

        case T::SetPlayMode:
            playMode = c.index == (int) PlayMode::Song ? PlayMode::Song : PlayMode::Segment;
            if (playing)
                stopTransport();
            break;

        case T::SetSync:
            syncMode = (SyncMode) std::clamp (c.index, 0, (int) SyncMode::Click);
            pendingClockTicks = 0;
            smoothedClockInterval = 0.0;
            startOnClick = false;
            lastClick = -1;
            clickInterval = clickTempo = 0.0;
            clicks.reset();
            ltc.reset();
            lastTimecodeSample = -1;
            if (syncMode == SyncMode::Click && c.value > 0.0f)
                clickTicks = std::clamp ((int) c.value, 1, kPpqn * 4);
            if (syncMode == SyncMode::Smpte && c.value > 0.0f)
                smpteFps = std::clamp ((int) c.value, 24, 30);
            state.syncMode.store ((int) syncMode);
            if (playing)
                stopTransport();
            break;

        case T::SetSmpteStart:
            smpteStart = std::max (0, c.index);
            break;

        case T::SetInputGain:
            inputGain = std::pow (10.0f, std::clamp (c.value, -24.0f, 24.0f) / 20.0f);
            break;

        case T::SetThreshold:
            threshold = std::pow (10.0f, std::clamp (c.value, -60.0f, 0.0f) / 20.0f);
            clicks.setThreshold (threshold);
            break;

        case T::ArmSampling:
        case T::ForceSampling:
            if (state.samplerState.load() != (int) SamplerState::Done && ! capture.empty())
            {
                captureTarget = std::clamp ((int) (c.value * hostRate), 1, (int) capture.size());
                capturePos = 0;
                state.samplerTarget.store (captureTarget);
                state.samplerFrames.store (0);
                state.samplerState.store ((int) (c.type == T::ArmSampling ? SamplerState::Armed : SamplerState::Recording));
            }
            break;

        case T::PreviewSample:
            preview = {};
            if (c.sample != nullptr && ! c.sample->pcm.empty())
            {
                preview.sample = c.sample;
                preview.end = (uint32_t) c.sample->pcm.size();
                // Played like a pad: the clock follows the tuning (c.value, semitones).
                preview.increment = kNativeSampleRate / internalRate
                                    * std::pow (2.0, std::clamp ((double) c.value, (double) kMinTune, (double) kMaxTune) / 12.0);
                preview.gain = 0.9f;
                preview.active = true;
            }
            break;

        case T::CancelSampling:
            if (state.samplerState.load() != (int) SamplerState::Done)
                state.samplerState.store ((int) SamplerState::Idle);
            break;

        case T::AllSoundOff:
            for (auto& v : voices)
                v.active = false;
            break;

        case T::NoteRepeat:
            repeatPad = c.index >= 0 && c.index < kNumPads ? c.index : -1;
            repeatVelocity = c.velocity;
            repeatTune = c.tune;
            repeatFixedLevel = c.fixedLevel;
            repeatClock = 0.0;
            break;

        case T::EraseHold:
            erasePad = c.index >= 0 && c.index < kNumPads ? c.index : -1;
            break;

        case T::SongContinue:
            if (waitingForTrigger)
            {
                // The Trigger step has been passed: load whatever follows it.
                waitingForTrigger = false;
                tickPos = 0.0;
                ScopedSpinLock sl (store->lock);
                const auto r = enterSongStep();
                if (r == StepResult::Wait)
                    waitingForTrigger = true;
                else if (r == StepResult::End)
                    playing = false;
            }
            break;

        case T::MidiClock:
            if (syncMode == SyncMode::MidiClock)
            {
                if (playing)
                    pendingClockTicks += kMidiClockTicks;

                if (c.value > 0.0f && c.value < 0.5f)
                {
                    const double interval = c.value;
                    smoothedClockInterval = smoothedClockInterval <= 0.0
                                                ? interval
                                                : smoothedClockInterval * 0.9 + interval * 0.1;
                    state.externalTempo.store ((float) (60.0 / (smoothedClockInterval * 24.0)),
                                               std::memory_order_relaxed);
                }
            }
            break;

        case T::MidiStart:
            if (syncMode == SyncMode::MidiClock)
            {
                pendingClockTicks = 0;
                startTransport();
            }
            break;

        case T::MidiContinue:
            if (syncMode == SyncMode::MidiClock)
                playing = true;
            break;

        case T::MidiStop:
            if (syncMode == SyncMode::MidiClock)
                stopTransport();
            break;
    }
}

// ---------------------------------------------------------------------------
// Voices
// ---------------------------------------------------------------------------

void Engine::triggerPad (int pad, int velocity, float tuneOverride, bool fixedLevel) noexcept
{
    state.padHits[(size_t) pad].fetch_add (1, std::memory_order_relaxed);

    const auto* sample = samples[(size_t) pad];
    if (sample == nullptr || sample->pcm.empty())
        return;

    const auto& p = pads[(size_t) pad];
    const auto size = (uint32_t) sample->pcm.size();
    const uint32_t start = std::min (p.start, size);
    const uint32_t end = p.end == 0 ? size : std::min (p.end, size);
    if (start >= end)
        return;

    const float tune = std::clamp (tuneOverride > kUsePadTune ? tuneOverride : p.tune, kMinTune, kMaxTune);
    const int ch = channelFor (pad, p);

    auto& v = voices[(size_t) ch]; // one voice per output: retrigger cuts
    v.sample = sample;
    v.pad = pad;
    v.pos = start;
    v.end = end;
    v.loop = p.loop && p.loopStart < end;
    v.loopStart = std::max (start, p.loopStart);
    v.increment = kNativeSampleRate * std::pow (2.0, tune / 12.0) / internalRate;

    const float vel = std::clamp (velocity, 1, 127) / 127.0f;
    v.gain = p.level * (p.velocitySensitive || fixedLevel ? vel : 1.0f);
    v.env = 1.0f;
    v.envCoef = p.decay >= kMaxDecay ? 1.0f
                                     : (float) std::exp (-1.0 / (decaySeconds (p.decay) * internalRate));
    v.active = true;

    const auto& spec = kChannelFilters[(size_t) ch];
    if (spec.kind == ChannelFilterSpec::Kind::Tracking)
        ladders[(size_t) ch].setCutoff (spec.cutoffHz * std::pow (2.0f, tune / 12.0f));
}

void Engine::recordHit (int pad, int velocity, float tune, bool fixedLevel, double atTick, bool alreadyScanned) noexcept
{
    auto& seg = activeSegment();
    const int len = seg.lengthTicks();
    const int grid = quantizeTicks (seg.quantize);

    int q = grid > 0 ? (int) std::lround (atTick / grid) * grid : (int) std::floor (atTick);
    bool ahead = q > atTick;
    if (atTick < 0.0) // played just before the downbeat (end of the count-in)
    {
        q = 0;
        ahead = true;
    }
    if (q >= len)
    {
        q -= len;
        ahead = true;
    }

    NoteEvent e;
    e.tick = q;
    e.pad = (uint8_t) pad;
    e.velocity = (uint8_t) std::clamp (velocity, 1, 127);
    e.flags = (uint8_t) ((ahead && ! alreadyScanned ? NoteEvent::skipOnce : 0) | (fixedLevel ? NoteEvent::fixedLevel : 0));
    e.tune = tune > kUsePadTune ? (int8_t) std::clamp ((int) std::lround (tune * 10.0f), -127, 127) : kPadTune;

    ScopedSpinLock sl (store->lock);
    seg.insert (e);
}

// ---------------------------------------------------------------------------
// Transport and songs
// ---------------------------------------------------------------------------

Segment& Engine::activeSegment() noexcept
{
    return store->segments[(size_t) playingSegment];
}

void Engine::applyMix (int mix) noexcept
{
    if (mix < 0 || mix >= kNumMixes || ! store->mixes[(size_t) mix].defined)
        return;
    for (int ch = 0; ch < kNumChannels; ++ch)
        channels[(size_t) ch].volume = store->mixes[(size_t) mix].volume[(size_t) ch];
    state.currentMix.store (mix, std::memory_order_relaxed);
    state.mixChanges.fetch_add (1, std::memory_order_release);
}

Engine::StepResult Engine::enterSongStep() noexcept
{
    for (int guard = 0; guard < 1024; ++guard)
    {
        const auto& s = store->songs[(size_t) song];

        if (songStep >= s.length)
        {
            if (callDepth > 0)
            {
                const auto frame = calls[(size_t) --callDepth];
                while (numRepeats > 0 && repeats[(size_t) numRepeats - 1].depth > callDepth)
                    --numRepeats;
                song = frame.song;
                songStep = frame.step + 1;
                continue;
            }
            return StepResult::End;
        }

        const auto& step = s.steps[(size_t) songStep];
        switch (step.type)
        {
            case SongStep::Type::Segment:
                playingSegment = std::clamp<int> (step.value, 0, kNumSegments - 1);
                return StepResult::Play;

            case SongStep::Type::RepeatStart:
                if (numRepeats < (int) repeats.size())
                    repeats[(size_t) numRepeats++] = { songStep, std::max (1, (int) step.value) - 1, callDepth };
                ++songStep;
                break;

            case SongStep::Type::RepeatEnd:
                if (numRepeats > 0 && repeats[(size_t) numRepeats - 1].depth == callDepth)
                {
                    auto& r = repeats[(size_t) numRepeats - 1];
                    if (r.remaining > 0)
                    {
                        --r.remaining;
                        songStep = r.start + 1;
                        break;
                    }
                    --numRepeats;
                }
                ++songStep;
                break;

            case SongStep::Type::Subsong:
                if (callDepth < kMaxSubsongDepth && step.value != song)
                {
                    calls[(size_t) callDepth++] = { song, songStep };
                    song = std::clamp<int> (step.value, 0, kNumSongs - 1);
                    songStep = std::clamp (store->songs[(size_t) song].firstStep, 0, kMaxSongSteps - 1);
                }
                else
                {
                    ++songStep;
                }
                break;

            case SongStep::Type::End:
                if (step.value == 0 || stopAtSongLoop)
                    return StepResult::End;
                numRepeats = 0;
                callDepth = 0;
                song = selectedSong;
                songStep = std::clamp (store->songs[(size_t) song].firstStep, 0, kMaxSongSteps - 1);
                break;

            case SongStep::Type::Trigger:
                ++songStep;
                return StepResult::Wait;

            case SongStep::Type::TempoChange:
                if (step.value2 > 0)
                    tempo = std::clamp (step.value2 / 10.0, kMinTempo, kMaxTempo);
                ++songStep;
                break;

            case SongStep::Type::MixChange:
                applyMix (step.value);
                ++songStep;
                break;
        }
    }
    return StepResult::End; // nothing playable (e.g. an endless loop of commands)
}

void Engine::startTransport() noexcept
{
    playing = true;
    waitingForTrigger = false;
    tickPos = 0.0;

    if (playMode == PlayMode::Song)
    {
        ScopedSpinLock sl (store->lock);
        song = selectedSong;
        numRepeats = 0;
        callDepth = 0;
        songStep = std::clamp (store->songs[(size_t) song].firstStep, 0, kMaxSongSteps - 1);

        for (;;)
        {
            const auto r = enterSongStep();
            if (r == StepResult::End)
            {
                playing = false;
                return;
            }
            if (r == StepResult::Play)
                return;
            waitingForTrigger = true; // a Trigger step before the first segment
            return;
        }
    }

    playingSegment = selectedSegment;

    // Recording from a standstill: count in first (one bar is "1 2 3 4" in 4/4).
    countInLeft = countInLen = 0.0;
    if (recording && countInBars > 0)
    {
        ScopedSpinLock sl (store->lock);
        countInLen = countInLeft = (double) countInBars * activeSegment().beatsPerBar * kPpqn;
    }
    else
        state.loopStarts.fetch_add (1, std::memory_order_relaxed);
}

void Engine::stopTransport() noexcept
{
    playing = false;
    countInLeft = 0.0;
    waitingForTrigger = false;
    tickPos = 0.0;
    pendingClockTicks = 0;

    ScopedSpinLock sl (store->lock);
    for (auto& seg : store->segments)
        for (int i = 0; i < seg.numEvents; ++i)
            seg.events[(size_t) i].flags &= (uint8_t) ~NoteEvent::skipOnce;
}

bool Engine::advanceToNextSegment() noexcept
{
    if (playMode == PlayMode::Segment)
    {
        playingSegment = selectedSegment;
        return true;
    }

    ++songStep;
    const auto r = enterSongStep();
    if (r == StepResult::Wait)
        waitingForTrigger = true;
    return r != StepResult::End;
}

// ---------------------------------------------------------------------------
// Scheduling
// ---------------------------------------------------------------------------

void Engine::addTrigger (double frame, int pad, int velocity, float tune, bool fixedLevel) noexcept
{
    if (numTriggers < (int) triggers.size())
        triggers[(size_t) numTriggers++] = { frame, pad, velocity, tune, fixedLevel };
}

int Engine::repeatGrid() noexcept
{
    const int q = quantizeTicks (activeSegment().quantize);
    return q > 0 ? q : kPpqn / 4;
}

void Engine::schedule (double ticksPerFrame, int numFrames) noexcept
{
    numTriggers = 0;
    if (ticksPerFrame <= 0.0)
        return;

    ScopedSpinLock sl (store->lock);

    // Note repeat while stopped (or waiting): a free-running clock at the current tempo.
    if ((! playing || waitingForTrigger) && repeatPad >= 0)
    {
        const int grid = repeatGrid();
        const double t0 = repeatClock, t1 = repeatClock + ticksPerFrame * numFrames;
        for (auto t = (int) std::ceil (t0 / grid) * grid; t < t1; t += grid)
            addTrigger ((t - t0) / ticksPerFrame, repeatPad, repeatVelocity, repeatTune, repeatFixedLevel);
        repeatClock = std::fmod (t1, (double) grid * 1024.0);
    }

    if (! playing || waitingForTrigger)
        return;

    double remaining = ticksPerFrame * numFrames;
    double framePos = 0.0;
    int guard = 0;

    // Count-in: clicks on every beat (accent on each bar), the sequence waits at tick 0.
    if (countInLeft > 0.0)
    {
        const int bar = std::max (1, activeSegment().beatsPerBar) * kPpqn;
        const double t0 = countInLen - countInLeft;
        const double t1 = std::min (countInLen, t0 + remaining);
        for (auto beat = (int) std::ceil (t0 / kPpqn) * kPpqn; beat < t1; beat += kPpqn)
            addTrigger ((beat - t0) / ticksPerFrame, beat % bar == 0 ? -2 : -1, 127);
        const double used = t1 - t0;
        countInLeft = countInLen - t1;
        if (countInLeft < 1.0e-9)
        {
            countInLeft = 0.0;
            state.loopStarts.fetch_add (1, std::memory_order_relaxed); // recording starts on this downbeat
        }
        framePos = used / ticksPerFrame;
        remaining -= used;
    }

    while (remaining > 1.0e-9 && playing && ! waitingForTrigger && ++guard < 64)
    {
        auto& seg = activeSegment();
        const double len = seg.lengthTicks();
        const double t0 = tickPos;
        const double t1 = std::min (len, t0 + remaining);

        int write = 0;
        for (int i = 0; i < seg.numEvents; ++i)
        {
            auto e = seg.events[(size_t) i];
            const double st = std::min (seg.swungTick (e.tick), (int) len - 1);
            const bool inRange = st >= t0 && st < t1;

            if (inRange && e.pad == erasePad)
                continue; // Erase held: drop the hit as the playhead passes it

            if (inRange)
            {
                if ((e.flags & NoteEvent::skipOnce) != 0)
                    e.flags &= (uint8_t) ~NoteEvent::skipOnce;
                else
                    addTrigger (framePos + (st - t0) / ticksPerFrame, e.pad, e.velocity,
                                e.tune == kPadTune ? kUsePadTune : e.tune / 10.0f,
                                (e.flags & NoteEvent::fixedLevel) != 0);
            }
            seg.events[(size_t) write++] = e;
        }
        seg.numEvents = write;

        if (repeatPad >= 0)
        {
            const int grid = repeatGrid();
            for (auto t = (int) std::ceil (t0 / grid) * grid; t < t1; t += grid)
            {
                addTrigger (framePos + (t - t0) / ticksPerFrame, repeatPad, repeatVelocity, repeatTune, repeatFixedLevel);
                if (recording)
                {
                    store->lock.unlock();
                    recordHit (repeatPad, repeatVelocity, repeatTune, repeatFixedLevel, t, true);
                    store->lock.lock();
                }
            }
        }

        if (metronome)
        {
            const int step = std::max (1, metronomeTicks);
            for (auto beat = (int) std::ceil (t0 / step) * step; beat < t1; beat += step)
            {
                const bool accent = beat % (seg.beatsPerBar * kPpqn) == 0;
                addTrigger (framePos + (beat - t0) / ticksPerFrame, accent ? -2 : -1, 127);
            }
        }

        const double consumed = t1 - t0;
        framePos += consumed / ticksPerFrame;
        remaining -= consumed;
        tickPos = t1;

        if (tickPos >= len - 1.0e-9)
        {
            tickPos = 0.0;
            if (! advanceToNextSegment())
            {
                playing = false;
                recording = false;
            }
            else
                state.loopStarts.fetch_add (1, std::memory_order_relaxed); // a new pass begins: the Run/Stop LED flashes
        }
    }

    std::sort (triggers.begin(), triggers.begin() + numTriggers,
               [] (const Trigger& a, const Trigger& b) { return a.frame < b.frame; });
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

namespace
{
/** The output stage: clean at normal levels, rounding off softly when the faders are
    pushed hard (part of the "punch" of a driven unit). */
inline float saturate (float x) noexcept
{
    constexpr float knee = 0.6f, room = 0.5f;
    const float a = std::fabs (x);
    if (a <= knee)
        return x;
    const float y = knee + room * std::tanh ((a - knee) / room);
    return x < 0.0f ? -y : y;
}
} // namespace

void Engine::renderFrame (float* channelOut, float& direct) noexcept
{
    for (int os = 0; os < kOversampling; ++os)
    {
        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            auto& v = voices[(size_t) ch];
            const auto& spec = kChannelFilters[(size_t) ch];
            auto& ladder = ladders[(size_t) ch];
            auto& open = outputStage[(size_t) ch];
            auto& dec = channelDecimators[(size_t) ch];
            float y = 0.0f;

            // Nothing playing and the filter has rung out: the channel is silent.
            if (v.active || ! (spec.kind == ChannelFilterSpec::Kind::Open ? open.isSilent() : ladder.isSilent()))
            {
                float x = 0.0f;
                if (v.active)
                {
                    auto idx = (uint32_t) v.pos; // zero-order hold: no interpolation
                    if (idx >= v.end && v.loop)
                    {
                        v.pos = v.loopStart + std::fmod (v.pos - v.end, (double) std::max<uint32_t> (1, v.end - v.loopStart));
                        idx = (uint32_t) v.pos;
                    }

                    if (idx >= v.end)
                    {
                        v.active = false;
                    }
                    else
                    {
                        x = (float) v.sample->pcm[idx] * kSampleScale * v.gain * v.env;
                        v.pos += v.increment;
                        v.env *= v.envCoef;
                        if (v.loop && v.env < 1.0e-4f)
                            v.active = false; // a looping sound ends when its decay has died away
                    }
                }

                x = spec.kind == ChannelFilterSpec::Kind::Open ? open.process (x) : ladder.process (x, spec.resonance);

                const auto& cp = channels[(size_t) ch];
                if (! cp.mute)
                {
                    const float fader = cp.volume * cp.volume; // audio-taper approximation
                    y = saturate (x * fader);
                    peak[(size_t) ch] = std::max (peak[(size_t) ch], std::abs (y));
                }
            }

            float out = 0.0f;
            if (dec.push (y, out))
                channelOut[ch] = out;
        }

        ++controlCounter;
        float d = 0.0f;

        // Browser preview: the sound as it will be stored, straight to the monitors.
        if (preview.active)
        {
            const auto idx = (uint32_t) preview.pos;
            if (idx >= preview.end)
                preview.active = false;
            else
            {
                d += (float) preview.sample->pcm[idx] * kSampleScale * preview.gain;
                preview.pos += preview.increment;
            }
        }

        if (click.env > 1.0e-4f)
        {
            d += std::sin (click.phase) * click.env * metronomeVolume * 0.5f;
            click.phase += 6.2831853f * click.freq / (float) internalRate;
            click.env *= 0.9995f;
        }

        float out = 0.0f;
        if (directDecimator.push (d, out))
            direct = out;
    }
}

void Engine::syncMixer() noexcept
{
    const auto version = mixerVersion.load (std::memory_order_acquire);
    if (version != mixerSeen)
    {
        mixerSeen = version;
        for (int i = 0; i < kNumMixerParams; ++i)
            mixerSettings[(size_t) i] = mixerBank[(size_t) i].load (std::memory_order_relaxed);
        mixer.update (mixerSettings);
    }

    const double t = syncMode == SyncMode::Click && clickTempo > 0.0 ? clickTempo : tempo;
    if (t != mixerTempo)
    {
        mixerTempo = t;
        mixer.setTempo (t);
    }
}

double Engine::analyseInput (const float* input, int numFrames) noexcept
{
    // Returns extra sequencer ticks to apply over this block (sync phase correction).
    double extraTicks = 0.0;
    float peak = 0.0f;
    const double tpf = (clickTempo > 0.0 ? clickTempo : tempo) / 60.0 * kPpqn / hostRate;
    double rate = 1.0;

    for (int f = 0; f < numFrames; ++f)
    {
        const float x = input != nullptr ? input[f] * inputGain : 0.0f;
        peak = std::max (peak, std::abs (x));
        const int64_t now = sampleCounter + f;

        // Sampler
        const int ss = state.samplerState.load (std::memory_order_relaxed);
        if (ss == (int) SamplerState::Armed && std::abs (x) >= threshold)
            state.samplerState.store ((int) SamplerState::Recording, std::memory_order_relaxed);
        if (state.samplerState.load (std::memory_order_relaxed) == (int) SamplerState::Recording)
        {
            capture[(size_t) capturePos++] = x;
            if (capturePos >= captureTarget)
                state.samplerState.store ((int) SamplerState::Done, std::memory_order_release);
        }

        if (input == nullptr)
            continue;

        // Click sync: each click is clickTicks long.
        if (syncMode == SyncMode::Click && clicks.process (x))
        {
            if (lastClick >= 0)
            {
                const double interval = (double) (now - lastClick);
                if (interval > hostRate * 0.08 && interval < hostRate * 3.0)
                {
                    clickInterval = clickInterval <= 0.0 ? interval : clickInterval * 0.7 + interval * 0.3;
                    clickTempo = std::clamp (60.0 * hostRate / clickInterval * clickTicks / kPpqn, kMinTempo, kMaxTempo);
                }
            }
            lastClick = now;

            if (! playing && startOnClick)
            {
                startTransport();
                startOnClick = false;
            }
            else if (playing)
            {
                const double at = tickPos + tpf * f;
                const double nearest = std::round (at / clickTicks) * clickTicks;
                extraTicks += std::clamp (nearest - at, -clickTicks * 0.5, clickTicks * 0.5);
            }
        }

        // SMPTE: decode timecode and chase it.
        if (syncMode == SyncMode::Smpte && ltc.process (x))
        {
            const int frames = ltc.lastTimecode().toFrames (smpteFps);
            const bool jumped = lastTimecodeFrames >= 0 && std::abs (frames - lastTimecodeFrames) > smpteFps;
            lastTimecodeFrames = frames;
            lastTimecodeSample = now;
            state.timecode.store (frames, std::memory_order_relaxed);
            const double seconds = (double) (frames - smpteStart) / smpteFps + (numFrames - f) / hostRate;

            if (playing && (jumped || seconds < smpteSeconds - 1.0))
                stopTransport(); // tape relocated: wait for the start point again

            if (! playing && seconds >= 0.0 && seconds < 2.0)
            {
                startTransport();
                smpteSeconds = seconds;
                if (playMode == PlayMode::Segment)
                    tickPos = std::fmod (seconds * tempo / 60.0 * kPpqn, (double) activeSegment().lengthTicks());
            }
            else if (playing)
            {
                rate = 1.0 + std::clamp ((seconds - smpteSeconds) * 0.5, -0.1, 0.1);
            }
        }
    }

    levelHold = std::max (peak, levelHold * 0.8f);
    state.inputLevel.store (levelHold, std::memory_order_relaxed);
    state.samplerFrames.store (capturePos, std::memory_order_relaxed);

    // Lost sync: stop.
    if (syncMode == SyncMode::Click && playing && lastClick >= 0 && clickInterval > 0.0
        && (double) (sampleCounter + numFrames - lastClick) > clickInterval * 4.0)
        stopTransport();

    const bool tcRunning = lastTimecodeSample >= 0 && (double) (sampleCounter + numFrames - lastTimecodeSample) < hostRate * 0.3;
    state.timecodeRunning.store (tcRunning, std::memory_order_relaxed);
    if (syncMode == SyncMode::Smpte && playing && ! tcRunning)
        stopTransport();

    smpteRate = rate;
    return extraTicks;
}

void Engine::process (const float* input, float* left, float* right, int numFrames) noexcept
{
    Command c;
    while (uiQueue.pop (c))
    {
        handle (c);
        ++uiProcessed;
    }
    state.uiCommandsProcessed.store (uiProcessed, std::memory_order_release);

    while (midiQueue.pop (c))
        handle (c);

    const double extraTicks = analyseInput (input, numFrames);
    syncMixer();

    double ticksPerFrame = 0.0;
    if (syncMode == SyncMode::Internal)
        ticksPerFrame = tempo / 60.0 * kPpqn / hostRate;
    else if (syncMode == SyncMode::Click)
        ticksPerFrame = numFrames > 0 ? std::max (0.0, ((clickTempo > 0.0 ? clickTempo : tempo) / 60.0 * kPpqn / hostRate * numFrames + extraTicks) / numFrames) : 0.0;
    else if (syncMode == SyncMode::Smpte)
        ticksPerFrame = tempo / 60.0 * kPpqn / hostRate * smpteRate;
    else if (numFrames > 0)
    {
        ticksPerFrame = (double) pendingClockTicks / numFrames;
        pendingClockTicks = 0;
        if (repeatPad >= 0 && ticksPerFrame <= 0.0)
            ticksPerFrame = tempo / 60.0 * kPpqn / hostRate;
    }

    schedule (ticksPerFrame, numFrames);
    if (playing && syncMode == SyncMode::Smpte)
        smpteSeconds += numFrames / hostRate * smpteRate;
    sampleCounter += numFrames;

    int next = 0;
    for (int f = 0; f < numFrames; ++f)
    {
        while (next < numTriggers && triggers[(size_t) next].frame < f + 1)
        {
            const auto& t = triggers[(size_t) next++];
            if (t.pad >= 0)
                triggerPad (t.pad, t.velocity, t.tune, t.fixedLevel);
            else
            {
                click.phase = 0.0f;
                click.freq = t.pad == -2 ? 2000.0f : 1200.0f;
                click.env = 1.0f;
            }
        }

        float chOut[kNumChannels] = {}, direct = 0.0f, l = 0.0f, r = 0.0f;
        renderFrame (chOut, direct);
        mixer.processFrame (chOut, l, r);
        left[f] = (l + direct) * masterVolume;
        right[f] = (r + direct) * masterVolume;
    }
    mixer.publish (meters);

    state.playing.store (playing, std::memory_order_relaxed);
    state.recording.store (recording, std::memory_order_relaxed);
    state.waitingForTrigger.store (waitingForTrigger, std::memory_order_relaxed);
    state.segment.store (playingSegment, std::memory_order_relaxed);
    state.song.store (song, std::memory_order_relaxed);
    state.tick.store ((int) tickPos, std::memory_order_relaxed);
    state.songStep.store (songStep, std::memory_order_relaxed);
    state.tempo.store ((float) tempo, std::memory_order_relaxed);
    state.countInBeat.store (countInLeft > 0.0 ? (int) ((countInLen - countInLeft) / kPpqn) + 1 : 0, std::memory_order_relaxed);
    state.countInBeats.store ((int) (countInLen / kPpqn), std::memory_order_relaxed);
    state.syncTempo.store ((float) clickTempo, std::memory_order_relaxed);

    for (int ch = 0; ch < kNumChannels; ++ch)
    {
        state.channelLevel[(size_t) ch].store (peak[(size_t) ch], std::memory_order_relaxed);
        peak[(size_t) ch] = 0.0f;
    }
}

} // namespace rk

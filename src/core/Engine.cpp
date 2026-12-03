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
    enum class Kind { Dynamic, Fixed, Open } kind;
    float cutoffHz;     ///< Fixed cutoff, or fully-open cutoff for Dynamic.
    float closedHz;     ///< Dynamic only: cutoff when the envelope has decayed.
    float resonance;
};

constexpr std::array<ChannelFilterSpec, kNumChannels> kChannelFilters { {
    { ChannelFilterSpec::Kind::Dynamic, 13000.0f, 600.0f, 0.25f },
    { ChannelFilterSpec::Kind::Dynamic, 13000.0f, 600.0f, 0.25f },
    { ChannelFilterSpec::Kind::Fixed,   10000.0f, 0.0f,   0.15f },
    { ChannelFilterSpec::Kind::Fixed,   10000.0f, 0.0f,   0.15f },
    { ChannelFilterSpec::Kind::Fixed,   10000.0f, 0.0f,   0.15f },
    { ChannelFilterSpec::Kind::Fixed,   10000.0f, 0.0f,   0.15f },
    { ChannelFilterSpec::Kind::Open,    20000.0f, 0.0f,   0.0f },
    { ChannelFilterSpec::Kind::Open,    20000.0f, 0.0f,   0.0f },
} };

double decaySeconds (int decay) noexcept
{
    // 0 → 20 ms … 30 → ~3.6 s; 31 means "no decay".
    return 0.02 * std::pow (2.0, decay * 7.5 / 30.0);
}
} // namespace

Engine::Engine() : store (SequenceStore::create())
{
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

    decimatorL.setup (kOversampling, 128);
    decimatorR.setup (kOversampling, 128);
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

void Engine::handle (const Command& c) noexcept
{
    using T = Command::Type;

    switch (c.type)
    {
        case T::TriggerPad:
            if (c.index >= 0 && c.index < kNumPads)
            {
                triggerPad (c.index, c.velocity);
                if (c.live && recording && playing)
                    recordHit (c.index, c.velocity);
            }
            break;

        case T::SetPadParams:
            if (c.index >= 0 && c.index < kNumPads)
                pads[(size_t) c.index] = c.pad;
            break;

        case T::SetChannel:
            if (c.index >= 0 && c.index < kNumChannels)
                channels[(size_t) c.index] = c.channel;
            break;

        case T::SetSample:
            if (c.index >= 0 && c.index < kNumPads)
            {
                auto& v = voices[(size_t) padChannel (c.index)];
                if (v.active && v.pad == c.index)
                    v.active = false;
                samples[(size_t) c.index] = c.sample;
            }
            break;

        case T::Play:
            if (syncMode == SyncMode::Internal)
                startTransport();
            break;

        case T::Stop:
            if (syncMode == SyncMode::Internal)
                stopTransport();
            break;

        case T::SetRecord:   recording = c.value != 0.0f; break;
        case T::SetTempo:    tempo = std::clamp ((double) c.value, kMinTempo, kMaxTempo); break;
        case T::SetMetronome: metronome = c.value != 0.0f; break;
        case T::SetMasterVolume: masterVolume = std::clamp (c.value, 0.0f, 2.0f); break;
        case T::SetMetronomeVolume: metronomeVolume = std::clamp (c.value, 0.0f, 1.0f); break;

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

        case T::SetPlayMode:
            playMode = c.index == (int) PlayMode::Song ? PlayMode::Song : PlayMode::Segment;
            if (playing)
                stopTransport();
            break;

        case T::SetSync:
            syncMode = c.index == (int) SyncMode::MidiClock ? SyncMode::MidiClock : SyncMode::Internal;
            pendingClockTicks = 0;
            smoothedClockInterval = 0.0;
            break;

        case T::AllSoundOff:
            for (auto& v : voices)
                v.active = false;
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

void Engine::triggerPad (int pad, int velocity) noexcept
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

    auto& v = voices[(size_t) padChannel (pad)]; // one voice per output: retrigger cuts
    v.sample = sample;
    v.pad = pad;
    v.pos = start;
    v.end = end;
    v.increment = kNativeSampleRate * std::pow (2.0, std::clamp (p.tune, kMinTune, kMaxTune) / 12.0) / internalRate;

    const float vel = std::clamp (velocity, 1, 127) / 127.0f;
    v.gain = p.level * (p.velocitySensitive ? vel : 1.0f);
    v.env = 1.0f;
    v.envCoef = p.decay >= kMaxDecay ? 1.0f
                                     : (float) std::exp (-1.0 / (decaySeconds (p.decay) * internalRate));
    v.active = true;
}

void Engine::recordHit (int pad, int velocity) noexcept
{
    auto& seg = activeSegment();
    const int len = seg.lengthTicks();
    const int grid = quantizeTicks (seg.quantize);

    const double raw = tickPos;
    int q = grid > 0 ? (int) std::lround (raw / grid) * grid : (int) std::floor (raw);
    bool ahead = q > raw;
    if (q >= len)
    {
        q -= len;
        ahead = true;
    }

    NoteEvent e;
    e.tick = q;
    e.pad = (uint8_t) pad;
    e.velocity = (uint8_t) std::clamp (velocity, 1, 127);
    e.skipOnce = ahead ? 1 : 0; // the live hit already sounded; don't double it this pass

    ScopedSpinLock sl (store->lock);
    seg.insert (e);
}

Segment& Engine::activeSegment() noexcept
{
    return store->segments[(size_t) playingSegment];
}

void Engine::startTransport() noexcept
{
    playing = true;
    tickPos = 0.0;
    songRepeat = 0;

    if (playMode == PlayMode::Song)
    {
        songStep = 0;
        const int n = store->songLength;
        if (n <= 0)
        {
            playing = false;
            return;
        }
        playingSegment = store->song[0].segment;
    }
    else
    {
        playingSegment = selectedSegment;
    }
}

void Engine::stopTransport() noexcept
{
    playing = false;
    tickPos = 0.0;
    pendingClockTicks = 0;

    ScopedSpinLock sl (store->lock);
    for (auto& seg : store->segments)
        for (int i = 0; i < seg.numEvents; ++i)
            seg.events[(size_t) i].skipOnce = 0;
}

bool Engine::advanceToNextSegment() noexcept
{
    if (playMode == PlayMode::Segment)
    {
        playingSegment = selectedSegment;
        return true;
    }

    const int n = store->songLength;
    if (n <= 0)
        return false;

    if (++songRepeat < std::max<int> (1, store->song[(size_t) songStep].repeats))
        return true;

    songRepeat = 0;
    if (++songStep >= n)
    {
        songStep = 0;
        return false; // end of song
    }

    playingSegment = store->song[(size_t) songStep].segment;
    return true;
}

void Engine::addTrigger (double frame, int pad, int velocity) noexcept
{
    if (numTriggers < (int) triggers.size())
        triggers[(size_t) numTriggers++] = { frame, pad, velocity };
}

void Engine::schedule (double ticksPerFrame, int numFrames) noexcept
{
    numTriggers = 0;
    if (! playing || ticksPerFrame <= 0.0)
        return;

    ScopedSpinLock sl (store->lock);

    double remaining = ticksPerFrame * numFrames;
    double framePos = 0.0;
    int guard = 0;

    while (remaining > 1.0e-9 && playing && ++guard < 64)
    {
        auto& seg = activeSegment();
        const double len = seg.lengthTicks();
        const double t0 = tickPos;
        const double t1 = std::min (len, t0 + remaining);

        for (int i = 0; i < seg.numEvents; ++i)
        {
            auto& e = seg.events[(size_t) i];
            const double st = std::min (seg.swungTick (e.tick), (int) len - 1);
            if (st >= t0 && st < t1)
            {
                if (e.skipOnce)
                {
                    e.skipOnce = 0;
                    continue;
                }
                addTrigger (framePos + (st - t0) / ticksPerFrame, e.pad, e.velocity);
            }
        }

        if (metronome)
        {
            for (auto beat = (int) std::ceil (t0 / kPpqn) * kPpqn; beat < t1; beat += kPpqn)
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
        }
    }

    std::sort (triggers.begin(), triggers.begin() + numTriggers,
               [] (const Trigger& a, const Trigger& b) { return a.frame < b.frame; });
}

void Engine::renderFrame (float& outL, float& outR) noexcept
{
    for (int os = 0; os < kOversampling; ++os)
    {
        float sumL = 0.0f, sumR = 0.0f;

        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            auto& v = voices[(size_t) ch];
            const auto& spec = kChannelFilters[(size_t) ch];
            auto& ladder = ladders[(size_t) ch];
            auto& open = outputStage[(size_t) ch];

            // Nothing playing and the filter has rung out: the channel is silent.
            if (! v.active && (spec.kind == ChannelFilterSpec::Kind::Open ? open.isSilent() : ladder.isSilent()))
                continue;

            float x = 0.0f;
            float env = 0.0f;

            if (v.active)
            {
                const auto idx = (uint32_t) v.pos; // zero-order hold: no interpolation
                if (idx >= v.end)
                {
                    v.active = false;
                }
                else
                {
                    env = v.env;
                    x = (float) v.sample->pcm[idx] * kSampleScale * v.gain * env;
                    v.pos += v.increment;
                    v.env *= v.envCoef;
                }
            }

            switch (spec.kind)
            {
                case ChannelFilterSpec::Kind::Dynamic:
                    // The cutoff follows the decay envelope; update it every 8 samples.
                    if ((controlCounter & 7) == 0)
                        ladder.setCutoff (spec.closedHz * std::pow (spec.cutoffHz / spec.closedHz, env));
                    x = ladder.process (x, spec.resonance);
                    break;
                case ChannelFilterSpec::Kind::Fixed:
                    x = ladder.process (x, spec.resonance);
                    break;
                case ChannelFilterSpec::Kind::Open:
                    x = open.process (x);
                    break;
            }

            const auto& cp = channels[(size_t) ch];
            if (cp.mute)
                continue;

            const float fader = cp.volume * cp.volume; // audio-taper approximation
            const float y = x * fader;
            peak[(size_t) ch] = std::max (peak[(size_t) ch], std::abs (y));

            const float angle = (cp.pan + 1.0f) * 0.25f * 3.14159265f;
            sumL += y * std::cos (angle) * 1.41421356f;
            sumR += y * std::sin (angle) * 1.41421356f;
        }

        ++controlCounter;

        if (click.env > 1.0e-4f)
        {
            const float c = std::sin (click.phase) * click.env * metronomeVolume * 0.5f;
            click.phase += 6.2831853f * click.freq / (float) internalRate;
            click.env *= 0.9995f;
            sumL += c;
            sumR += c;
        }

        float out = 0.0f;
        if (decimatorL.push (sumL * masterVolume, out))
            outL = out;
        if (decimatorR.push (sumR * masterVolume, out))
            outR = out;
    }
}

void Engine::process (float* left, float* right, int numFrames) noexcept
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

    double ticksPerFrame = 0.0;
    if (syncMode == SyncMode::Internal)
        ticksPerFrame = tempo / 60.0 * kPpqn / hostRate;
    else if (numFrames > 0)
    {
        ticksPerFrame = (double) pendingClockTicks / numFrames;
        pendingClockTicks = 0;
    }

    schedule (ticksPerFrame, numFrames);

    int next = 0;
    for (int f = 0; f < numFrames; ++f)
    {
        while (next < numTriggers && triggers[(size_t) next].frame < f + 1)
        {
            const auto& t = triggers[(size_t) next++];
            if (t.pad >= 0)
                triggerPad (t.pad, t.velocity);
            else
            {
                click.phase = 0.0f;
                click.freq = t.pad == -2 ? 2000.0f : 1200.0f;
                click.env = 1.0f;
            }
        }

        float l = 0.0f, r = 0.0f;
        renderFrame (l, r);
        left[f] = l;
        right[f] = r;
    }

    state.playing.store (playing, std::memory_order_relaxed);
    state.recording.store (recording, std::memory_order_relaxed);
    state.segment.store (playingSegment, std::memory_order_relaxed);
    state.tick.store ((int) tickPos, std::memory_order_relaxed);
    state.songStep.store (songStep, std::memory_order_relaxed);

    for (int ch = 0; ch < kNumChannels; ++ch)
    {
        state.channelLevel[(size_t) ch].store (peak[(size_t) ch], std::memory_order_relaxed);
        peak[(size_t) ch] *= 0.0f;
    }
}

} // namespace rk

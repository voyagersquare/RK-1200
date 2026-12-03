// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Constants.h"
#include "Dsp.h"
#include "Lockfree.h"
#include "Sample.h"
#include "Sequence.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace rk
{
struct PadParams
{
    float tune = 0.0f;            ///< Semitones, kMinTune … kMaxTune.
    int decay = kMaxDecay;        ///< 0 … 31, 31 = no decay.
    float level = 1.0f;           ///< 0 … 1.
    bool velocitySensitive = true;///< "Dynamic buttons": velocity scales level.
    uint32_t start = 0;           ///< Truncation start, in 12-bit frames.
    uint32_t end = 0;             ///< Truncation end (exclusive); 0 = end of sound.
};

struct ChannelParams
{
    float volume = 0.8f; ///< Fader position 0 … 1.
    float pan = 0.0f;    ///< -1 … +1 (the original mix out is mono; 0 keeps it centred).
    bool mute = false;
};

enum class PlayMode : uint8_t { Segment, Song };
enum class SyncMode : uint8_t { Internal, MidiClock };

/** Messages into the audio thread. Plain data, copied through lock-free queues. */
struct Command
{
    enum class Type : uint8_t
    {
        TriggerPad,     ///< index = pad, velocity; live hits are recorded when recording.
        SetPadParams,   ///< index = pad, pad
        SetChannel,     ///< index = channel, channel
        SetSample,      ///< index = pad, sample (nullptr clears)
        Play,
        Stop,
        SetRecord,      ///< value != 0 arms recording
        SetTempo,       ///< value = BPM
        SelectSegment,  ///< index = segment
        SetPlayMode,    ///< index = PlayMode
        SetMetronome,   ///< value != 0 enables the click
        SetSync,        ///< index = SyncMode
        SetMasterVolume,
        SetMetronomeVolume,
        AllSoundOff,
        MidiClock,      ///< value = seconds since the previous clock pulse (0 = unknown)
        MidiStart,
        MidiStop,
        MidiContinue
    };

    Type type = Type::AllSoundOff;
    int index = 0;
    int velocity = 127;
    float value = 0.0f;
    bool live = true;
    PadParams pad {};
    ChannelParams channel {};
    const SampleData* sample = nullptr;
};

/** Read-only state published by the audio thread for the UI. */
struct EngineStatus
{
    std::atomic<bool> playing { false };
    std::atomic<bool> recording { false };
    std::atomic<int> segment { 0 };
    std::atomic<int> tick { 0 };
    std::atomic<int> songStep { 0 };
    std::atomic<float> externalTempo { 0.0f };
    std::array<std::atomic<uint32_t>, kNumPads> padHits {};
    std::array<std::atomic<float>, kNumChannels> channelLevel {};
    std::atomic<uint64_t> uiCommandsProcessed { 0 };
};

/** The complete sound + sequencer engine. All public "post" functions are producer-side
    (one producer thread per queue); process() runs on the audio thread. */
class Engine
{
public:
    Engine();

    void prepare (double hostSampleRate);
    void process (float* left, float* right, int numFrames) noexcept;

    /** Called from the message thread. Returns the sequence number for SetSample handshakes. */
    bool postFromUi (const Command& c) noexcept;
    /** Called from the MIDI input thread only. */
    bool postFromMidi (const Command& c) noexcept;

    uint64_t uiCommandsPosted() const noexcept { return uiPosted; }

    SequenceStore& sequences() const noexcept { return *store; }
    const EngineStatus& status() const noexcept { return state; }

private:
    struct Voice
    {
        const SampleData* sample = nullptr;
        int pad = -1;
        double pos = 0.0, increment = 0.0;
        uint32_t end = 0;
        float gain = 0.0f, env = 1.0f, envCoef = 1.0f;
        bool active = false;
    };

    struct Trigger
    {
        double frame;
        int pad;   ///< -1 = metronome click, -2 = accented click
        int velocity;
    };

    struct Click
    {
        float phase = 0.0f, freq = 0.0f, env = 0.0f;
    };

    void handle (const Command& c) noexcept;
    void triggerPad (int pad, int velocity) noexcept;
    void recordHit (int pad, int velocity) noexcept;
    void startTransport() noexcept;
    void stopTransport() noexcept;
    Segment& activeSegment() noexcept;
    bool advanceToNextSegment() noexcept;
    void schedule (double ticksPerFrame, int numFrames) noexcept;
    void addTrigger (double frame, int pad, int velocity) noexcept;
    void renderFrame (float& outL, float& outR) noexcept;

    std::unique_ptr<SequenceStore> store;
    EngineStatus state;

    SpscQueue<Command, 1024> uiQueue, midiQueue;
    uint64_t uiPosted = 0, uiProcessed = 0;

    double hostRate = 44100.0, internalRate = 44100.0 * kOversampling;

    std::array<const SampleData*, kNumPads> samples {};
    std::array<PadParams, kNumPads> pads {};
    std::array<ChannelParams, kNumChannels> channels {};
    std::array<Voice, kNumChannels> voices {};
    std::array<LadderFilter, kNumChannels> ladders {};
    std::array<OnePole, kNumChannels> outputStage {};
    std::array<float, kNumChannels> peak {};
    Decimator decimatorL, decimatorR;
    Click click;
    uint32_t controlCounter = 0;

    // Transport
    bool playing = false, recording = false, metronome = false;
    PlayMode playMode = PlayMode::Segment;
    SyncMode syncMode = SyncMode::Internal;
    double tempo = 90.0;
    double tickPos = 0.0;
    int selectedSegment = 0;
    int songStep = 0, songRepeat = 0;
    int playingSegment = 0;
    float masterVolume = 1.0f, metronomeVolume = 0.5f;

    // MIDI clock
    int pendingClockTicks = 0;
    double smoothedClockInterval = 0.0;

    std::array<Trigger, 1024> triggers {};
    int numTriggers = 0;
};

} // namespace rk

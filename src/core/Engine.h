// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Constants.h"
#include "Dsp.h"
#include "Input.h"
#include "Lockfree.h"
#include "Mixer.h"
#include "Sample.h"
#include "Sequence.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>

namespace rk
{
struct PadParams
{
    float tune = 0.0f;            ///< Semitones, kMinTune … kMaxTune.
    int decay = kMaxDecay;        ///< 0 … 31, 31 = no decay.
    float level = 1.0f;           ///< 0 … 1.
    bool velocitySensitive = true;///< Velocity scales level.
    uint32_t start = 0;           ///< Truncation start, in 12-bit frames.
    uint32_t end = 0;             ///< Truncation end (exclusive); 0 = end of sound.
    bool loop = false;            ///< Loop from loopStart to end while the sound is held by decay.
    uint32_t loopStart = 0;
    int channel = -1;             ///< Output channel 0–7 (Channel Assign); -1 = the pad's own.
};

struct ChannelParams
{
    float volume = 0.8f; ///< Fader position 0 … 1.
    float pan = 0.0f;    ///< -1 … +1 (the original mix out is mono; 0 keeps it centred).
    bool mute = false;
};

enum class PlayMode : uint8_t { Segment, Song };
enum class SyncMode : uint8_t { Internal, MidiClock, Smpte, Click };

/** Live sampler state (EngineStatus::samplerState). */
enum class SamplerState : int { Idle, Armed, Recording, Done };

/** Use the pad's own tuning (Command::tune). */
constexpr float kUsePadTune = -1000.0f;

/** Messages into the audio thread. Plain data, copied through lock-free queues. */
struct Command
{
    enum class Type : uint8_t
    {
        TriggerPad,     ///< index = pad, velocity, tune, fixedLevel; live hits are recorded
        SetPadParams,   ///< index = pad, pad
        SetChannel,     ///< index = channel, channel
        SetSample,      ///< index = pad, sample (nullptr clears)
        Play,
        Stop,
        SetRecord,      ///< value != 0 arms recording
        SetTempo,       ///< value = BPM
        SelectSegment,  ///< index = segment
        SelectSong,     ///< index = song
        SetPlayMode,    ///< index = PlayMode
        SetMetronome,   ///< value != 0 enables the click; index = ticks per click (0 = keep)
        SetCountIn,     ///< index = bars of count-in before recording starts (0 = none)
        SetSync,        ///< index = SyncMode; value = ticks per click (Click) or frames/s (SMPTE)
        SetSmpteStart,  ///< index = start position in SMPTE frames
        SetInputGain,   ///< value = dB (the Gain knob, before the converter)
        SetThreshold,   ///< value = dB (sampling threshold, also used for click sync)
        ArmSampling,    ///< value = seconds; recording starts when the input passes the threshold
        ForceSampling,  ///< value = seconds; recording starts now
        CancelSampling,
        PreviewSample,  ///< sample = sound to audition at its native rate (nullptr stops)
        SetMasterVolume,
        SetMetronomeVolume,
        AllSoundOff,
        NoteRepeat,     ///< index = pad (-1 stops), velocity, tune, fixedLevel
        EraseHold,      ///< index = pad (-1 stops): erase its hits as the playhead passes
        SongContinue,   ///< releases a song Trigger step
        MidiClock,      ///< value = seconds since the previous clock pulse (0 = unknown)
        MidiStart,
        MidiStop,
        MidiContinue
    };

    Type type = Type::AllSoundOff;
    int index = 0;
    int velocity = 127;
    float value = 0.0f;
    float tune = kUsePadTune;
    bool fixedLevel = false;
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
    std::atomic<bool> waitingForTrigger { false };
    std::atomic<int> segment { 0 };
    std::atomic<int> song { 0 };
    std::atomic<int> songStep { 0 };
    std::atomic<int> tick { 0 };
    std::atomic<float> tempo { 90.0f };
    std::atomic<float> externalTempo { 0.0f };
    std::atomic<int> mixChanges { 0 };   ///< increments when a song step applies a mix
    std::atomic<int> currentMix { -1 };
    std::atomic<int> loopStarts { 0 };   ///< counts each start of a segment pass (play, loop, next segment)
    std::atomic<int> countInBeat { 0 };   ///< 1… while counting in before recording, else 0
    std::atomic<int> countInBeats { 0 };  ///< length of the count-in in beats
    std::array<std::atomic<uint32_t>, kNumPads> padHits {};
    std::array<std::atomic<float>, kNumChannels> channelLevel {};
    std::atomic<uint64_t> uiCommandsProcessed { 0 };

    // Input
    std::atomic<float> inputLevel { 0.0f };     ///< peak, after the Gain knob (linear)
    std::atomic<int> samplerState { 0 };        ///< SamplerState
    std::atomic<int> samplerFrames { 0 };       ///< recorded so far
    std::atomic<int> samplerTarget { 0 };
    std::atomic<int> timecode { -1 };           ///< last SMPTE position in frames, -1 = none
    std::atomic<bool> timecodeRunning { false };
    std::atomic<float> syncTempo { 0.0f };      ///< tempo derived from clicks
    std::atomic<int> syncMode { 0 };
};

/** The complete sound + sequencer engine. All public "post" functions are producer-side
    (one producer thread per queue); process() runs on the audio thread. */
class Engine
{
public:
    Engine();

    void prepare (double hostSampleRate);
    void process (float* left, float* right, int numFrames) noexcept { process (nullptr, left, right, numFrames); }
    /** `input` is the mono input signal (or nullptr). */
    void process (const float* input, float* left, float* right, int numFrames) noexcept;

    double sampleRate() const noexcept { return hostRate; }

    /** Message thread, once status().samplerState is Done: copies the recording (at
        sampleRate()) and returns the sampler to Idle. */
    bool takeCapture (std::vector<float>& out);

    /** Called from the message thread. */
    bool postFromUi (const Command& c) noexcept;
    /** Called from the MIDI input thread only. */
    bool postFromMidi (const Command& c) noexcept;

    uint64_t uiCommandsPosted() const noexcept { return uiPosted; }

    SequenceStore& sequences() const noexcept { return *store; }
    const EngineStatus& status() const noexcept { return state; }

    /** The console after the individual outputs. Any thread; picked up at the next block. */
    void setMixerParam (int id, float value) noexcept
    {
        if (id < 0 || id >= kNumMixerParams)
            return;
        mixerBank[(size_t) id].store (value, std::memory_order_relaxed);
        mixerVersion.fetch_add (1, std::memory_order_release);
    }
    float mixerParam (int id) const noexcept
    {
        return id >= 0 && id < kNumMixerParams ? mixerBank[(size_t) id].load (std::memory_order_relaxed) : 0.0f;
    }
    const MixerMeters& mixerMeters() const noexcept { return meters; }

    /** Offline rendering: an "End + loop" song step ends the song instead of looping. */
    void setStopAtSongLoop (bool shouldStop) noexcept { stopAtSongLoop = shouldStop; }

    /** Output channel a pad sounds on, honouring Channel Assign. */
    static int channelFor (int pad, const PadParams& p) noexcept
    {
        return p.channel >= 0 && p.channel < kNumChannels ? p.channel : padChannel (pad);
    }

private:
    struct Voice
    {
        const SampleData* sample = nullptr;
        int pad = -1;
        double pos = 0.0, increment = 0.0;
        uint32_t end = 0, loopStart = 0;
        bool loop = false;
        float gain = 0.0f, env = 1.0f, envCoef = 1.0f;
        bool active = false;
    };

    struct Trigger
    {
        double frame;
        int pad;   ///< -1 = metronome click, -2 = accented click
        int velocity;
        float tune;
        bool fixedLevel;
    };

    struct Click
    {
        float phase = 0.0f, freq = 0.0f, env = 0.0f;
    };

    enum class StepResult { Play, Wait, End };

    void handle (const Command& c) noexcept;
    void triggerPad (int pad, int velocity, float tune, bool fixedLevel) noexcept;
    void recordHit (int pad, int velocity, float tune, bool fixedLevel, double atTick, bool alreadyScanned) noexcept;
    void startTransport() noexcept;
    void stopTransport() noexcept;
    Segment& activeSegment() noexcept;
    StepResult enterSongStep() noexcept;
    bool advanceToNextSegment() noexcept;
    void applyMix (int mix) noexcept;
    void schedule (double ticksPerFrame, int numFrames) noexcept;
    void addTrigger (double frame, int pad, int velocity, float tune = kUsePadTune, bool fixedLevel = false) noexcept;
    void renderFrame (float* channelOut, float& direct) noexcept;
    void syncMixer() noexcept;
    int repeatGrid() noexcept;
    double analyseInput (const float* input, int numFrames) noexcept;

    std::unique_ptr<SequenceStore> store;
    EngineStatus state;

    SpscQueue<Command, 1024> uiQueue, midiQueue;
    uint64_t uiPosted = 0, uiProcessed = 0;

    double hostRate = 44100.0, internalRate = 44100.0 * kOversampling;

    std::array<const SampleData*, kNumPads> samples {};
    std::array<PadParams, kNumPads> pads {};
    std::array<ChannelParams, kNumChannels> channels {};
    std::array<Voice, kNumChannels> voices {};
    Voice preview {};
    std::array<LadderFilter, kNumChannels> ladders {};
    std::array<OnePole, kNumChannels> outputStage {};
    std::array<float, kNumChannels> peak {};
    std::array<Decimator, kNumChannels> channelDecimators {};
    Decimator directDecimator;   ///< metronome and browser preview, which bypass the console
    Click click;

    // Console
    Mixer mixer;
    MixerMeters meters;
    MixerSettings mixerSettings {};
    std::array<std::atomic<float>, kNumMixerParams> mixerBank {};
    std::atomic<uint32_t> mixerVersion { 0 };
    uint32_t mixerSeen = ~0u;
    double mixerTempo = 0.0;

    // Transport
    bool playing = false, recording = false, metronome = false, waitingForTrigger = false;
    bool stopAtSongLoop = false;
    int metronomeTicks = kPpqn;
    int countInBars = 1;
    double countInLen = 0.0, countInLeft = 0.0; ///< ticks; counting in while countInLeft > 0
    PlayMode playMode = PlayMode::Segment;
    SyncMode syncMode = SyncMode::Internal;
    double tempo = 90.0;
    double tickPos = 0.0;
    int selectedSegment = 0, playingSegment = 0;
    float masterVolume = 1.0f, metronomeVolume = 0.5f;

    // Song state machine
    struct RepeatFrame { int start; int remaining; int depth; };
    struct CallFrame { int song; int step; };
    int selectedSong = 0, song = 0, songStep = 0;
    std::array<RepeatFrame, 16> repeats {};
    int numRepeats = 0;
    std::array<CallFrame, kMaxSubsongDepth> calls {};
    int callDepth = 0;

    // Performance helpers
    int repeatPad = -1, repeatVelocity = 127;
    float repeatTune = kUsePadTune;
    bool repeatFixedLevel = false;
    double repeatClock = 0.0;
    int erasePad = -1;

    // MIDI clock
    int pendingClockTicks = 0;
    double smoothedClockInterval = 0.0;

    // Input: sampler
    std::vector<float> capture;
    int capturePos = 0, captureTarget = 0;
    float inputGain = 1.0f, threshold = 0.05f, levelHold = 0.0f;

    // Input: sync
    int64_t sampleCounter = 0;
    ClickDetector clicks;
    int clickTicks = kPpqn;
    int64_t lastClick = -1;
    double clickInterval = 0.0, clickTempo = 0.0;
    bool startOnClick = false;
    LtcDecoder ltc;
    int smpteFps = 25, smpteStart = 0;
    int64_t lastTimecodeSample = -1;
    int lastTimecodeFrames = -1;
    double smpteSeconds = 0.0;   ///< sequencer time run since the SMPTE start point
    double smpteRate = 1.0;      ///< speed correction while chasing timecode

    std::array<Trigger, 1024> triggers {};
    int numTriggers = 0;
    uint32_t controlCounter = 0;
};

} // namespace rk

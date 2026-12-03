// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "LoopbackCapture.h"
#include "core/Engine.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <functional>

namespace rk
{
/** Owns the audio device and the engine. Runs the engine from the audio callback and
    turns incoming MIDI into engine commands. */
class AudioHost : private juce::AudioIODeviceCallback,
                  private juce::MidiInputCallback
{
public:
    AudioHost();
    ~AudioHost() override;

    /** Opens the audio device (restoring saved settings if given) and enables every MIDI input. */
    void start (const juce::XmlElement* savedDeviceState);

    juce::AudioDeviceManager& deviceManager() noexcept { return devices; }
    Engine& engine() noexcept { return core; }

    /** Lowest MIDI note mapped to pad A1; pads follow chromatically (A1…D8 = 32 notes). */
    std::atomic<int> midiBaseNote { 36 };
    /** 0 = omni, otherwise 1–16. */
    std::atomic<int> midiChannel { 0 };

    /** Called on the message thread whenever the audio device (re)starts, so the owner can
        resend its full state to the engine. */
    std::function<void()> onDeviceStarted;

    /** Where sampling and sync audio come from. */
    enum class InputSource { AudioInterface = 0, Computer = 1 };

    /** Message thread. Returns false (with an explanation) if the source is unavailable. */
    bool setInputSource (InputSource source, std::string& error);
    InputSource inputSource() const noexcept { return (InputSource) source.load(); }

private:
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples,
                                           const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

    void handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& message) override;

    juce::AudioDeviceManager devices;
    Engine core;

    std::atomic<int> source { 0 };
    std::atomic<bool> loopbackActive { false };
    FifoResampler loopbackFifo;
    LoopbackCapture loopback { loopbackFifo, loopbackActive };
    double deviceRate = 48000.0;
    juce::HeapBlock<float> scratchL, scratchR, scratchIn;
    int scratchSize = 0;
    double lastClockTime = 0.0; // MIDI thread only

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioHost)
};

} // namespace rk

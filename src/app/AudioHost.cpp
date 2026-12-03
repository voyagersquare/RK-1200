// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "AudioHost.h"

namespace rk
{
AudioHost::AudioHost() = default;

AudioHost::~AudioHost()
{
    loopback.stop();
    devices.removeMidiInputDeviceCallback ({}, this);
    devices.removeAudioCallback (this);
    devices.closeAudioDevice();
}

void AudioHost::start (const juce::XmlElement* savedDeviceState)
{
    // Up to two inputs (mixed to mono for sampling and sync) and a stereo output.
    const auto error = devices.initialise (2, 2, savedDeviceState, true);
    if (error.isNotEmpty())
        juce::Logger::writeToLog ("Audio device error: " + error);

    if (savedDeviceState == nullptr)
        for (const auto& input : juce::MidiInput::getAvailableDevices())
            devices.setMidiInputDeviceEnabled (input.identifier, true);

    devices.addMidiInputDeviceCallback ({}, this);
    devices.addAudioCallback (this);
}

void AudioHost::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    const int block = juce::jmax (device->getCurrentBufferSizeSamples(), 4096);
    scratchL.allocate ((size_t) block, true);
    scratchR.allocate ((size_t) block, true);
    scratchIn.allocate ((size_t) block, true);
    scratchSize = block;
    core.prepare (device->getCurrentSampleRate());
    deviceRate = device->getCurrentSampleRate();

    juce::MessageManager::callAsync ([this] {
        // The computer-audio bridge converts to the device rate: restart it at the new rate.
        if (inputSource() == InputSource::Computer)
        {
            std::string ignored;
            setInputSource (InputSource::Computer, ignored);
        }
        if (onDeviceStarted)
            onDeviceStarted();
    });
}

bool AudioHost::setInputSource (InputSource s, std::string& error)
{
    if (s == InputSource::Computer)
    {
        source.store ((int) InputSource::AudioInterface);
        if (! LoopbackCapture::isSupported() || ! loopback.start (deviceRate))
        {
            error = loopback.lastError();
            return false;
        }
        source.store ((int) InputSource::Computer);
        return true;
    }

    source.store ((int) InputSource::AudioInterface);
    loopback.stop();
    return true;
}

void AudioHost::audioDeviceStopped() {}

void AudioHost::audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                                  float* const* outputChannelData, int numOutputChannels, int numSamples,
                                                  const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;

    int activeInputs = 0;
    for (int ch = 0; ch < numInputChannels; ++ch)
        activeInputs += inputChannelData[ch] != nullptr ? 1 : 0;

    for (int done = 0; done < numSamples;)
    {
        const int n = juce::jmin (numSamples - done, scratchSize);

        const float* input = nullptr;
        if (source.load (std::memory_order_relaxed) == (int) InputSource::Computer)
        {
            // What the computer is playing, captured by WASAPI loopback on another thread.
            if (loopbackActive.load (std::memory_order_acquire))
            {
                loopbackFifo.pull (scratchIn.get(), n);
                input = scratchIn.get();
            }
        }
        else if (activeInputs > 0)
        {
            auto* in = scratchIn.get();
            std::fill (in, in + n, 0.0f);
            const float scale = 1.0f / (float) activeInputs;
            for (int ch = 0; ch < numInputChannels; ++ch)
                if (const auto* src = inputChannelData[ch])
                    for (int i = 0; i < n; ++i)
                        in[i] += src[done + i] * scale;
            input = in;
        }

        core.process (input, scratchL.get(), scratchR.get(), n);

        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (auto* out = outputChannelData[ch])
                std::memcpy (out + done, (ch % 2 == 0 ? scratchL : scratchR).get(), sizeof (float) * (size_t) n);

        done += n;
    }
}

void AudioHost::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    Command c;
    const int channel = midiChannel.load();

    if (m.isNoteOn())
    {
        if (channel != 0 && m.getChannel() != channel)
            return;
        const int pad = m.getNoteNumber() - midiBaseNote.load();
        if (pad < 0 || pad >= kNumPads)
            return;
        c.type = Command::Type::TriggerPad;
        c.index = pad;
        c.velocity = m.getVelocity();
        c.live = true;
    }
    else if (m.isMidiClock())
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        c.type = Command::Type::MidiClock;
        c.value = lastClockTime > 0.0 ? (float) (now - lastClockTime) : 0.0f;
        lastClockTime = now;
    }
    else if (m.isMidiStart())    c.type = Command::Type::MidiStart;
    else if (m.isMidiStop())     c.type = Command::Type::MidiStop;
    else if (m.isMidiContinue()) c.type = Command::Type::MidiContinue;
    else
        return;

    core.postFromMidi (c);
}

} // namespace rk

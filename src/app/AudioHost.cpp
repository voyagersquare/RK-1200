// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "AudioHost.h"

namespace rk
{
AudioHost::AudioHost() = default;

AudioHost::~AudioHost()
{
    devices.removeMidiInputDeviceCallback ({}, this);
    devices.removeAudioCallback (this);
    devices.closeAudioDevice();
}

void AudioHost::start (const juce::XmlElement* savedDeviceState)
{
    const auto error = devices.initialise (0, 2, savedDeviceState, true);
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
    scratchSize = block;
    core.prepare (device->getCurrentSampleRate());

    juce::MessageManager::callAsync ([this] {
        if (onDeviceStarted)
            onDeviceStarted();
    });
}

void AudioHost::audioDeviceStopped() {}

void AudioHost::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* outputChannelData,
                                                  int numOutputChannels, int numSamples,
                                                  const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;

    for (int done = 0; done < numSamples;)
    {
        const int n = juce::jmin (numSamples - done, scratchSize);
        core.process (scratchL.get(), scratchR.get(), n);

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

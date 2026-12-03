// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "core/Engine.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>

namespace rk
{
struct PadState
{
    PadParams params;
    SamplePtr sample;
};

/** Everything that is saved with a project, apart from the sequence data which lives in
    the engine's SequenceStore. Owned and edited on the message thread. */
struct ProjectState
{
    std::array<PadState, kNumPads> pads {};
    std::array<ChannelParams, kNumChannels> channels {};
    double tempo = 90.0;
    float masterVolume = 0.8f;
    float metronomeVolume = 0.5f;
    bool metronome = false;

    double totalSampleSeconds() const
    {
        double total = 0.0;
        for (const auto& p : pads)
            if (p.sample != nullptr)
                total += p.sample->seconds();
        return total;
    }
};

namespace ProjectIO
{
constexpr const char* kFileExtension = ".rk12";

juce::Result save (const juce::File& file, const ProjectState& state, const SequenceStore& store);
juce::Result load (const juce::File& file, ProjectState& state, SequenceStore& store);

/** Reads any format JUCE understands (WAV, AIFF, FLAC, Ogg…) and samples it to 12 bits. */
SamplePtr importAudioFile (const juce::File& file, const SamplingOptions& options, juce::String& error);

/** Writes a sound back out as a 16-bit WAV at the native rate. */
juce::Result exportSample (const SampleData& sample, const juce::File& file);
} // namespace ProjectIO

} // namespace rk

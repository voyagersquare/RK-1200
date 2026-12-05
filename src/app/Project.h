// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "core/Firmware.h"
#include "core/ProjectState.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>

namespace rk
{
namespace ProjectIO
{
constexpr const char* kFileExtension = ".rk12";       ///< project: sounds and sequences
constexpr const char* kSoundsExtension = ".rk12snd";  ///< Disk 2: sounds only
constexpr const char* kSequencesExtension = ".rk12seq"; ///< Disk 1: sequences only
constexpr const char* kAllPatterns = "*.rk12;*.rk12snd;*.rk12seq";

enum Parts { Sounds = 1, Sequences = 2, All = 3 };

juce::Result save (const juce::File& file, const ProjectState& state, const SequenceStore& store, int parts = All);
/** Reads any RK-1200 file; out.hasSounds / out.hasSequences say what it contained. */
juce::Result load (const juce::File& file, LoadedFile& out);

/** Reads any format JUCE understands (WAV, AIFF, FLAC, Ogg…) and samples it to 12 bits. */
SamplePtr importAudioFile (const juce::File& file, const SamplingOptions& options, juce::String& error);
/** Length of an audio file in seconds (0 if unreadable), without decoding it. */
double audioFileSeconds (const juce::File& file);

/** Writes a sound back out as a 16-bit WAV at the native rate. */
juce::Result exportSample (const SampleData& sample, const juce::File& file);
} // namespace ProjectIO

} // namespace rk

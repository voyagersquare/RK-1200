// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Constants.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rk
{
/** An immutable sound stored the way the hardware stores it:
    signed 12-bit values at kNativeSampleRate, mono. */
struct SampleData
{
    std::string name;
    std::vector<int16_t> pcm; ///< Values in [kSampleMin, kSampleMax].

    size_t size() const noexcept { return pcm.size(); }
    double seconds() const noexcept { return (double) pcm.size() / kNativeSampleRate; }
};

using SamplePtr = std::shared_ptr<const SampleData>;

/** How an arbitrary-rate source recording is "sampled" into 12-bit memory. */
struct SamplingOptions
{
    /** When true, a steep low-pass removes content above the 13.02 kHz Nyquist limit
        before resampling (clean). When false the source is point-sampled, so any high
        frequency content folds back as aliasing, as with the input filter bypassed. */
    bool inputFilter = true;

    /** Gain applied before the converter, in dB. Clipping at full scale is hard. */
    float inputGainDb = 0.0f;

    /** Scale the recording so its peak hits full scale before quantising. */
    bool normalise = false;

    /** Longest sound kept, in seconds (<= 0 means unlimited). */
    double maxSeconds = kMaxSampleSeconds;

    /** Playback speed of the source while it is sampled, like a record played faster or
        slower: 2 = twice as fast (an octave up, half as long). The classic trick is to sample
        sped up to fit more into memory and tune the pad back down, which adds the grit. */
    double speed = 1.0;
};

/** Converts a mono float recording (nominal range ±1) at sourceRate into 12-bit data. */
SamplePtr sampleFromAudio (const float* mono, size_t numFrames, double sourceRate,
                           const SamplingOptions& options, std::string name);

/** Quantises one float value (±1 full scale) to the 12-bit range, truncating like a
    converter without dither. */
int16_t quantise12 (float value) noexcept;

/** Band-limited (windowed-sinc) resampler. cutoff is relative to the lower of the two
    Nyquist frequencies (1.0 = right at Nyquist). */
std::vector<float> resampleSinc (const float* input, size_t numFrames, double sourceRate,
                                 double targetRate, double cutoff = 0.94);

/** Point-sampling resampler (linear interpolation of the source, no anti-alias filter). */
std::vector<float> resamplePoint (const float* input, size_t numFrames, double sourceRate,
                                  double targetRate);

} // namespace rk

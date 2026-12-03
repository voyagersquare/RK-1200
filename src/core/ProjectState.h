// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Engine.h"

#include <array>
#include <set>

namespace rk
{
struct PadState
{
    PadParams params;
    SamplePtr sample;
};

/** Everything saved with a project apart from the sequence data, which lives in the
    engine's SequenceStore. Owned and edited on the message thread. */
struct ProjectState
{
    std::array<PadState, kNumPads> pads {};
    std::array<ChannelParams, kNumChannels> channels {};
    double tempo = 90.0;
    float masterVolume = 0.8f;
    float metronomeVolume = 0.5f;
    bool metronome = false;
    int metronomeTicks = kPpqn;   ///< click spacing
    bool dynamicButtons = false;  ///< Set-up 14
    bool inputFilter = true;      ///< anti-alias filter when sampling
    float inputGainDb = 0.0f;     ///< Gain knob
    float sampleSeconds = (float) kMaxSampleSeconds; ///< Sample 5: Sample Length

    /** Memory in use, counting a sound shared by several pads once. */
    double totalSampleSeconds() const
    {
        std::set<const SampleData*> seen;
        double total = 0.0;
        for (const auto& p : pads)
            if (p.sample != nullptr && seen.insert (p.sample.get()).second)
                total += p.sample->seconds();
        return total;
    }
};

} // namespace rk

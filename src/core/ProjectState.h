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
    bool metronome = true;        ///< on at 1/4 in a new project
    int metronomeTicks = kPpqn;   ///< click spacing
    int countInBars = 1;          ///< Set-up 23/9: count-in before recording (0 = off)
    bool dynamicButtons = false;  ///< Set-up 14
    bool inputFilter = true;      ///< anti-alias filter when sampling
    float inputGainDb = 0.0f;     ///< Gain knob
    float sampleSeconds = (float) kMaxSampleSeconds; ///< Sample 5: Sample Length
    float thresholdDb = -30.0f;   ///< Sample 4: Threshold Set (also the click-sync threshold)
    int smpteFps = 25;            ///< Sync 3
    int smpteStart = 90000;       ///< Sync 3: start point in frames (01:00:00:00 at 25 fps)
    int clickTicks = kPpqn;       ///< Sync 4: sequencer ticks per incoming click
    MixerSettings mixer = defaultMixerSettings(); ///< the outboard console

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

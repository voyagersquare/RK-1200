// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "ProjectState.h"

#include <functional>

namespace rk
{
/** What to bounce to an audio file. */
struct RenderRequest
{
    bool song = false;          ///< true: a song; false: a segment
    int index = 0;              ///< song or segment number
    int loops = 1;              ///< segment only: how many times it plays
    double sampleRate = 44100.0;
    double tailSeconds = 3.0;   ///< let decays ring out (stops early on silence)
    double maxSeconds = 20.0 * 60.0;
};

struct RenderResult
{
    bool ok = false;
    bool cancelled = false;
    int64_t frames = 0;
    std::string error;
};

/** Plays the project through a private engine, faster than real time, exactly as it sounds
    live (sounds, filters, swing, mix) without the metronome. Every block is handed to `sink`
    (left, right, numFrames); returning false from `progress` cancels. Any thread. */
RenderResult renderOffline (const ProjectState& project, const SequenceStore& sequences, const RenderRequest& request,
                            const std::function<void (const float*, const float*, int)>& sink,
                            const std::function<bool (double seconds)>& progress = {});

} // namespace rk

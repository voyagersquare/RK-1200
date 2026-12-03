// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Controller.h"

namespace rk
{
/** File > Export Song / Segment as Audio: asks what to render and in which format
    (WAV 16/24-bit, FLAC, Ogg Vorbis, MP3), then renders offline with a progress window. */
void showAudioExport (Controller& controller);

/** Handles `--render <project> <output> [--song N | --segment N] [--loops L] [--rate R]`.
    Returns -1 if the arguments contain no --render, otherwise a process exit code. */
int renderFromCommandLine (const juce::StringArray& args);

} // namespace rk

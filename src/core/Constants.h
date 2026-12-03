// RK-1200 — behavioural emulation of a classic 12-bit sampling drum machine.
// Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <cstdint>

namespace rk
{
// ---------------------------------------------------------------------------
// Hardware characteristics being modelled
// ---------------------------------------------------------------------------

/** Fixed sample clock of the original converter. Every sound is stored at this rate. */
constexpr double kNativeSampleRate = 26040.0;

/** Converter resolution. Stored values are signed 12-bit integers in [-2048, 2047]. */
constexpr int kBitDepth = 12;
constexpr int kSampleMin = -2048;
constexpr int kSampleMax = 2047;
constexpr float kSampleScale = 1.0f / 2048.0f;

/** Eight physical output channels, one monophonic voice each. */
constexpr int kNumChannels = 8;

/** Four banks (A–D) of eight pads. Pad N of every bank plays on output channel N. */
constexpr int kNumBanks = 4;
constexpr int kPadsPerBank = 8;
constexpr int kNumPads = kNumBanks * kPadsPerBank;

/** Memory limits of the original unit (used when "authentic limits" is enabled). */
constexpr double kMaxSampleSeconds = 2.5;
constexpr double kTotalMemorySeconds = 10.0;

/** Pitch is changed by varying the playback clock, in semitones. */
constexpr float kMinTune = -8.0f;
constexpr float kMaxTune = 7.0f;

/** Decay runs 0 (very short) … 31 (no decay, the sample plays out). */
constexpr int kMaxDecay = 31;

// ---------------------------------------------------------------------------
// Sequencer
// ---------------------------------------------------------------------------

constexpr int kPpqn = 96;                 ///< Ticks per quarter note.
constexpr int kNumSegments = 100;         ///< Patterns ("segments") 00–99.
constexpr int kNumSongs = 100;            ///< Songs 00–99.
constexpr int kMaxEventsPerSegment = 2048;
constexpr int kMaxSongSteps = 256;
constexpr int kNumMixes = 8;              ///< Stored fader mixes (Define / Select Mix).
constexpr int kMaxSubsongDepth = 4;
constexpr int kMaxBars = 99;
constexpr double kMinTempo = 30.0;
constexpr double kMaxTempo = 250.0;
constexpr int kMidiClockTicks = kPpqn / 24; ///< Sequencer ticks per MIDI clock pulse.

// ---------------------------------------------------------------------------
// Engine
// ---------------------------------------------------------------------------

/** The voice/filter section runs at this multiple of the host rate, then is decimated. */
constexpr int kOversampling = 4;

inline int padBank (int pad) noexcept { return pad / kPadsPerBank; }
inline int padChannel (int pad) noexcept { return pad % kPadsPerBank; }

} // namespace rk

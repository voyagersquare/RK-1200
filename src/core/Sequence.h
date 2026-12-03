// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Constants.h"
#include "Lockfree.h"

#include <array>
#include <cstdint>
#include <memory>

namespace rk
{
enum class Quantize : uint8_t
{
    Off,
    Eighth,
    EighthTriplet,
    Sixteenth,
    SixteenthTriplet,
    ThirtySecond,
    ThirtySecondTriplet
};

/** Grid size in ticks for a quantize setting (0 = off). */
int quantizeTicks (Quantize q) noexcept;
const char* quantizeName (Quantize q) noexcept;

/** Swing settings offered by the original, in percent. */
constexpr std::array<int, 6> kSwingValues { 50, 54, 58, 63, 67, 71 };

struct NoteEvent
{
    int32_t tick = 0;
    uint8_t pad = 0;
    uint8_t velocity = 127;
    uint8_t skipOnce = 0; ///< Set when a quantised live hit lands just ahead of the playhead.
};

/** A pattern. Storage is fixed-size so the audio thread can record without allocating. */
struct Segment
{
    int bars = 2;
    int beatsPerBar = 4;
    int swing = 50;
    Quantize quantize = Quantize::Sixteenth;

    std::array<NoteEvent, kMaxEventsPerSegment> events {};
    int numEvents = 0;

    int lengthTicks() const noexcept { return bars * beatsPerBar * kPpqn; }
    bool isEmpty() const noexcept { return numEvents == 0; }

    /** Inserts keeping events sorted by tick. Replaces an existing hit of the same pad on
        the same tick. Returns false when the segment is full. */
    bool insert (const NoteEvent& e) noexcept;
    bool remove (int tick, int pad) noexcept;
    bool contains (int tick, int pad) const noexcept;
    void removeAt (int index) noexcept;
    void clearPad (int pad) noexcept;
    void clear() noexcept { numEvents = 0; }

    /** Drops events beyond the current length (after the length is shortened). */
    void trimToLength() noexcept;

    /** Playback position of an event after swing is applied. */
    int swungTick (int tick) const noexcept;
};

struct SongStep
{
    uint8_t segment = 0; ///< 0-based segment index.
    uint8_t repeats = 1;
};

/** All sequence data. The audio thread and the UI share it under `lock`. */
struct SequenceStore
{
    std::array<Segment, kNumSegments> segments {};
    std::array<SongStep, kMaxSongSteps> song {};
    int songLength = 0;

    mutable SpinLock lock;

    static std::unique_ptr<SequenceStore> create() { return std::make_unique<SequenceStore>(); }
};

} // namespace rk

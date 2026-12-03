// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Constants.h"
#include "Lockfree.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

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

constexpr int kNumQuantize = (int) Quantize::ThirtySecondTriplet + 1;

/** Grid size in ticks for a quantize setting (0 = off). */
int quantizeTicks (Quantize q) noexcept;
const char* quantizeName (Quantize q) noexcept;

/** Swing settings offered by the original, in percent. */
constexpr std::array<int, 6> kSwingValues { 50, 54, 58, 63, 67, 71 };

/** Sentinel for NoteEvent::tune / trigger tune: "use the pad's own tuning". */
constexpr int8_t kPadTune = -128;

struct NoteEvent
{
    enum Flags : uint8_t
    {
        skipOnce = 1,   ///< A quantised live hit landed just ahead of the playhead: skip it once.
        fixedLevel = 2, ///< Velocity sets the level even if the pad is not dynamic (multi level).
    };

    int32_t tick = 0;
    uint8_t pad = 0;
    uint8_t velocity = 127;
    uint8_t flags = 0;
    int8_t tune = kPadTune; ///< Tenths of a semitone (multi pitch), or kPadTune.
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

    /** Restores every setting to its default and removes all events. */
    void reset() noexcept;
};

/** One step of a song: a segment to play, or a song command. */
struct SongStep
{
    enum class Type : uint8_t
    {
        Segment,     ///< value = segment
        RepeatStart, ///< value = times the enclosed steps play (2–99)
        RepeatEnd,
        Subsong,     ///< value = song to play, then come back
        End,         ///< value 0 = stop, 1 = loop back to the first step
        Trigger,     ///< wait for Tap/Repeat (or a MIDI start) before continuing
        TempoChange, ///< value2 = tempo × 10
        MixChange    ///< value = mix 0–7
    };

    Type type = Type::Segment;
    uint8_t value = 0;
    uint16_t value2 = 0;

    static SongStep segment (int s) { return { Type::Segment, (uint8_t) s, 0 }; }
};

/** Short LCD text for a song step, e.g. "SEG 12", "REPEAT X4", "TEMPO 120.0". */
std::string describe (const SongStep& step);

struct Song
{
    std::array<SongStep, kMaxSongSteps> steps {};
    int length = 0;
    int firstStep = 0; ///< Set-up 21: where playback starts.

    bool insert (int at, const SongStep& s) noexcept;
    void remove (int at) noexcept;
    void clear() noexcept { length = 0; firstStep = 0; }
    bool isEmpty() const noexcept { return length == 0; }
};

/** A stored fader mix (Define Mix / Select Mix / song Mix Change). */
struct Mix
{
    std::array<float, kNumChannels> volume {};
    bool defined = false;
};

/** All sequence data. The audio thread and the UI share it under `lock`. */
struct SequenceStore
{
    std::array<Segment, kNumSegments> segments {};
    std::array<Song, kNumSongs> songs {};
    std::array<Mix, kNumMixes> mixes {};

    mutable SpinLock lock;

    static std::unique_ptr<SequenceStore> create() { return std::make_unique<SequenceStore>(); }

    /** Copies everything except the lock. */
    void copyFrom (const SequenceStore& other)
    {
        segments = other.segments;
        songs = other.songs;
        mixes = other.mixes;
    }
};

} // namespace rk

// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Sequence.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rk
{
int quantizeTicks (Quantize q) noexcept
{
    switch (q)
    {
        case Quantize::Eighth:              return kPpqn / 2;
        case Quantize::EighthTriplet:       return kPpqn / 3;
        case Quantize::Sixteenth:           return kPpqn / 4;
        case Quantize::SixteenthTriplet:    return kPpqn / 6;
        case Quantize::ThirtySecond:        return kPpqn / 8;
        case Quantize::ThirtySecondTriplet: return kPpqn / 12;
        case Quantize::Off:                 break;
    }
    return 0;
}

const char* quantizeName (Quantize q) noexcept
{
    switch (q)
    {
        case Quantize::Eighth:              return "1/8";
        case Quantize::EighthTriplet:       return "1/8T";
        case Quantize::Sixteenth:           return "1/16";
        case Quantize::SixteenthTriplet:    return "1/16T";
        case Quantize::ThirtySecond:        return "1/32";
        case Quantize::ThirtySecondTriplet: return "1/32T";
        case Quantize::Off:                 break;
    }
    return "OFF";
}

bool Segment::insert (const NoteEvent& e) noexcept
{
    int i = 0;
    while (i < numEvents && events[(size_t) i].tick < e.tick)
        ++i;

    for (int j = i; j < numEvents && events[(size_t) j].tick == e.tick; ++j)
    {
        if (events[(size_t) j].pad == e.pad)
        {
            events[(size_t) j] = e;
            return true;
        }
    }

    if (numEvents >= kMaxEventsPerSegment)
        return false;

    for (int j = numEvents; j > i; --j)
        events[(size_t) j] = events[(size_t) j - 1];

    events[(size_t) i] = e;
    ++numEvents;
    return true;
}

bool Segment::remove (int tick, int pad) noexcept
{
    for (int i = 0; i < numEvents; ++i)
    {
        if (events[(size_t) i].tick == tick && events[(size_t) i].pad == pad)
        {
            removeAt (i);
            return true;
        }
    }
    return false;
}

bool Segment::contains (int tick, int pad) const noexcept
{
    for (int i = 0; i < numEvents; ++i)
        if (events[(size_t) i].tick == tick && events[(size_t) i].pad == pad)
            return true;
    return false;
}

void Segment::removeAt (int index) noexcept
{
    if (index < 0 || index >= numEvents)
        return;
    for (int j = index; j < numEvents - 1; ++j)
        events[(size_t) j] = events[(size_t) j + 1];
    --numEvents;
}

void Segment::clearPad (int pad) noexcept
{
    int w = 0;
    for (int r = 0; r < numEvents; ++r)
        if (events[(size_t) r].pad != pad)
            events[(size_t) w++] = events[(size_t) r];
    numEvents = w;
}

void Segment::trimToLength() noexcept
{
    const int len = lengthTicks();
    while (numEvents > 0 && events[(size_t) numEvents - 1].tick >= len)
        --numEvents;
}

int Segment::swungTick (int tick) const noexcept
{
    if (swing <= 50)
        return tick;

    // Swing acts on the 1/16 grid (1/8 when the segment is quantised to eighths).
    const int grid = (quantize == Quantize::Eighth || quantize == Quantize::EighthTriplet) ? kPpqn / 2 : kPpqn / 4;
    const int pair = grid * 2;

    if (tick % pair != grid)
        return tick;

    const int offset = (int) std::lround (pair * (swing / 100.0) - grid);
    return tick + offset;
}

void Segment::reset() noexcept
{
    bars = 2;
    beatsPerBar = 4;
    swing = 50;
    quantize = Quantize::Sixteenth;
    numEvents = 0;
}

std::string describe (const SongStep& step)
{
    char buf[24] {};
    switch (step.type)
    {
        case SongStep::Type::Segment:     std::snprintf (buf, sizeof (buf), "SEG %02d", step.value); break;
        case SongStep::Type::RepeatStart: std::snprintf (buf, sizeof (buf), "REPEAT X%d", step.value); break;
        case SongStep::Type::RepeatEnd:   std::snprintf (buf, sizeof (buf), "END REPEAT"); break;
        case SongStep::Type::Subsong:     std::snprintf (buf, sizeof (buf), "SUBSONG %02d", step.value); break;
        case SongStep::Type::End:         std::snprintf (buf, sizeof (buf), step.value ? "END+LOOP" : "END"); break;
        case SongStep::Type::Trigger:     std::snprintf (buf, sizeof (buf), "TRIGGER"); break;
        case SongStep::Type::TempoChange: std::snprintf (buf, sizeof (buf), "TEMPO %.1f", step.value2 / 10.0); break;
        case SongStep::Type::MixChange:   std::snprintf (buf, sizeof (buf), "MIX %d", step.value + 1); break;
    }
    return buf;
}

bool Song::insert (int at, const SongStep& s) noexcept
{
    if (length >= kMaxSongSteps)
        return false;
    at = std::clamp (at, 0, length);
    for (int i = length; i > at; --i)
        steps[(size_t) i] = steps[(size_t) i - 1];
    steps[(size_t) at] = s;
    ++length;
    return true;
}

void Song::remove (int at) noexcept
{
    if (at < 0 || at >= length)
        return;
    for (int i = at; i < length - 1; ++i)
        steps[(size_t) i] = steps[(size_t) i + 1];
    --length;
    firstStep = std::min (firstStep, std::max (0, length - 1));
}

} // namespace rk

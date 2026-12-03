// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Input.h"

#include <algorithm>
#include <cmath>

namespace rk
{
namespace
{
// Sync word, bits 64–79 in transmission order.
constexpr std::array<uint8_t, 16> kSyncWord { 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1 };

int bcd (const std::array<uint8_t, 80>& b, int first, int count) noexcept
{
    int v = 0;
    for (int i = 0; i < count; ++i)
        v |= b[(size_t) (first + i)] << i;
    return v;
}
} // namespace

Timecode Timecode::fromFrames (int total, int fps) noexcept
{
    Timecode tc;
    total = std::max (0, total);
    tc.frames = total % fps;
    total /= fps;
    tc.seconds = total % 60;
    total /= 60;
    tc.minutes = total % 60;
    tc.hours = (total / 60) % 24;
    return tc;
}

// ---------------------------------------------------------------------------

void LtcDecoder::setSampleRate (double sr) noexcept
{
    sampleRate = sr > 0.0 ? sr : 48000.0;
    reset();
}

void LtcDecoder::reset() noexcept
{
    bitPeriod = sampleRate / 2000.0; // 25 fps × 80 bits; adapts to 24/30 within a few bits
    level = false;
    samplesSinceEdge = 0;
    halfPending = false;
    bitCount = 0;
}

bool LtcDecoder::process (float x) noexcept
{
    ++samplesSinceEdge;

    // Zero crossing with a little hysteresis.
    const bool newLevel = level ? x > -0.02f : x > 0.02f;
    if (newLevel == level)
        return false;
    level = newLevel;

    const double interval = samplesSinceEdge;
    samplesSinceEdge = 0;

    // Ignore anything wildly off the expected bit rate (noise or a different signal).
    if (interval < bitPeriod * 0.25 || interval > bitPeriod * 1.6)
    {
        halfPending = false;
        bitCount = 0;
        if (interval > bitPeriod * 1.6 && interval < sampleRate / 900.0)
            bitPeriod = interval; // a slower rate than assumed: resynchronise
        return false;
    }

    bool pushed = false;
    if (interval > bitPeriod * 0.75)
    {
        // A whole cell without a mid-cell transition: a zero.
        bitPeriod += (interval - bitPeriod) * 0.1;
        halfPending = false;
        pushBit (0);
        pushed = true;
    }
    else if (halfPending)
    {
        // Second half of a one.
        bitPeriod += (interval * 2.0 - bitPeriod) * 0.1;
        halfPending = false;
        pushBit (1);
        pushed = true;
    }
    else
    {
        halfPending = true;
    }

    if (! pushed || bitCount < 80)
        return false;

    // A frame is complete when the last 16 bits are the sync word.
    for (size_t i = 0; i < 16; ++i)
        if (bits[64 + i] != kSyncWord[i])
            return false;

    Timecode tc;
    tc.frames = bcd (bits, 0, 4) + 10 * bcd (bits, 8, 2);
    tc.seconds = bcd (bits, 16, 4) + 10 * bcd (bits, 24, 3);
    tc.minutes = bcd (bits, 32, 4) + 10 * bcd (bits, 40, 3);
    tc.hours = bcd (bits, 48, 4) + 10 * bcd (bits, 56, 2);
    last = tc;
    bitCount = 0;
    return true;
}

void LtcDecoder::pushBit (int bit) noexcept
{
    if (bitCount < 80)
    {
        bits[(size_t) bitCount++] = (uint8_t) bit;
        return;
    }
    // Slide the 80-bit window until the sync word lines up.
    for (size_t i = 0; i < 79; ++i)
        bits[i] = bits[i + 1];
    bits[79] = (uint8_t) bit;
}

// ---------------------------------------------------------------------------

LtcEncoder::LtcEncoder (double sr, int f) : sampleRate (sr), fps (f) {}

void LtcEncoder::appendFrame (const Timecode& tc, std::vector<float>& out)
{
    std::array<uint8_t, 80> b {};
    auto put = [&b] (int first, int count, int value) {
        for (int i = 0; i < count; ++i)
            b[(size_t) (first + i)] = (uint8_t) ((value >> i) & 1);
    };
    put (0, 4, tc.frames % 10);
    put (8, 2, tc.frames / 10);
    put (16, 4, tc.seconds % 10);
    put (24, 3, tc.seconds / 10);
    put (32, 4, tc.minutes % 10);
    put (40, 3, tc.minutes / 10);
    put (48, 4, tc.hours % 10);
    put (56, 2, tc.hours / 10);
    for (size_t i = 0; i < 16; ++i)
        b[64 + i] = kSyncWord[i];

    // Even parity over the frame (bit 27 at 25 fps) keeps the polarity of each frame equal.
    int ones = 0;
    for (auto v : b)
        ones += v;
    if (ones % 2 != 0)
        b[fps == 25 ? 59 : 27] = 1;

    const double halfCell = sampleRate / (fps * 80.0) / 2.0;
    for (auto bit : b)
    {
        for (int half = 0; half < 2; ++half)
        {
            if (half == 0 || bit == 1)
                level = -level; // transition at every cell start, and mid-cell for a one
            phase += halfCell;
            const auto n = (int) phase;
            phase -= n;
            for (int i = 0; i < n; ++i)
                out.push_back (level);
        }
    }
}

} // namespace rk

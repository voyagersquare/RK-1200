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

// ---------------------------------------------------------------------------

void FifoResampler::prepare (double inputRate, double outputRate, double bufferSeconds)
{
    inRate = inputRate > 0.0 ? inputRate : 48000.0;
    ratio = inRate / (outputRate > 0.0 ? outputRate : 48000.0);
    ring.assign ((size_t) std::max (1024.0, inRate * bufferSeconds), 0.0f);
    writePos.store (0);
    readPos.store (0);
    phase = 1.0;
    prev = cur = 0.0f;
    primed = false;
    resetRequested.store (false);
}

void FifoResampler::push (const float* data, int numSamples) noexcept
{
    if (ring.empty())
        return;
    const size_t n = ring.size();
    size_t w = writePos.load (std::memory_order_relaxed);
    const size_t r = readPos.load (std::memory_order_acquire);
    for (int i = 0; i < numSamples; ++i)
    {
        const size_t next = (w + 1) % n;
        if (next == r)
            break; // full: drop the rest
        ring[w] = data[i];
        w = next;
    }
    writePos.store (w, std::memory_order_release);
}

int FifoResampler::available() const noexcept
{
    if (ring.empty())
        return 0;
    const size_t n = ring.size();
    const size_t w = writePos.load (std::memory_order_acquire), r = readPos.load (std::memory_order_relaxed);
    return (int) ((w + n - r) % n);
}

bool FifoResampler::popOne (float& x) noexcept
{
    const size_t r = readPos.load (std::memory_order_relaxed);
    if (r == writePos.load (std::memory_order_acquire))
        return false;
    x = ring[r];
    readPos.store ((r + 1) % ring.size(), std::memory_order_release);
    return true;
}

void FifoResampler::pull (float* out, int numSamples) noexcept
{
    if (ring.empty())
    {
        std::fill (out, out + numSamples, 0.0f);
        return;
    }

    if (resetRequested.exchange (false))
    {
        readPos.store (writePos.load (std::memory_order_acquire), std::memory_order_release);
        primed = false;
    }

    const double target = inRate * 0.04; // keep about 40 ms in hand
    const int fill = available();

    if (! primed)
    {
        if (fill < target)
        {
            std::fill (out, out + numSamples, 0.0f);
            return;
        }
        primed = true;
        phase = 1.0;
    }

    // Far too much buffered (e.g. after the audio thread stalled): skip ahead.
    if (fill > target * 4.0)
    {
        float dummy;
        for (int i = 0; i < fill - (int) target; ++i)
            popOne (dummy);
    }

    // Gently speed up or slow down to stay near the target.
    const double error = (available() - target) / target;
    const double step = ratio * (1.0 + std::clamp (error * 0.005, -0.005, 0.005));

    for (int i = 0; i < numSamples; ++i)
    {
        while (phase >= 1.0)
        {
            prev = cur;
            if (! popOne (cur))
            {
                // Ran dry: output silence and wait to refill.
                primed = false;
                std::fill (out + i, out + numSamples, 0.0f);
                return;
            }
            phase -= 1.0;
        }
        out[i] = prev + (cur - prev) * (float) phase;
        phase += step;
    }
}

} // namespace rk

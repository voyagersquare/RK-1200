// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace rk
{
/** SMPTE timecode position. */
struct Timecode
{
    int hours = 0, minutes = 0, seconds = 0, frames = 0;

    int toFrames (int fps) const noexcept { return ((hours * 60 + minutes) * 60 + seconds) * fps + frames; }
    static Timecode fromFrames (int total, int fps) noexcept;
    bool operator== (const Timecode& o) const noexcept
    {
        return hours == o.hours && minutes == o.minutes && seconds == o.seconds && frames == o.frames;
    }
};

/** Decodes SMPTE linear timecode (LTC, bi-phase mark code) from an audio signal.
    Real-time safe: no allocation after construction. */
class LtcDecoder
{
public:
    void setSampleRate (double sr) noexcept;
    void reset() noexcept;

    /** Feeds one sample. Returns true when a complete forward-running frame was read;
        the frame's timecode is then available from lastTimecode(). */
    bool process (float x) noexcept;

    Timecode lastTimecode() const noexcept { return last; }

private:
    void pushBit (int bit) noexcept;

    double sampleRate = 48000.0;
    double bitPeriod = 48000.0 / 2000.0; ///< samples per bit cell, adapted continuously
    bool level = false;
    int samplesSinceEdge = 0;
    bool halfPending = false;
    std::array<uint8_t, 80> bits {};
    int bitCount = 0;
    Timecode last {};
};

/** Generates LTC; used by tests and handy for checking a setup. */
class LtcEncoder
{
public:
    LtcEncoder (double sampleRate, int fps);
    /** Appends one complete frame of audio for `tc`. */
    void appendFrame (const Timecode& tc, std::vector<float>& out);

private:
    double sampleRate;
    int fps;
    double phase = 0.0;
    float level = 0.5f;
};

/** Finds the attacks of a click track (or any percussive signal) above a threshold. */
class ClickDetector
{
public:
    void setSampleRate (double sr) noexcept { holdOff = (int) (sr * 0.06); }
    void setThreshold (float linear) noexcept { threshold = linear; }
    void reset() noexcept { counter = 0; armed = true; }

    /** Returns true on the sample where a new click begins. */
    bool process (float x) noexcept
    {
        const float a = x < 0.0f ? -x : x;
        if (counter > 0)
            --counter;
        if (armed && counter == 0 && a >= threshold)
        {
            armed = false;
            counter = holdOff;
            return true;
        }
        if (! armed && counter == 0 && a < threshold * 0.5f)
            armed = true;
        return false;
    }

private:
    float threshold = 0.03f;
    int holdOff = 2880;
    int counter = 0;
    bool armed = true;
};

/** Carries audio from one clock to another: a producer thread pushes samples at inputRate,
    the audio thread pulls them at outputRate. Linear-interpolating resampler with a small
    speed adjustment that keeps the buffer near its target fill, so the two clocks may drift.
    Wait-free; allocate with prepare() before use. */
class FifoResampler
{
public:
    /** Message thread, while neither side is running. */
    void prepare (double inputRate, double outputRate, double bufferSeconds = 1.0);

    /** Producer thread. Drops samples if the buffer is full. */
    void push (const float* data, int numSamples) noexcept;

    /** Consumer (audio) thread. Outputs silence until enough audio has arrived. */
    void pull (float* out, int numSamples) noexcept;

    /** Samples waiting in the buffer (consumer side). */
    int available() const noexcept;

    /** Consumer side: forget everything buffered. */
    void requestReset() noexcept { resetRequested.store (true); }

private:
    bool popOne (float& x) noexcept;

    std::vector<float> ring;
    std::atomic<size_t> writePos { 0 }, readPos { 0 };
    std::atomic<bool> resetRequested { false };
    double ratio = 1.0, inRate = 48000.0;
    double phase = 1.0;
    float prev = 0.0f, cur = 0.0f;
    bool primed = false;
};

} // namespace rk

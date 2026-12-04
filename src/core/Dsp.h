// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <array>
#include <cmath>
#include <vector>

namespace rk
{
/** Four-pole transconductance ladder low-pass in the spirit of the SSM2044 used on the
    original's first output channels. Each stage is a TPT one-pole with a soft-saturating
    input; resonance is global feedback around the four stages. Meant to run oversampled. */
class LadderFilter
{
public:
    void setSampleRate (double sr) noexcept { sampleRate = sr; }
    void reset() noexcept { s = {}; lastOut = 0.0f; }

    /** cutoffHz is clamped below Nyquist. Cheap enough to call every few samples. */
    void setCutoff (float cutoffHz) noexcept
    {
        const float fc = std::fmin (cutoffHz, (float) (sampleRate * 0.45));
        const float g = std::tan (3.14159265f * fc / (float) sampleRate);
        G = g / (1.0f + g);
    }

    /** resonance 0 … ~0.95 (self-oscillation near 1). */
    float process (float input, float resonance) noexcept
    {
        float x = std::tanh (input - 4.0f * resonance * lastOut);
        for (auto& state : s)
        {
            const float v = (x - state) * G;
            const float y = v + state;
            state = y + v;
            x = y;
        }

        lastOut = x;
        // Compensate the pass-band loss that resonance feedback introduces.
        return x * (1.0f + 3.0f * resonance);
    }

    /** True once the filter has rung out, so a silent channel can be skipped. */
    bool isSilent() const noexcept
    {
        return std::fabs (lastOut) < 1.0e-6f && std::fabs (s[0]) < 1.0e-6f && std::fabs (s[3]) < 1.0e-6f;
    }

private:
    double sampleRate = 44100.0 * 4;
    std::array<float, 4> s {};
    float lastOut = 0.0f;
    float G = 0.5f;
};

/** Simple one-pole low-pass (TPT), used for output-stage smoothing. */
class OnePole
{
public:
    void setup (double sampleRate, double cutoffHz) noexcept
    {
        const double g = std::tan (3.14159265358979 * std::fmin (cutoffHz, sampleRate * 0.45) / sampleRate);
        G = (float) (g / (1.0 + g));
    }
    void reset() noexcept { s = 0.0f; }
    bool isSilent() const noexcept { return std::fabs (s) < 1.0e-6f; }
    float process (float x) noexcept
    {
        const float v = (x - s) * G;
        const float y = v + s;
        s = y + v;
        return y;
    }

private:
    float G = 0.5f, s = 0.0f;
};

/** Windowed-sinc FIR decimator: feed `factor` samples, read one band-limited output. */
class Decimator
{
public:
    void setup (int decimationFactor, int numTaps = 96);
    void reset() noexcept;

    /** Pushes one high-rate sample; returns true when an output sample is ready. */
    inline bool push (float x, float& out) noexcept
    {
        buffer[pos] = x;
        buffer[pos + taps.size()] = x;
        pos = (pos + 1) % taps.size();
        zeros = x == 0.0f ? zeros + 1 : 0;

        if (++phase < factor)
            return false;

        phase = 0;
        if (zeros >= taps.size())
        {
            out = 0.0f; // the whole window is silent
            return true;
        }
        float acc = 0.0f;
        const float* b = buffer.data() + pos;
        for (size_t i = 0; i < taps.size(); ++i)
            acc += b[i] * taps[i];
        out = acc;
        return true;
    }

private:
    std::vector<float> taps, buffer;
    size_t pos = 0, zeros = 0;
    int factor = 1, phase = 0;
};

} // namespace rk

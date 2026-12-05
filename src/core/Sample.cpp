// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Sample.h"

#include <algorithm>
#include <cmath>

namespace rk
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    const double halfX = x * 0.5;
    for (int k = 1; k < 64; ++k)
    {
        term *= (halfX / k) * (halfX / k);
        sum += term;
        if (term < sum * 1e-12)
            break;
    }
    return sum;
}

double kaiser (double x, double beta) // x in [-1, 1]
{
    if (x <= -1.0 || x >= 1.0)
        return 0.0;
    return besselI0 (beta * std::sqrt (1.0 - x * x)) / besselI0 (beta);
}
} // namespace

int16_t quantise12 (float value) noexcept
{
    const auto scaled = std::floor ((double) value * 2048.0);
    return (int16_t) std::clamp (scaled, (double) kSampleMin, (double) kSampleMax);
}

std::vector<float> resampleSinc (const float* input, size_t numFrames, double sourceRate,
                                 double targetRate, double cutoff)
{
    std::vector<float> out;
    if (numFrames == 0 || sourceRate <= 0.0 || targetRate <= 0.0)
        return out;

    const auto numOut = (size_t) std::floor ((double) numFrames * targetRate / sourceRate);
    out.resize (numOut);

    // Cutoff expressed as a fraction of the *source* Nyquist frequency.
    const double fc = cutoff * std::min (1.0, targetRate / sourceRate);
    const int halfTaps = (int) std::ceil (24.0 / fc);
    const double beta = 9.0;
    const double step = sourceRate / targetRate;

    for (size_t n = 0; n < numOut; ++n)
    {
        const double t = (double) n * step;
        const auto centre = (long long) std::floor (t);
        double acc = 0.0, norm = 0.0;

        for (long long k = centre - halfTaps + 1; k <= centre + halfTaps; ++k)
        {
            const double x = t - (double) k;
            const double arg = fc * x;
            const double sinc = std::abs (arg) < 1e-9 ? 1.0 : std::sin (kPi * arg) / (kPi * arg);
            const double w = fc * sinc * kaiser (x / (double) halfTaps, beta);
            norm += w;
            if (k >= 0 && k < (long long) numFrames)
                acc += w * input[k];
        }

        out[n] = (float) (norm > 0.0 ? acc / norm : 0.0);
    }

    return out;
}

std::vector<float> resamplePoint (const float* input, size_t numFrames, double sourceRate,
                                  double targetRate)
{
    std::vector<float> out;
    if (numFrames == 0 || sourceRate <= 0.0 || targetRate <= 0.0)
        return out;

    const auto numOut = (size_t) std::floor ((double) numFrames * targetRate / sourceRate);
    out.resize (numOut);
    const double step = sourceRate / targetRate;

    for (size_t n = 0; n < numOut; ++n)
    {
        const double t = (double) n * step;
        const auto i = (size_t) t;
        const double frac = t - (double) i;
        const float a = input[std::min (i, numFrames - 1)];
        const float b = input[std::min (i + 1, numFrames - 1)];
        out[n] = (float) (a + (b - a) * frac);
    }

    return out;
}

SamplePtr sampleFromAudio (const float* mono, size_t numFrames, double sourceRate,
                           const SamplingOptions& options, std::string name)
{
    auto data = std::make_shared<SampleData>();
    data->name = std::move (name);

    if (mono == nullptr || numFrames == 0 || sourceRate <= 0.0)
        return data;

    // Faster playback = the same frames at a higher rate.
    sourceRate *= std::clamp (options.speed, 0.125, 8.0);

    // Only convert as much source material as will be kept.
    if (options.maxSeconds > 0.0)
        numFrames = std::min (numFrames, (size_t) std::ceil (options.maxSeconds * sourceRate) + 64);

    auto resampled = options.inputFilter
                         ? resampleSinc (mono, numFrames, sourceRate, kNativeSampleRate)
                         : resamplePoint (mono, numFrames, sourceRate, kNativeSampleRate);

    if (options.maxSeconds > 0.0)
        resampled.resize (std::min (resampled.size(), (size_t) (options.maxSeconds * kNativeSampleRate)));

    float gain = std::pow (10.0f, options.inputGainDb / 20.0f);

    if (options.normalise)
    {
        float peak = 0.0f;
        for (auto v : resampled)
            peak = std::max (peak, std::abs (v));
        if (peak > 1.0e-6f)
            gain *= (float) kSampleMax / 2048.0f / peak;
    }

    data->pcm.resize (resampled.size());
    for (size_t i = 0; i < resampled.size(); ++i)
        data->pcm[i] = quantise12 (resampled[i] * gain);

    return data;
}

} // namespace rk

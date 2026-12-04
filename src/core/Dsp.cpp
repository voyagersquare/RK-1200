// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Dsp.h"

#include <algorithm>

namespace rk
{
void Decimator::setup (int decimationFactor, int numTaps)
{
    factor = std::max (1, decimationFactor);
    taps.assign ((size_t) numTaps, 0.0f);

    // Pass band ends a little below the output Nyquist frequency.
    const double cutoff = 0.5 / factor * 0.9; // cycles per input sample
    const double centre = (numTaps - 1) * 0.5;
    double sum = 0.0;

    for (int i = 0; i < numTaps; ++i)
    {
        const double x = i - centre;
        const double sinc = x == 0.0 ? 2.0 * cutoff
                                     : std::sin (2.0 * 3.14159265358979 * cutoff * x) / (3.14159265358979 * x);
        // Blackman-Harris window
        const double a = 2.0 * 3.14159265358979 * i / (numTaps - 1);
        const double w = 0.35875 - 0.48829 * std::cos (a) + 0.14128 * std::cos (2 * a) - 0.01168 * std::cos (3 * a);
        taps[(size_t) i] = (float) (sinc * w);
        sum += sinc * w;
    }

    for (auto& t : taps)
        t = (float) (t / sum);

    buffer.assign (taps.size() * 2, 0.0f);
    reset();
}

void Decimator::reset() noexcept
{
    std::fill (buffer.begin(), buffer.end(), 0.0f);
    pos = 0;
    zeros = buffer.size();
    phase = 0;
}

} // namespace rk

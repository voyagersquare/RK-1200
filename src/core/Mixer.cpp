// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Mixer.h"

#include <algorithm>
#include <cstdio>

namespace rk
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

const ParamInfo kStripInfo[] = {
#define RK_INFO(name, key, label, lo, hi, def, kind) { key, label, lo, hi, def, ParamKind::kind },
    RK_STRIP_PARAMS (RK_INFO)
#undef RK_INFO
};

const ParamInfo kMasterInfo[] = {
#define RK_INFO(name, key, label, lo, hi, def, kind) { key, label, lo, hi, def, ParamKind::kind },
    RK_MASTER_PARAMS (RK_INFO)
#undef RK_INFO
};

/** Positions of the ratio scale: 1, 1.5, 2, 3, 4, 6, 10, 20, ∞ (stored as 21). */
constexpr std::array<float, 9> kRatioMarks { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 10.0f, 20.0f, 21.0f };

/** Fader scale: travel → dB. */
constexpr std::array<std::pair<float, float>, 11> kFaderMarks { {
    { 0.00f, -90.0f }, { 0.04f, -60.0f }, { 0.12f, -40.0f }, { 0.22f, -30.0f }, { 0.34f, -20.0f },
    { 0.48f, -10.0f }, { 0.60f, -5.0f }, { 0.72f, 0.0f }, { 0.86f, 5.0f }, { 1.00f, 10.0f }, { 1.00f, 10.0f },
} };

constexpr std::array<const char*, 8> kDelayNames { "1/16", "1/8T", "1/8", "1/8D", "1/4T", "1/4", "1/4D", "1/2" };
constexpr std::array<double, 8> kDelayBeats { 0.25, 1.0 / 3.0, 0.5, 0.75, 2.0 / 3.0, 1.0, 1.5, 2.0 };
constexpr std::array<const char*, 3> kBusRatioNames { "2:1", "4:1", "10:1" };
constexpr std::array<float, 3> kBusRatios { 2.0f, 4.0f, 10.0f };
constexpr std::array<const char*, 6> kBusAttackNames { "0.1 ms", "0.3 ms", "1 ms", "3 ms", "10 ms", "30 ms" };
constexpr std::array<float, 6> kBusAttacks { 0.0001f, 0.0003f, 0.001f, 0.003f, 0.01f, 0.03f };
constexpr std::array<const char*, 5> kBusReleaseNames { "0.1 s", "0.3 s", "0.6 s", "1.2 s", "AUTO" };
constexpr std::array<float, 4> kBusReleases { 0.1f, 0.3f, 0.6f, 1.2f };

float coefficient (double seconds, double sr) noexcept
{
    return seconds <= 0.0 ? 1.0f : (float) (1.0 - std::exp (-1.0 / (seconds * sr)));
}

float toDb (float x) noexcept { return 20.0f * std::log10 (std::max (x, 1.0e-6f)); }

/** Soft-kneed static gain reduction (dB) for a level `db`. */
float gainReduction (float db, float threshold, float slope, float knee) noexcept
{
    const float over = db - threshold;
    if (over <= -knee * 0.5f)
        return 0.0f;
    if (over >= knee * 0.5f)
        return over * slope;
    const float t = over + knee * 0.5f;
    return slope * t * t / (2.0f * knee);
}

/** The transformer option: gentle, slightly asymmetric saturation. */
inline float transformer (float x) noexcept
{
    const float y = std::tanh (1.4f * x + 0.08f * x * x) / 1.4f;
    return y;
}

int clampIndex (float v, int count) noexcept { return std::clamp ((int) std::lround (v), 0, count - 1); }

std::string printf1 (const char* fmt, double v)
{
    char buf[48];
    std::snprintf (buf, sizeof buf, fmt, v);
    return buf;
}
} // namespace

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------

const ParamInfo& mixerParamInfo (int id) noexcept
{
    id = std::clamp (id, 0, kNumMixerParams - 1);
    if (id < kNumStrips * kStripParams)
        return kStripInfo[id % kStripParams];
    return kMasterInfo[id - kNumStrips * kStripParams];
}

MixerSettings defaultMixerSettings()
{
    MixerSettings s {};
    for (int i = 0; i < kNumMixerParams; ++i)
        s[(size_t) i] = mixerParamInfo (i).def;
    return s;
}

float faderPositionToDb (float pos) noexcept
{
    pos = std::clamp (pos, 0.0f, 1.0f);
    for (size_t i = 1; i < kFaderMarks.size(); ++i)
        if (pos <= kFaderMarks[i].first)
        {
            const auto [p0, d0] = kFaderMarks[i - 1];
            const auto [p1, d1] = kFaderMarks[i];
            if (i == 1 && pos <= 0.0f)
                return -90.0f;
            return p1 > p0 ? d0 + (d1 - d0) * (pos - p0) / (p1 - p0) : d1;
        }
    return 10.0f;
}

float faderDbToPosition (float db) noexcept
{
    db = std::clamp (db, -90.0f, 10.0f);
    for (size_t i = 1; i < kFaderMarks.size(); ++i)
        if (db <= kFaderMarks[i].second)
        {
            const auto [p0, d0] = kFaderMarks[i - 1];
            const auto [p1, d1] = kFaderMarks[i];
            return d1 > d0 ? p0 + (p1 - p0) * (db - d0) / (d1 - d0) : p1;
        }
    return 1.0f;
}

int mixerParamSteps (int id) noexcept
{
    const auto& p = mixerParamInfo (id);
    if (p.kind == ParamKind::Toggle)
        return 2;
    if (p.kind == ParamKind::Choice)
        return (int) p.max + 1;
    return 0;
}

float mixerParamToPosition (int id, float v) noexcept
{
    const auto& p = mixerParamInfo (id);
    switch (p.kind)
    {
        case ParamKind::Toggle: return v >= 0.5f ? 1.0f : 0.0f;
        case ParamKind::Choice: return p.max > 0.0f ? std::clamp (v / p.max, 0.0f, 1.0f) : 0.0f;
        case ParamKind::Log:    return std::clamp ((float) (std::log (v / p.min) / std::log (p.max / p.min)), 0.0f, 1.0f);
        case ParamKind::Fader:  return faderDbToPosition (v);
        case ParamKind::Ratio:
            for (size_t i = 1; i < kRatioMarks.size(); ++i)
                if (v <= kRatioMarks[i])
                    return ((float) (i - 1) + (v - kRatioMarks[i - 1]) / (kRatioMarks[i] - kRatioMarks[i - 1]))
                           / (float) (kRatioMarks.size() - 1);
            return 1.0f;
        case ParamKind::Linear:
        default:
            return std::clamp ((v - p.min) / (p.max - p.min), 0.0f, 1.0f);
    }
}

float mixerPositionToParam (int id, float pos) noexcept
{
    const auto& p = mixerParamInfo (id);
    pos = std::clamp (pos, 0.0f, 1.0f);
    switch (p.kind)
    {
        case ParamKind::Toggle: return pos >= 0.5f ? 1.0f : 0.0f;
        case ParamKind::Choice: return std::round (pos * p.max);
        case ParamKind::Log:    return p.min * std::pow (p.max / p.min, pos);
        case ParamKind::Fader:  return faderPositionToDb (pos);
        case ParamKind::Ratio:
        {
            const float f = pos * (float) (kRatioMarks.size() - 1);
            const auto i = std::min ((size_t) f, kRatioMarks.size() - 2);
            return kRatioMarks[i] + (kRatioMarks[i + 1] - kRatioMarks[i]) * (f - (float) i);
        }
        case ParamKind::Linear:
        default:
            return p.min + (p.max - p.min) * pos;
    }
}

std::string choiceLabel (int id, int index)
{
    if (id == masterParam (MasterParam::DelayTime))
        return kDelayNames[(size_t) std::clamp (index, 0, 7)];
    if (id == masterParam (MasterParam::BusRatio))
        return kBusRatioNames[(size_t) std::clamp (index, 0, 2)];
    if (id == masterParam (MasterParam::BusAttack))
        return kBusAttackNames[(size_t) std::clamp (index, 0, 5)];
    if (id == masterParam (MasterParam::BusRelease))
        return kBusReleaseNames[(size_t) std::clamp (index, 0, 4)];
    return std::to_string (index);
}

std::string formatMixerParam (int id, float v)
{
    const auto& p = mixerParamInfo (id);
    const int strip = mixerParamStrip (id);
    const auto sp = strip >= 0 ? (StripParam) (id % kStripParams) : StripParam::Count;
    const auto mp = strip < 0 ? (MasterParam) (id - kNumStrips * kStripParams) : MasterParam::Count;

    switch (p.kind)
    {
        case ParamKind::Toggle: return v >= 0.5f ? "ON" : "OFF";
        case ParamKind::Choice: return choiceLabel (id, (int) std::lround (v));
        case ParamKind::Fader:  return v <= -89.0f ? "-inf dB" : printf1 ("%+.1f dB", v);
        case ParamKind::Ratio:  return v >= 20.5f ? "inf:1" : printf1 (v < 10.0f ? "%.1f:1" : "%.0f:1", v);
        case ParamKind::Log:
            if (sp == StripParam::CompRelease || sp == StripParam::GateRelease)
                return printf1 ("%.2f s", v);
            if (sp == StripParam::HmfQ || sp == StripParam::LmfQ)
                return printf1 ("Q %.2f", v);
            if (sp == StripParam::Hpf && v <= 16.5f)
                return "OFF";
            if (sp == StripParam::Lpf && v >= 21500.0f)
                return "OFF";
            return v >= 1000.0f ? printf1 ("%.2f kHz", v / 1000.0) : printf1 ("%.0f Hz", v);
        case ParamKind::Linear:
        default:
            if (sp == StripParam::Pan)
                return std::fabs (v) < 0.01f ? "C" : printf1 (v < 0 ? "L%.0f" : "R%.0f", std::fabs (v) * 100.0);
            if (sp == StripParam::Aux1 || sp == StripParam::Aux2 || mp == MasterParam::ReverbReturn
                || mp == MasterParam::DelayReturn)
                return v <= 0.001f ? "-inf dB" : printf1 ("%+.1f dB", toDb (v * v));
            if (mp == MasterParam::ReverbSize || mp == MasterParam::ReverbDamp || mp == MasterParam::DelayFeedback)
                return printf1 ("%.0f %%", v * 100.0);
            if (mp == MasterParam::ReverbPre)
                return printf1 ("%.0f ms", v);
            return printf1 ("%+.1f dB", v);
    }
}

// ---------------------------------------------------------------------------
// Biquads (RBJ cookbook)
// ---------------------------------------------------------------------------

namespace
{
Biquad normalise (double b0, double b1, double b2, double a0, double a1, double a2)
{
    Biquad q;
    q.b0 = (float) (b0 / a0);
    q.b1 = (float) (b1 / a0);
    q.b2 = (float) (b2 / a0);
    q.a1 = (float) (a1 / a0);
    q.a2 = (float) (a2 / a0);
    return q;
}

double safeFreq (double sr, double f) { return std::clamp (f, 10.0, sr * 0.45); }
} // namespace

Biquad Biquad::lowPass (double sr, double f, double q)
{
    const double w = 2.0 * kPi * safeFreq (sr, f) / sr, c = std::cos (w), a = std::sin (w) / (2.0 * q);
    return normalise ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + a, -2 * c, 1 - a);
}

Biquad Biquad::highPass (double sr, double f, double q)
{
    const double w = 2.0 * kPi * safeFreq (sr, f) / sr, c = std::cos (w), a = std::sin (w) / (2.0 * q);
    return normalise ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + a, -2 * c, 1 - a);
}

Biquad Biquad::highPass1 (double sr, double f)
{
    const double k = std::tan (kPi * safeFreq (sr, f) / sr);
    return normalise (1.0, -1.0, 0.0, 1.0 + k, k - 1.0, 0.0);
}

Biquad Biquad::peak (double sr, double f, double q, double g)
{
    const double A = std::pow (10.0, g / 40.0), w = 2.0 * kPi * safeFreq (sr, f) / sr;
    const double c = std::cos (w), a = std::sin (w) / (2.0 * q);
    return normalise (1 + a * A, -2 * c, 1 - a * A, 1 + a / A, -2 * c, 1 - a / A);
}

Biquad Biquad::lowShelf (double sr, double f, double q, double g)
{
    const double A = std::pow (10.0, g / 40.0), w = 2.0 * kPi * safeFreq (sr, f) / sr;
    const double c = std::cos (w), a = std::sin (w) / (2.0 * q), s = 2.0 * std::sqrt (A) * a;
    return normalise (A * ((A + 1) - (A - 1) * c + s), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - s),
                      (A + 1) + (A - 1) * c + s, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - s);
}

Biquad Biquad::highShelf (double sr, double f, double q, double g)
{
    const double A = std::pow (10.0, g / 40.0), w = 2.0 * kPi * safeFreq (sr, f) / sr;
    const double c = std::cos (w), a = std::sin (w) / (2.0 * q), s = 2.0 * std::sqrt (A) * a;
    return normalise (A * ((A + 1) + (A - 1) * c + s), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - s),
                      (A + 1) - (A - 1) * c + s, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - s);
}

// ---------------------------------------------------------------------------
// Channel strip
// ---------------------------------------------------------------------------

void ChannelStrip::prepare (double sampleRate) noexcept
{
    sr = sampleRate;
    smooth = coefficient (0.015, sr);
    holdSamples = (int) (0.04 * sr);
    reset();
}

void ChannelStrip::reset() noexcept
{
    audio.reset();
    side.reset();
    compGr = gateGr = gateEnv = 0.0f;
    gateHold = 0;
    gain = targetGain;
    panL = targetL;
    panR = targetR;
    aux1Gain = targetAux1;
    aux2Gain = targetAux2;
}

void ChannelStrip::update (const float* p, bool audible) noexcept
{
    auto v = [p] (StripParam s) { return p[(int) s]; };
    auto on = [p] (StripParam s) { return p[(int) s] >= 0.5f; };

    trim = dbToGain (v (StripParam::Line)) * (on (StripParam::Phase) ? -1.0f : 1.0f);
    drive = on (StripParam::Drive);
    filtersOn = on (StripParam::FiltersIn);
    split = on (StripParam::Split);
    preDyn = on (StripParam::PreDyn);
    dynSc = on (StripParam::DynSc);

    // Filters: 18 dB/oct high-pass, 12 dB/oct low-pass; the end stops switch them out.
    const float hpf = v (StripParam::Hpf), lpf = v (StripParam::Lpf);
    const bool hpfOn = filtersOn && hpf > 16.5f, lpfOn = filtersOn && lpf < 21500.0f;
    const auto h1 = Biquad::highPass1 (sr, hpf), h2 = Biquad::highPass (sr, hpf, 1.0), l = Biquad::lowPass (sr, lpf, 0.707);

    // EQ: E (brown) has constant Q and plain shelves; G (black) narrows its bells as the gain
    // rises and its shelves overshoot slightly.
    const bool black = on (StripParam::EqBlack);
    auto bellQ = [black] (float q, float g) { return black ? q * (0.55f + std::fabs (g) / 15.0f * 1.1f) : q; };
    const float shelfQ = black ? 1.0f : 0.707f;

    const float hfG = v (StripParam::HfGain), hmfG = v (StripParam::HmfGain), lmfG = v (StripParam::LmfGain),
                lfG = v (StripParam::LfGain);
    const Biquad bands[4] = {
        on (StripParam::LfBell) ? Biquad::peak (sr, v (StripParam::LfFreq), bellQ (0.9f, lfG), lfG)
                                : Biquad::lowShelf (sr, v (StripParam::LfFreq), shelfQ, lfG),
        Biquad::peak (sr, v (StripParam::LmfFreq), bellQ (v (StripParam::LmfQ), lmfG), lmfG),
        Biquad::peak (sr, v (StripParam::HmfFreq), bellQ (v (StripParam::HmfQ), hmfG), hmfG),
        on (StripParam::HfBell) ? Biquad::peak (sr, v (StripParam::HfFreq), bellQ (0.9f, hfG), hfG)
                                : Biquad::highShelf (sr, v (StripParam::HfFreq), shelfQ, hfG),
    };

    for (auto* chain : { &audio, &side })
    {
        chain->filters[0].setCoefficients (h1);
        chain->filters[1].setCoefficients (h2);
        chain->filters[2].setCoefficients (l);
        chain->hpfOn = hpfOn;
        chain->lpfOn = lpfOn;
        chain->eqOn = on (StripParam::EqIn);
        for (int i = 0; i < 4; ++i)
            chain->bands[(size_t) i].setCoefficients (bands[i]);
    }

    // Compressor, with automatic make-up gain as the threshold comes down.
    compOn = on (StripParam::CompIn);
    ratio = v (StripParam::Ratio);
    compThr = v (StripParam::CompThreshold);
    const float slope = ratio >= 20.5f ? 1.0f : 1.0f - 1.0f / std::max (1.0f, ratio);
    makeup = std::max (0.0f, -compThr) * slope * 0.55f;
    compAtk = coefficient (on (StripParam::CompFast) ? 0.0008 : 0.006, sr);
    compRel = coefficient (v (StripParam::CompRelease), sr);

    gateOn = on (StripParam::GateIn);
    gateMode = on (StripParam::GateMode);
    gateThr = v (StripParam::GateThreshold);
    gateRange = v (StripParam::GateRange);
    gateAtk = coefficient (on (StripParam::GateFast) ? 0.0001 : 0.0015, sr);
    gateRel = coefficient (v (StripParam::GateRelease), sr);

    // Output section: fader, -3 dB pan law, post-fader sends.
    targetGain = audible ? dbToGain (v (StripParam::Fader)) : 0.0f;
    const double angle = (std::clamp (v (StripParam::Pan), -1.0f, 1.0f) + 1.0) * 0.25 * kPi;
    targetL = (float) (std::cos (angle) * 1.41421356);
    targetR = (float) (std::sin (angle) * 1.41421356);
    targetAux1 = v (StripParam::Aux1) * v (StripParam::Aux1);
    targetAux2 = v (StripParam::Aux2) * v (StripParam::Aux2);
}

float ChannelStrip::process (float x, float& left, float& right, float& aux1, float& aux2) noexcept
{
    gain += (targetGain - gain) * smooth;
    panL += (targetL - panL) * smooth;
    panR += (targetR - panR) * smooth;
    aux1Gain += (targetAux1 - aux1Gain) * smooth;
    aux2Gain += (targetAux2 - aux2Gain) * smooth;

    x *= trim;
    if (drive)
        x = transformer (x);

    if (split)
        audio.processFilters (x);

    // EQ section (with the filters unless SPLIT moved them to the front).
    auto eqSection = [this] (EqChain& chain, float& s) {
        if (! split)
            chain.processFilters (s);
        chain.processBands (s);
    };

    float sc = x;
    if (dynSc)
        eqSection (side, sc);
    else if (preDyn)
    {
        eqSection (audio, x);
        sc = x;
    }

    if (compOn || gateOn)
    {
        const float levelDb = toDb (std::fabs (sc));
        float g = 0.0f;

        if (gateOn)
        {
            // Peak envelope with a short release so the gate does not chatter on waveforms.
            const float a = std::fabs (sc);
            gateEnv = a > gateEnv ? a : gateEnv + (a - gateEnv) * 0.002f;
            const float envDb = toDb (gateEnv);
            float target = 0.0f;
            if (envDb >= gateThr)
                gateHold = holdSamples;
            else if (gateHold > 0)
                --gateHold;
            else
                target = gateMode ? gateRange : std::min (gateRange, (gateThr - envDb)); // gate, or 1:2 expander
            gateGr += (target - gateGr) * (target < gateGr ? gateAtk : gateRel);
            gateGrMax = std::max (gateGrMax, gateGr);
            g -= gateGr;
        }

        if (compOn)
        {
            const float slope = ratio >= 20.5f ? 1.0f : 1.0f - 1.0f / std::max (1.0f, ratio);
            const float target = gainReduction (levelDb, compThr, slope, 2.0f);
            compGr += (target - compGr) * (target > compGr ? compAtk : compRel);
            compGrMax = std::max (compGrMax, compGr);
            g += makeup - compGr;
        }

        x *= std::pow (10.0f, g / 20.0f);
    }

    // DYN S-C: the EQ only shapes what the dynamics hear, not the audio.
    if (! dynSc && ! preDyn)
        eqSection (audio, x);

    const float y = x * gain;
    peak = std::max (peak, std::fabs (y));
    left += y * panL;
    right += y * panR;
    aux1 += y * aux1Gain;
    aux2 += y * aux2Gain;
    return y;
}

// ---------------------------------------------------------------------------
// Reverb
// ---------------------------------------------------------------------------

void Reverb::prepare (double sampleRate)
{
    sr = sampleRate;
    constexpr int combTunings[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
    constexpr int apTunings[4] = { 556, 441, 341, 225 };
    constexpr int spread = 23;
    const double k = sr / 44100.0;
    for (int i = 0; i < 8; ++i)
    {
        combL[(size_t) i].buf.assign ((size_t) std::max (1.0, combTunings[i] * k), 0.0f);
        combR[(size_t) i].buf.assign ((size_t) std::max (1.0, (combTunings[i] + spread) * k), 0.0f);
    }
    for (int i = 0; i < 4; ++i)
    {
        apL[(size_t) i].buf.assign ((size_t) std::max (1.0, apTunings[i] * k), 0.0f);
        apR[(size_t) i].buf.assign ((size_t) std::max (1.0, (apTunings[i] + spread) * k), 0.0f);
    }
    pre.assign ((size_t) (0.15 * sr) + 2, 0.0f);
    reset();
}

void Reverb::reset() noexcept
{
    for (auto* set : { &combL, &combR })
        for (auto& c : *set)
        {
            std::fill (c.buf.begin(), c.buf.end(), 0.0f);
            c.store = 0.0f;
            c.pos = 0;
        }
    for (auto* set : { &apL, &apR })
        for (auto& a : *set)
        {
            std::fill (a.buf.begin(), a.buf.end(), 0.0f);
            a.pos = 0;
        }
    std::fill (pre.begin(), pre.end(), 0.0f);
    prePos = 0;
}

void Reverb::set (float size, float damp, float preDelayMs) noexcept
{
    feedback = 0.7f + 0.28f * std::clamp (size, 0.0f, 1.0f);
    damping = 0.4f * std::clamp (damp, 0.0f, 1.0f);
    preDelay = std::min (pre.size() - 1, (size_t) (preDelayMs * 0.001 * sr));
}

void Reverb::process (float in, float& left, float& right) noexcept
{
    float x = in;
    if (! pre.empty())
    {
        pre[prePos] = in;
        const size_t read = (prePos + pre.size() - preDelay) % pre.size();
        x = pre[read];
        if (++prePos >= pre.size())
            prePos = 0;
    }

    x *= 0.015f;
    float l = 0.0f, r = 0.0f;
    for (size_t i = 0; i < 8; ++i)
    {
        l += combL[i].process (x, feedback, damping);
        r += combR[i].process (x, feedback, damping);
    }
    for (size_t i = 0; i < 4; ++i)
    {
        l = apL[i].process (l);
        r = apR[i].process (r);
    }
    left += l * 3.0f;
    right += r * 3.0f;
}

// ---------------------------------------------------------------------------
// Delay
// ---------------------------------------------------------------------------

void PingPongDelay::prepare (double sampleRate)
{
    sr = sampleRate;
    const auto n = (size_t) (4.2 * sr) + 2;
    bufL.assign (n, 0.0f);
    bufR.assign (n, 0.0f);
    reset();
}

void PingPongDelay::reset() noexcept
{
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    std::fill (bufR.begin(), bufR.end(), 0.0f);
    pos = 0;
    lpL = lpR = 0.0f;
}

void PingPongDelay::set (double seconds, float feedback, float toneHz) noexcept
{
    if (bufL.empty())
        return;
    delay = std::clamp ((size_t) (seconds * sr), (size_t) 1, bufL.size() - 1);
    fb = std::clamp (feedback, 0.0f, 0.95f);
    const double g = std::tan (kPi * std::min ((double) toneHz, sr * 0.45) / sr);
    toneG = (float) (g / (1.0 + g));
}

void PingPongDelay::process (float in, float& left, float& right) noexcept
{
    if (bufL.empty())
        return;
    const size_t read = (pos + bufL.size() - delay) % bufL.size();
    const float dl = bufL[read], dr = bufR[read];

    // Tone: a one-pole low-pass in each feedback path, so repeats get darker.
    lpL += (dl - lpL) * toneG;
    lpR += (dr - lpR) * toneG;

    bufL[pos] = in + lpR * fb; // left echoes, then bounces to the right
    bufR[pos] = lpL * fb;
    if (++pos >= bufL.size())
        pos = 0;

    left += dl;
    right += dr;
}

// ---------------------------------------------------------------------------
// Bus compressor
// ---------------------------------------------------------------------------

void BusCompressor::set (float thresholdDb, int ratioIndex, int attackIndex, int releaseIndex, float makeupDb) noexcept
{
    thr = thresholdDb;
    slope = 1.0f - 1.0f / kBusRatios[(size_t) std::clamp (ratioIndex, 0, 2)];
    atk = coefficient (kBusAttacks[(size_t) std::clamp (attackIndex, 0, 5)], sr);
    autoRelease = releaseIndex >= 4;
    rel = coefficient (autoRelease ? 0.1 : kBusReleases[(size_t) std::clamp (releaseIndex, 0, 3)], sr);
    slowAtk = coefficient (0.4, sr);
    slowRel = coefficient (1.5, sr);
    makeup = dbToGain (makeupDb);
}

void BusCompressor::process (float& left, float& right) noexcept
{
    const float levelDb = toDb (std::max (std::fabs (left), std::fabs (right)));
    const float target = gainReduction (levelDb, thr, slope, 4.0f);

    grFast += (target - grFast) * (target > grFast ? atk : rel);
    float gr = grFast;
    if (autoRelease)
    {
        // Program-dependent release: sustained compression recovers slowly, peaks quickly.
        grSlow += (target - grSlow) * (target > grSlow ? slowAtk : slowRel);
        gr = std::max (grFast, grSlow);
    }

    grMax = std::max (grMax, gr);
    const float g = std::pow (10.0f, -gr / 20.0f) * makeup;
    left *= g;
    right *= g;
}

// ---------------------------------------------------------------------------
// Mixer
// ---------------------------------------------------------------------------

void Mixer::prepare (double sampleRate)
{
    sr = sampleRate;
    for (auto& s : strips)
        s.prepare (sr);
    reverb.prepare (sr);
    delay.prepare (sr);
    bus.prepare (sr);
    update (defaultMixerSettings());
    reset();
}

void Mixer::reset() noexcept
{
    for (auto& s : strips)
        s.reset();
    reverb.reset();
    delay.reset();
    bus.reset();
    masterGain = master;
}

void Mixer::setTempo (double bpm) noexcept
{
    if (std::fabs (bpm - tempo) < 0.01 || bpm <= 0.0)
        return;
    tempo = bpm;
    delay.set (kDelayBeats[(size_t) delayDivision] * 60.0 / tempo, delayFeedback, delayTone);
}

void Mixer::update (const MixerSettings& s) noexcept
{
    bool anySolo = false;
    for (int i = 0; i < kNumStrips; ++i)
        anySolo = anySolo || s[(size_t) stripParam (i, StripParam::Solo)] >= 0.5f;

    for (int i = 0; i < kNumStrips; ++i)
    {
        const bool solo = s[(size_t) stripParam (i, StripParam::Solo)] >= 0.5f;
        const bool cut = s[(size_t) stripParam (i, StripParam::Cut)] >= 0.5f;
        strips[(size_t) i].update (&s[(size_t) stripParam (i, (StripParam) 0)], ! cut && (! anySolo || solo));
        if (i < kNumChannels)
            plugged[(size_t) i] = s[(size_t) stripParam (i, StripParam::Plugged)] >= 0.5f;
    }

    auto m = [&s] (MasterParam p) { return s[(size_t) masterParam (p)]; };
    reverb.set (m (MasterParam::ReverbSize), m (MasterParam::ReverbDamp), m (MasterParam::ReverbPre));
    reverbReturn = m (MasterParam::ReverbReturn) * m (MasterParam::ReverbReturn);
    delayDivision = clampIndex (m (MasterParam::DelayTime), 8);
    delayFeedback = m (MasterParam::DelayFeedback);
    delayTone = m (MasterParam::DelayTone);
    delay.set (kDelayBeats[(size_t) delayDivision] * 60.0 / tempo, delayFeedback, delayTone);
    delayReturn = m (MasterParam::DelayReturn) * m (MasterParam::DelayReturn);
    busOn = m (MasterParam::BusIn) >= 0.5f;
    bus.set (m (MasterParam::BusThreshold), clampIndex (m (MasterParam::BusRatio), 3),
             clampIndex (m (MasterParam::BusAttack), 6), clampIndex (m (MasterParam::BusRelease), 5),
             m (MasterParam::BusMakeup));
    master = dbToGain (m (MasterParam::Fader));
}

void Mixer::processFrame (const float* channels, float& left, float& right) noexcept
{
    float l = 0.0f, r = 0.0f, aux1 = 0.0f, aux2 = 0.0f, mixOut = 0.0f;

    for (int i = 0; i < kNumChannels; ++i)
    {
        if (plugged[(size_t) i])
            strips[(size_t) i].process (channels[i], l, r, aux1, aux2);
        else
        {
            mixOut += channels[i];
            strips[(size_t) i].process (0.0f, l, r, aux1, aux2); // keeps its meters falling
        }
    }
    strips[(size_t) kMixOutStrip].process (mixOut, l, r, aux1, aux2);

    float revL = 0.0f, revR = 0.0f, dlyL = 0.0f, dlyR = 0.0f;
    reverb.process (aux1, revL, revR);
    delay.process (aux2, dlyL, dlyR);
    l += revL * reverbReturn + dlyL * delayReturn;
    r += revR * reverbReturn + dlyR * delayReturn;

    if (busOn)
        bus.process (l, r);

    masterGain += (master - masterGain) * 0.001f;
    l *= masterGain;
    r *= masterGain;
    peakL = std::max (peakL, std::fabs (l));
    peakR = std::max (peakR, std::fabs (r));
    left = l;
    right = r;
}

void Mixer::publish (MixerMeters& m) noexcept
{
    for (int i = 0; i < kNumStrips; ++i)
    {
        auto& s = strips[(size_t) i];
        m.level[(size_t) i].store (s.takePeak(), std::memory_order_relaxed);
        m.compGr[(size_t) i].store (s.takeCompGr(), std::memory_order_relaxed);
        m.gateGr[(size_t) i].store (s.takeGateGr(), std::memory_order_relaxed);
    }
    m.masterL.store (peakL, std::memory_order_relaxed);
    m.masterR.store (peakR, std::memory_order_relaxed);
    m.busGr.store (bus.takeGr(), std::memory_order_relaxed);
    peakL = peakR = 0.0f;
}

} // namespace rk

// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "Constants.h"

#include <array>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

namespace rk
{
/* The outboard console the sampler is patched into.

   Each of the eight individual outputs feeds its own channel strip in the style of a
   British large-format console (4000 E/G series): line trim, phase, transformer drive,
   high- and low-pass filters, a compressor and an expander/gate, a four-band parametric EQ
   with the E (brown) or G (black) character, PRE DYN / SPLIT / DYN S-C routing, two aux
   sends, pan, solo, cut and a fader. An output that is not plugged in ("IND OUT" off) is
   summed into the sampler's mono Mix Out, which has a ninth strip of its own.

   Aux 1 returns a plate-like reverb, aux 2 a tempo-synced ping-pong delay. The master
   section has a stereo bus compressor and the master fader.

   Everything is described by a flat array of float parameters (MixerSettings), so the
   UI, project files and the audio thread share one representation. */

constexpr int kNumStrips = kNumChannels + 1; ///< eight individual outputs + Mix Out
constexpr int kMixOutStrip = kNumChannels;

#define RK_STRIP_PARAMS(X)                                                                   \
    X (Line,          "line",      "LINE",     -20.0f,    20.0f,     0.0f,  Linear)          \
    X (Phase,         "phase",     "PHASE",      0.0f,     1.0f,     0.0f,  Toggle)          \
    X (Drive,         "xfmr",      "XFMR",       0.0f,     1.0f,     0.0f,  Toggle)          \
    X (Hpf,           "hpf",       "HPF",       16.0f,   350.0f,    16.0f,  Log)             \
    X (Lpf,           "lpf",       "LPF",     3000.0f, 22000.0f, 22000.0f,  Log)             \
    X (FiltersIn,     "fltIn",     "FLT IN",     0.0f,     1.0f,     1.0f,  Toggle)          \
    X (Split,         "split",     "SPLIT",      0.0f,     1.0f,     0.0f,  Toggle)          \
    X (Ratio,         "ratio",     "RATIO",      1.0f,    21.0f,     4.0f,  Ratio)           \
    X (CompThreshold, "cmpThr",    "THRESH",    10.0f,   -20.0f,     0.0f,  Linear)          \
    X (CompRelease,   "cmpRel",    "RELEASE",    0.1f,     4.0f,     0.3f,  Log)             \
    X (CompFast,      "cmpFast",   "F.ATK",      0.0f,     1.0f,     0.0f,  Toggle)          \
    X (CompIn,        "cmpIn",     "CMP IN",     0.0f,     1.0f,     0.0f,  Toggle)          \
    X (GateThreshold, "gateThr",   "THRESH",   -30.0f,    10.0f,   -30.0f,  Linear)          \
    X (GateRange,     "gateRange", "RANGE",      0.0f,    40.0f,    20.0f,  Linear)          \
    X (GateRelease,   "gateRel",   "RELEASE",    0.1f,     4.0f,    0.25f,  Log)             \
    X (GateMode,      "gate",      "GATE",       0.0f,     1.0f,     0.0f,  Toggle)          \
    X (GateFast,      "gateFast",  "F.ATK",      0.0f,     1.0f,     0.0f,  Toggle)          \
    X (GateIn,        "gateIn",    "EXP IN",     0.0f,     1.0f,     0.0f,  Toggle)          \
    X (HfGain,        "hfGain",    "HF",       -15.0f,    15.0f,     0.0f,  Linear)          \
    X (HfFreq,        "hfFreq",    "kHz",     1500.0f, 16000.0f,  8000.0f,  Log)             \
    X (HfBell,        "hfBell",    "BELL",       0.0f,     1.0f,     0.0f,  Toggle)          \
    X (HmfGain,       "hmfGain",   "HMF",      -15.0f,    15.0f,     0.0f,  Linear)          \
    X (HmfFreq,       "hmfFreq",   "kHz",      600.0f,  7000.0f,  2500.0f,  Log)             \
    X (HmfQ,          "hmfQ",      "Q",          0.4f,     3.0f,     1.0f,  Log)             \
    X (LmfGain,       "lmfGain",   "LMF",      -15.0f,    15.0f,     0.0f,  Linear)          \
    X (LmfFreq,       "lmfFreq",   "kHz",      200.0f,  2500.0f,   600.0f,  Log)             \
    X (LmfQ,          "lmfQ",      "Q",          0.4f,     3.0f,     1.0f,  Log)             \
    X (LfGain,        "lfGain",    "LF",       -15.0f,    15.0f,     0.0f,  Linear)          \
    X (LfFreq,        "lfFreq",    "Hz",        30.0f,   450.0f,   100.0f,  Log)             \
    X (LfBell,        "lfBell",    "BELL",       0.0f,     1.0f,     0.0f,  Toggle)          \
    X (EqIn,          "eqIn",      "EQ IN",      0.0f,     1.0f,     1.0f,  Toggle)          \
    X (EqBlack,       "eqBlack",   "BLK",        0.0f,     1.0f,     0.0f,  Toggle)          \
    X (PreDyn,        "preDyn",    "PRE DYN",    0.0f,     1.0f,     0.0f,  Toggle)          \
    X (DynSc,         "dynSc",     "DYN S-C",    0.0f,     1.0f,     0.0f,  Toggle)          \
    X (Aux1,          "aux1",      "REVERB",     0.0f,     1.0f,     0.0f,  Linear)          \
    X (Aux2,          "aux2",      "DELAY",      0.0f,     1.0f,     0.0f,  Linear)          \
    X (Pan,           "pan",       "PAN",       -1.0f,     1.0f,     0.0f,  Linear)          \
    X (Fader,         "fader",     "FADER",    -90.0f,    10.0f,     0.0f,  Fader)           \
    X (Solo,          "solo",      "SOLO",       0.0f,     1.0f,     0.0f,  Toggle)          \
    X (Cut,           "cut",       "CUT",        0.0f,     1.0f,     0.0f,  Toggle)          \
    X (Plugged,       "indOut",    "IND OUT",    0.0f,     1.0f,     1.0f,  Toggle)

#define RK_MASTER_PARAMS(X)                                                                  \
    X (ReverbSize,    "revSize",   "SIZE",       0.0f,     1.0f,     0.6f,  Linear)          \
    X (ReverbDamp,    "revDamp",   "DAMP",       0.0f,     1.0f,     0.45f, Linear)          \
    X (ReverbPre,     "revPre",    "PRE-DLY",    0.0f,   120.0f,    12.0f,  Linear)          \
    X (ReverbReturn,  "revRet",    "RETURN",     0.0f,     1.0f,     0.7f,  Linear)          \
    X (DelayTime,     "dlyTime",   "TIME",       0.0f,     7.0f,     3.0f,  Choice)          \
    X (DelayFeedback, "dlyFb",     "FEEDBACK",   0.0f,     0.9f,    0.35f,  Linear)          \
    X (DelayTone,     "dlyTone",   "TONE",    1000.0f, 12000.0f,  5000.0f,  Log)             \
    X (DelayReturn,   "dlyRet",    "RETURN",     0.0f,     1.0f,     0.6f,  Linear)          \
    X (BusThreshold,  "busThr",    "THRESH",     0.0f,   -30.0f,   -10.0f,  Linear)          \
    X (BusRatio,      "busRatio",  "RATIO",      0.0f,     2.0f,     1.0f,  Choice)          \
    X (BusAttack,     "busAtk",    "ATTACK",     0.0f,     5.0f,     5.0f,  Choice)          \
    X (BusRelease,    "busRel",    "RELEASE",    0.0f,     4.0f,     4.0f,  Choice)          \
    X (BusMakeup,     "busMakeup", "MAKE-UP",    0.0f,    15.0f,     0.0f,  Linear)          \
    X (BusIn,         "busIn",     "COMP IN",    0.0f,     1.0f,     0.0f,  Toggle)          \
    X (Fader,         "master",    "MASTER",   -90.0f,    10.0f,     0.0f,  Fader)

enum class StripParam : int
{
#define RK_ENUM(name, key, label, lo, hi, def, kind) name,
    RK_STRIP_PARAMS (RK_ENUM)
#undef RK_ENUM
    Count
};

enum class MasterParam : int
{
#define RK_ENUM(name, key, label, lo, hi, def, kind) name,
    RK_MASTER_PARAMS (RK_ENUM)
#undef RK_ENUM
    Count
};

constexpr int kStripParams = (int) StripParam::Count;
constexpr int kMasterParams = (int) MasterParam::Count;
constexpr int kNumMixerParams = kNumStrips * kStripParams + kMasterParams;

constexpr int stripParam (int strip, StripParam p) noexcept { return strip * kStripParams + (int) p; }
constexpr int masterParam (MasterParam p) noexcept { return kNumStrips * kStripParams + (int) p; }

/** How a parameter's value maps to a control's 0…1 position. For Linear parameters `min`
    may be greater than `max`: turning clockwise then lowers the value (thresholds). */
enum class ParamKind : uint8_t { Linear, Log, Toggle, Choice, Ratio, Fader };

struct ParamInfo
{
    const char* key;    ///< stable name used in project files
    const char* label;  ///< legend
    float min, max, def;
    ParamKind kind;
};

const ParamInfo& mixerParamInfo (int id) noexcept;
/** Strip parameters of strip `s` share their info with strip 0's. */
inline int mixerParamStrip (int id) noexcept { return id < kNumStrips * kStripParams ? id / kStripParams : -1; }

using MixerSettings = std::array<float, kNumMixerParams>;
MixerSettings defaultMixerSettings();

float mixerParamToPosition (int id, float value) noexcept;
float mixerPositionToParam (int id, float position) noexcept;
int mixerParamSteps (int id) noexcept; ///< number of positions for Choice/Toggle, 0 = continuous
std::string formatMixerParam (int id, float value);
std::string choiceLabel (int id, int index);

/** Fader travel 0…1 ↔ dB with the console's scale (+10 … -∞). */
float faderPositionToDb (float position) noexcept;
float faderDbToPosition (float db) noexcept;
inline float dbToGain (float db) noexcept { return db <= -89.0f ? 0.0f : std::pow (10.0f, db / 20.0f); }

/** Meter readings published by the audio thread. */
struct MixerMeters
{
    std::array<std::atomic<float>, kNumStrips> level {};    ///< post-fader peak, linear
    std::array<std::atomic<float>, kNumStrips> compGr {};   ///< dB of gain reduction
    std::array<std::atomic<float>, kNumStrips> gateGr {};
    std::atomic<float> masterL { 0.0f }, masterR { 0.0f };
    std::atomic<float> busGr { 0.0f };
};

// ---------------------------------------------------------------------------
// Building blocks
// ---------------------------------------------------------------------------

struct Biquad
{
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    inline float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0.0f; }
    void setCoefficients (const Biquad& c) noexcept { b0 = c.b0; b1 = c.b1; b2 = c.b2; a1 = c.a1; a2 = c.a2; }

    static Biquad lowPass (double sr, double f, double q);
    static Biquad highPass (double sr, double f, double q);
    static Biquad highPass1 (double sr, double f);
    static Biquad peak (double sr, double f, double q, double gainDb);
    static Biquad lowShelf (double sr, double f, double q, double gainDb);
    static Biquad highShelf (double sr, double f, double q, double gainDb);
};

/** Filters + four EQ bands; one instance in the audio path, one for the side-chain. */
struct EqChain
{
    std::array<Biquad, 3> filters {}; ///< HPF (1st + 2nd order = 18 dB/oct), LPF (12 dB/oct)
    std::array<Biquad, 4> bands {};
    bool hpfOn = false, lpfOn = false, eqOn = false;

    void processFilters (float& x) noexcept
    {
        if (hpfOn)
            x = filters[1].process (filters[0].process (x));
        if (lpfOn)
            x = filters[2].process (x);
    }
    void processBands (float& x) noexcept
    {
        if (eqOn)
            for (auto& b : bands)
                x = b.process (x);
    }
    void reset() noexcept
    {
        for (auto& f : filters) f.reset();
        for (auto& b : bands) b.reset();
    }
};

class ChannelStrip
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    /** `p` points at this strip's kStripParams values. */
    void update (const float* p, bool audible) noexcept;

    /** Returns the post-fader mono signal; adds to the aux sends. */
    float process (float x, float& left, float& right, float& aux1, float& aux2) noexcept;

    float takePeak() noexcept { const float p = peak; peak = 0.0f; return p; }
    float takeCompGr() noexcept { const float g = compGrMax; compGrMax = 0.0f; return g; }
    float takeGateGr() noexcept { const float g = gateGrMax; gateGrMax = 0.0f; return g; }

private:
    double sr = 44100.0;
    EqChain audio, side;
    // settings
    float trim = 1.0f;
    bool drive = false, split = false, preDyn = false, dynSc = false, filtersOn = false;
    bool compOn = false, gateOn = false, gateMode = false;
    float ratio = 4.0f, compThr = 0.0f, makeup = 0.0f;
    float compAtk = 0.0f, compRel = 0.0f;
    float gateThr = -30.0f, gateRange = 20.0f, gateAtk = 0.0f, gateRel = 0.0f;
    float targetGain = 1.0f, targetL = 1.0f, targetR = 1.0f, targetAux1 = 0.0f, targetAux2 = 0.0f;
    // state
    float gain = 1.0f, panL = 1.0f, panR = 1.0f, aux1Gain = 0.0f, aux2Gain = 0.0f, smooth = 0.001f;
    float compGr = 0.0f, gateGr = 0.0f, gateEnv = 0.0f;
    int gateHold = 0, holdSamples = 0;
    float peak = 0.0f, compGrMax = 0.0f, gateGrMax = 0.0f;
};

/** Freeverb-style stereo reverb (public-domain algorithm by Jezar at Dreampoint). */
class Reverb
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void set (float size, float damp, float preDelayMs) noexcept;
    void process (float in, float& left, float& right) noexcept;

private:
    struct Comb
    {
        std::vector<float> buf;
        size_t pos = 0;
        float store = 0.0f;
        inline float process (float x, float fb, float damp) noexcept
        {
            const float out = buf[pos];
            store = out * (1.0f - damp) + store * damp;
            buf[pos] = x + store * fb;
            if (++pos >= buf.size()) pos = 0;
            return out;
        }
    };
    struct Allpass
    {
        std::vector<float> buf;
        size_t pos = 0;
        inline float process (float x) noexcept
        {
            const float b = buf[pos];
            buf[pos] = x + b * 0.5f;
            if (++pos >= buf.size()) pos = 0;
            return b - x;
        }
    };
    std::array<Comb, 8> combL, combR;
    std::array<Allpass, 4> apL, apR;
    std::vector<float> pre;
    size_t prePos = 0, preDelay = 0;
    float feedback = 0.84f, damping = 0.2f;
    double sr = 44100.0;
};

/** Tempo-synced ping-pong delay with a tone control in the feedback path. */
class PingPongDelay
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void set (double seconds, float feedback, float toneHz) noexcept;
    void process (float in, float& left, float& right) noexcept;

private:
    std::vector<float> bufL, bufR;
    size_t pos = 0, delay = 1;
    float fb = 0.3f, toneG = 0.5f, lpL = 0.0f, lpR = 0.0f;
    double sr = 44100.0;
};

/** Stereo-linked VCA bus compressor with the classic stepped controls. */
class BusCompressor
{
public:
    void prepare (double sampleRate) noexcept { sr = sampleRate; reset(); }
    void reset() noexcept { grFast = grSlow = 0.0f; }
    void set (float thresholdDb, int ratioIndex, int attackIndex, int releaseIndex, float makeupDb) noexcept;
    void process (float& left, float& right) noexcept;
    float takeGr() noexcept { const float g = grMax; grMax = 0.0f; return g; }

private:
    double sr = 44100.0;
    float thr = -10.0f, slope = 0.75f, atk = 0.0f, rel = 0.0f, slowAtk = 0.0f, slowRel = 0.0f, makeup = 1.0f;
    bool autoRelease = true;
    float grFast = 0.0f, grSlow = 0.0f, grMax = 0.0f;
};

/** The whole console. Audio thread only, apart from prepare(). */
class Mixer
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void update (const MixerSettings& settings) noexcept;
    void setTempo (double bpm) noexcept;

    /** `channels` holds the sampler's kNumChannels output signals. */
    void processFrame (const float* channels, float& left, float& right) noexcept;
    void publish (MixerMeters& meters) noexcept;

private:
    double sr = 44100.0, tempo = 90.0;
    std::array<ChannelStrip, kNumStrips> strips {};
    std::array<bool, kNumChannels> plugged {};
    Reverb reverb;
    PingPongDelay delay;
    BusCompressor bus;
    bool busOn = false;
    int delayDivision = 3;
    float delayFeedback = 0.35f, delayTone = 5000.0f;
    float reverbReturn = 0.5f, delayReturn = 0.4f, master = 1.0f, masterGain = 1.0f;
    float peakL = 0.0f, peakR = 0.0f;
};

} // namespace rk

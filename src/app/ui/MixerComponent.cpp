// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "MixerComponent.h"

#include "RK1200Assets.h"
#include "RkLookAndFeel.h"

namespace rk
{
namespace
{
const juce::Colour kInk { 0xffe8e6de };       // printed legends
const juce::Colour kInkDim { 0xffa9aaa6 };
const juce::Colour kRule { 0xff8d9094 };
const juce::Colour kLampGreen { 0xff62e38a };
const juce::Colour kLampRed { 0xffff5a46 };
const juce::Colour kLampYellow { 0xffffc93c };
const juce::Colour kLampWhite { 0xffdfe9ff };

juce::Image resourceImage (const juce::String& name)
{
    int size = 0;
    if (const auto* data = RK1200Assets::getNamedResource (name.toRawUTF8(), size))
        return juce::ImageCache::getFromMemory (data, size);
    return {};
}

/** Soft shadows can reach the edge of a sprite tile: fade each tile out towards an ellipse. */
juce::Image feather (const juce::Image& source, int tiles, float fadeStart = 0.8f)
{
    if (! source.isValid() || tiles <= 0)
        return source;
    auto img = source.convertedToFormat (juce::Image::ARGB).createCopy();
    const int w = img.getWidth(), tileH = img.getHeight() / tiles;
    juce::Image::BitmapData data (img, juce::Image::BitmapData::readWrite);
    for (int y = 0; y < img.getHeight(); ++y)
    {
        const float dy = ((float) (y % tileH) + 0.5f - tileH * 0.5f) / (tileH * 0.5f);
        for (int x = 0; x < w; ++x)
        {
            const float dx = ((float) x + 0.5f - w * 0.5f) / (w * 0.5f);
            const float r = std::sqrt (dx * dx + dy * dy);
            if (r <= fadeStart)
                continue;
            const float k = juce::jlimit (0.0f, 1.0f, (1.0f - r) / (1.0f - fadeStart));
            auto* p = data.getPixelPointer (x, y);
            for (int c = 0; c < 4; ++c)
                p[c] = (juce::uint8) std::lround (p[c] * k * k);
        }
    }
    return img;
}

juce::Font legendFont (float size, bool bold)
{
    return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain))
        .withHorizontalScale (0.88f);
}

float textWidth (const juce::Font& f, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidth (f, text);
}

float num (const juce::var& v, const char* key, float fallback)
{
    return v.hasProperty (key) ? (float) static_cast<double> (v[key]) : fallback;
}

const char* filterName (int strip)
{
    if (strip == kMixOutStrip) return "MIX OUT";
    if (strip < 2) return "DYN FILTER";
    if (strip < 6) return "FIXED FILTER";
    return "NO FILTER";
}

float signalDb (float linear) { return linear > 1.0e-6f ? 20.0f * std::log10 (linear) : -120.0f; }
} // namespace

juce::Rectangle<float> MixerComponent::Control::bounds() const
{
    switch (kind)
    {
        case Kind::Knob:   return juce::Rectangle<float> (64.0f, 64.0f).withCentre (centre);
        case Kind::Button: return juce::Rectangle<float> (62.0f, 40.0f).withCentre (centre);
        case Kind::Fader:  return { centre.x - 32.0f, top - 36.0f, 64.0f, bottom - top + 72.0f };
    }
    return {};
}

// ---------------------------------------------------------------------------
// Construction and layout
// ---------------------------------------------------------------------------

MixerComponent::MixerComponent (Controller& controller) : ctl (controller)
{
    setOpaque (true);
    setRepaintsOnMouseActivity (false);

    const auto layout = juce::JSON::parse (juce::String::fromUTF8 (RK1200Assets::mixer_layout_json,
                                                                   RK1200Assets::mixer_layout_jsonSize));
    designW = num (layout["design"], "width", designW);
    designH = num (layout["design"], "height", designH);
    margin = num (layout, "margin", margin);
    stripW = num (layout, "stripWidth", stripW);
    masterW = num (layout, "masterWidth", masterW);
    knobSize = num (layout, "knob", knobSize);
    btnW = num (layout["button"], "w", btnW);
    btnH = num (layout["button"], "h", btnH);
    faderOffset = num (layout["fader"], "offset", faderOffset);
    faderTop = num (layout["fader"], "top", faderTop);
    faderBottom = num (layout["fader"], "bottom", faderBottom);
    capW = num (layout["fader"], "capWidth", capW);
    capH = num (layout["fader"], "capHeight", capH);
    masterFaderOffset = num (layout["masterFader"], "offset", masterFaderOffset);

    console = resourceImage ("mixer_console_jpg");
    for (const char* c : { "grey", "white", "red", "green", "blue", "brown", "black" })
        knobs[c] = feather (resourceImage (juce::String ("mixer_knob_") + c + "_png"), knobFrames);
    for (const char* c : { "grey", "red" })
    {
        buttonsUp[c] = resourceImage (juce::String ("mixer_button_") + c + "_up_png");
        buttonsDown[c] = resourceImage (juce::String ("mixer_button_") + c + "_down_png");
    }
    faderCap = resourceImage ("mixer_fader_cap_png");

    buildLayout();
    for (int i = 0; i < kNumMixerParams; ++i)
        lastValues[(size_t) i] = value (i);
    startTimerHz (30);
}

MixerComponent::~MixerComponent() = default;

void MixerComponent::buildLayout()
{
    controls.reserve (512);
    for (int s = 0; s < kNumStrips; ++s)
        addStrip (s, margin + (float) s * stripW);
    addMaster (margin + (float) kNumStrips * stripW);
}

void MixerComponent::addStrip (int strip, float x0)
{
    const float c0 = x0 + 32.0f, c1 = x0 + 86.0f, c2 = x0 + 140.0f;
    auto id = [strip] (StripParam p) { return stripParam (strip, p); };
    auto title = [&] (const juce::String& t, float y) {
        legends.push_back ({ t, { x0 + 12.0f, y - 8.0f, stripW - 24.0f, 16.0f }, 12.5f, true, juce::Justification::centredLeft });
        const float tw = textWidth (legendFont (12.5f, true), t);
        rules.push_back ({ x0 + 18.0f + tw, x0 + stripW - 12.0f, y });
    };
    auto knob = [&] (StripParam p, float x, float y, const char* colour, const juce::String& label, bool bipolar = false) {
        controls.push_back ({ Kind::Knob, id (p), { x, y }, label, colour, {} });
        legends.push_back ({ label, { x - 28.0f, y + 25.0f, 56.0f, 14.0f }, 11.5f, false, juce::Justification::centred });
        knobTicks.push_back ({ { x, y }, bipolar, 0 });
    };
    auto button = [&] (StripParam p, float x, float y, const juce::String& label, juce::Colour lamp, const char* colour = "grey") {
        controls.push_back ({ Kind::Button, id (p), { x, y }, label, colour, lamp });
    };

    // Header: output number, which filter that output has on the sampler, the IND OUT jack.
    legends.push_back ({ strip == kMixOutStrip ? juce::String ("MIX") : juce::String (strip + 1),
                         { x0 + 12.0f, 12.0f, 70.0f, 30.0f }, strip == kMixOutStrip ? 24.0f : 30.0f, true,
                         juce::Justification::centredLeft });
    legends.push_back ({ filterName (strip), { x0 + 12.0f, 40.0f, 110.0f, 13.0f }, 10.5f, false, juce::Justification::centredLeft });
    if (strip != kMixOutStrip)
        button (StripParam::Plugged, c2, 27.0f, "IND OUT", kLampYellow);

    title ("INPUT", 66.0f);
    knob (StripParam::Line, c0, 98.0f, "grey", "LINE", true);
    button (StripParam::Phase, c1, 98.0f, juce::String::fromUTF8 ("\xc3\x98"), kLampWhite, "red");
    button (StripParam::Drive, c2, 98.0f, "XFMR", kLampYellow);

    title ("FILTERS", 146.0f);
    knob (StripParam::Hpf, c0, 178.0f, "white", "HPF");
    knob (StripParam::Lpf, c1, 178.0f, "white", "LPF");
    button (StripParam::FiltersIn, c2, 167.0f, "FLT IN", kLampGreen);
    button (StripParam::Split, c2, 192.0f, "SPLIT", kLampYellow);

    title ("COMPRESSOR", 226.0f);
    knob (StripParam::Ratio, c0, 258.0f, "grey", "RATIO");
    knob (StripParam::CompThreshold, c1, 258.0f, "grey", "THRESH");
    knob (StripParam::CompRelease, c2, 258.0f, "grey", "RELEASE");
    button (StripParam::CompFast, c0, 308.0f, "F.ATK", kLampYellow);
    button (StripParam::CompIn, c2, 308.0f, "CMP IN", kLampGreen);

    title ("EXPANDER / GATE", 332.0f);
    knob (StripParam::GateThreshold, c0, 364.0f, "green", "THRESH");
    knob (StripParam::GateRange, c1, 364.0f, "green", "RANGE");
    knob (StripParam::GateRelease, c2, 364.0f, "grey", "RELEASE");
    button (StripParam::GateMode, c0, 414.0f, "GATE", kLampYellow);
    button (StripParam::GateFast, c1, 414.0f, "F.ATK", kLampYellow);
    button (StripParam::GateIn, c2, 414.0f, "EXP IN", kLampGreen);

    title ("EQUALISER", 438.0f);
    eqPanels.push_back ({ x0 + 6.0f, 448.0f, stripW - 12.0f, 286.0f });
    knob (StripParam::HfGain, c0, 476.0f, "red", "HF dB", true);
    knob (StripParam::HfFreq, c1, 476.0f, "red", "kHz");
    button (StripParam::HfBell, c2, 476.0f, "BELL", kLampYellow);
    knob (StripParam::HmfGain, c0, 538.0f, "green", "HMF dB", true);
    knob (StripParam::HmfFreq, c1, 538.0f, "green", "kHz");
    knob (StripParam::HmfQ, c2, 538.0f, "green", "Q");
    knob (StripParam::LmfGain, c0, 600.0f, "blue", "LMF dB", true);
    knob (StripParam::LmfFreq, c1, 600.0f, "blue", "kHz");
    knob (StripParam::LmfQ, c2, 600.0f, "blue", "Q");
    knob (StripParam::LfGain, c0, 662.0f, "brown", "LF dB", true);
    knob (StripParam::LfFreq, c1, 662.0f, "brown", "Hz");
    button (StripParam::LfBell, c2, 662.0f, "BELL", kLampYellow);
    button (StripParam::EqIn, x0 + 24.0f, 717.0f, "EQ IN", kLampGreen);
    button (StripParam::EqBlack, x0 + 65.0f, 717.0f, "BLK", kLampWhite);
    button (StripParam::PreDyn, x0 + 106.0f, 717.0f, "PRE DYN", kLampYellow);
    button (StripParam::DynSc, x0 + 147.0f, 717.0f, "DYN SC", kLampYellow);

    title ("AUX / PAN", 752.0f);
    knob (StripParam::Aux1, c0, 784.0f, "white", "REVERB");
    knob (StripParam::Aux2, c1, 784.0f, "white", "DELAY");
    knob (StripParam::Pan, c2, 784.0f, "black", "PAN", true);

    // Fader, solo / cut, meters.
    const float fx = x0 + stripW * 0.5f + faderOffset;
    Control fader { Kind::Fader, id (StripParam::Fader), { fx, faderTop }, "FADER", "", {} };
    fader.top = faderTop;
    fader.bottom = faderBottom;
    controls.push_back (fader);
    faderScales.push_back ({ { fx, faderTop }, faderBottom - faderTop });
    button (StripParam::Solo, x0 + 140.0f, faderTop + 2.0f, "SOLO", kLampYellow);
    button (StripParam::Cut, x0 + 140.0f, faderTop + 30.0f, "CUT", kLampRed);

    const float my = faderTop + 58.0f, mh = faderBottom - my;
    meters.push_back ({ MeterKind::Signal, strip, { x0 + 106.0f, my, 12.0f, mh } });
    meters.push_back ({ MeterKind::CompGr, strip, { x0 + 136.0f, my, 10.0f, mh * 0.43f } });
    meters.push_back ({ MeterKind::GateGr, strip, { x0 + 136.0f, my + mh * 0.55f, 10.0f, mh * 0.43f } });
    legends.push_back ({ "C", { x0 + 148.0f, my, 14.0f, 12.0f }, 9.5f, true, juce::Justification::centred });
    legends.push_back ({ "G", { x0 + 148.0f, my + mh * 0.55f, 14.0f, 12.0f }, 9.5f, true, juce::Justification::centred });
}

void MixerComponent::addMaster (float x0)
{
    const float cols[4] = { x0 + 36.0f, x0 + 92.0f, x0 + 148.0f, x0 + 204.0f };
    auto id = [] (MasterParam p) { return masterParam (p); };
    auto title = [&] (const juce::String& t, float y) {
        legends.push_back ({ t, { x0 + 12.0f, y - 8.0f, masterW - 24.0f, 16.0f }, 12.5f, true, juce::Justification::centredLeft });
        const float tw = textWidth (legendFont (12.5f, true), t);
        rules.push_back ({ x0 + 18.0f + tw, x0 + masterW - 12.0f, y });
    };
    auto knob = [&] (MasterParam p, float x, float y, const char* colour, const juce::String& label, int steps = 0) {
        controls.push_back ({ Kind::Knob, id (p), { x, y }, label, colour, {} });
        legends.push_back ({ label, { x - 30.0f, y + 25.0f, 60.0f, 14.0f }, 11.5f, false, juce::Justification::centred });
        knobTicks.push_back ({ { x, y }, false, steps });
    };

    legends.push_back ({ "MASTER", { x0 + 12.0f, 12.0f, 200.0f, 30.0f }, 24.0f, true, juce::Justification::centredLeft });
    legends.push_back ({ "RK CONSOLE  4K", { x0 + 12.0f, 40.0f, 200.0f, 13.0f }, 10.5f, false, juce::Justification::centredLeft });

    title ("AUX 1  REVERB", 66.0f);
    knob (MasterParam::ReverbSize, cols[0], 98.0f, "white", "SIZE");
    knob (MasterParam::ReverbDamp, cols[1], 98.0f, "white", "DAMP");
    knob (MasterParam::ReverbPre, cols[2], 98.0f, "white", "PRE-DLY");
    knob (MasterParam::ReverbReturn, cols[3], 98.0f, "grey", "RETURN");

    title ("AUX 2  DELAY", 146.0f);
    knob (MasterParam::DelayTime, cols[0], 178.0f, "black", "TIME", 8);
    knob (MasterParam::DelayFeedback, cols[1], 178.0f, "white", "FEEDBACK");
    knob (MasterParam::DelayTone, cols[2], 178.0f, "white", "TONE");
    knob (MasterParam::DelayReturn, cols[3], 178.0f, "grey", "RETURN");

    title ("BUS COMPRESSOR", 226.0f);
    knob (MasterParam::BusThreshold, cols[0], 258.0f, "grey", "THRESH");
    knob (MasterParam::BusRatio, cols[1], 258.0f, "black", "RATIO", 3);
    knob (MasterParam::BusAttack, cols[2], 258.0f, "black", "ATTACK", 6);
    knob (MasterParam::BusRelease, cols[3], 258.0f, "black", "RELEASE", 5);
    knob (MasterParam::BusMakeup, cols[0], 326.0f, "grey", "MAKE-UP");
    controls.push_back ({ Kind::Button, id (MasterParam::BusIn), { cols[0], 384.0f }, "COMP IN", "grey", kLampGreen });
    needles.push_back ({ 2, { x0 + 76.0f, 302.0f, 158.0f, 96.0f } });

    title ("OUTPUT", 424.0f);
    needles.push_back ({ 0, { x0 + 24.0f, 440.0f, 200.0f, 128.0f } });
    needles.push_back ({ 1, { x0 + 24.0f, 582.0f, 200.0f, 128.0f } });
    legends.push_back ({ "L", { x0 + 30.0f, 548.0f, 20.0f, 14.0f }, 11.0f, true, juce::Justification::centred });
    legends.push_back ({ "R", { x0 + 30.0f, 690.0f, 20.0f, 14.0f }, 11.0f, true, juce::Justification::centred });

    const float fx = x0 + masterW * 0.5f + masterFaderOffset;
    Control fader { Kind::Fader, id (MasterParam::Fader), { fx, faderTop }, "MASTER", "", {} };
    fader.top = faderTop;
    fader.bottom = faderBottom;
    controls.push_back (fader);
    faderScales.push_back ({ { fx, faderTop }, faderBottom - faderTop });
    meters.push_back ({ MeterKind::Master, 0, { x0 + 150.0f, faderTop + 20.0f, 12.0f, faderBottom - faderTop - 20.0f } });
    meters.push_back ({ MeterKind::Master, 1, { x0 + 176.0f, faderTop + 20.0f, 12.0f, faderBottom - faderTop - 20.0f } });
    legends.push_back ({ "L", { x0 + 149.0f, faderTop - 4.0f, 14.0f, 14.0f }, 11.0f, true, juce::Justification::centred });
    legends.push_back ({ "R", { x0 + 175.0f, faderTop - 4.0f, 14.0f, 14.0f }, 11.0f, true, juce::Justification::centred });
}

void MixerComponent::resized()
{
    // Fit the whole console in any window shape (maximised, full screen), centred.
    scale = juce::jmin ((float) getWidth() / designW, (float) getHeight() / designH);
    offset = { ((float) getWidth() - designW * scale) * 0.5f, ((float) getHeight() - designH * scale) * 0.5f };
    renderBackground();
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------

void MixerComponent::renderBackground()
{
    if (getWidth() <= 0 || getHeight() <= 0)
        return;
    float ds = 1.0f;
    if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
        ds = (float) d->scale;
    background = juce::Image (juce::Image::RGB, juce::roundToInt (getWidth() * ds), juce::roundToInt (getHeight() * ds), true);
    juce::Graphics g (background);
    g.fillAll (juce::Colour (0xff141516));
    g.addTransform (view().scaled (ds));
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    if (console.isValid())
        g.drawImage (console, { 0.0f, 0.0f, designW, designH });
    drawBackgroundLegends (g);
}

void MixerComponent::drawBackgroundLegends (juce::Graphics& g)
{
    // EQ blocks: a slightly darker inset, as on the console.
    for (const auto& r : eqPanels)
    {
        g.setColour (juce::Colours::black.withAlpha (0.16f));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawRoundedRectangle (r, 5.0f, 1.0f);
    }

    for (const auto& r : rules)
    {
        g.setColour (kRule.withAlpha (0.75f));
        g.fillRect (r.x0, r.y - 0.6f, r.x1 - r.x0, 1.2f);
    }

    for (const auto& l : legends)
    {
        g.setFont (legendFont (l.size, l.bold));
        g.setColour (kInk.withAlpha (0.92f));
        g.drawFittedText (l.text, l.area.toNearestInt(), l.just, 1, 0.8f);
    }

    // Knob scales.
    for (const auto& t : knobTicks)
    {
        const int n = t.steps > 0 ? t.steps : 11;
        for (int i = 0; i < n; ++i)
        {
            const float a = juce::degreesToRadians (-150.0f + 300.0f * (float) i / (float) (n - 1));
            const bool major = i == 0 || i == n - 1 || (t.bipolar && i == n / 2) || t.steps > 0;
            const float r0 = 21.5f, r1 = major ? 26.0f : 24.5f;
            const juce::Point<float> d (std::sin (a), -std::cos (a));
            g.setColour (kInk.withAlpha (major ? 0.85f : 0.55f));
            g.drawLine ({ t.centre + d * r0, t.centre + d * r1 }, major ? 1.4f : 1.0f);
        }
    }

    // Fader scales: +10 … -inf in the console's markings.
    static const std::pair<float, const char*> marks[] = { { 10.0f, "10" }, { 5.0f, "5" }, { 0.0f, "0" }, { -5.0f, "5" },
                                                          { -10.0f, "10" }, { -20.0f, "20" }, { -30.0f, "30" },
                                                          { -40.0f, "40" }, { -60.0f, "60" }, { -90.0f, "-" } };
    for (const auto& [slot, travel] : faderScales)
    {
        for (const auto& [db, text] : marks)
        {
            const float y = slot.y + travel * (1.0f - faderDbToPosition (db));
            g.setColour (kInk.withAlpha (db == 0.0f ? 0.95f : 0.7f));
            g.fillRect (slot.x - 30.0f, y - 0.6f, 12.0f, db == 0.0f ? 1.8f : 1.2f);
            g.setFont (legendFont (9.5f, db == 0.0f));
            g.drawText (db <= -89.0f ? juce::String::fromUTF8 ("\xe2\x88\x9e") : juce::String (text),
                        juce::Rectangle<float> (slot.x - 52.0f, y - 6.0f, 20.0f, 12.0f), juce::Justification::centredRight);
        }
    }

    // Meter scales.
    for (const auto& m : meters)
    {
        if (m.kind != MeterKind::Signal)
            continue;
        g.setFont (legendFont (8.5f, false));
        g.setColour (kInkDim);
        const float step = m.area.getHeight() / 12.0f;
        for (const auto& [i, text] : { std::pair<int, const char*> { 0, "0" }, { 2, "6" }, { 4, "12" }, { 8, "24" }, { 11, "42" } })
            g.drawText (text, juce::Rectangle<float> (m.area.getX() - 22.0f, m.area.getY() + step * ((float) i + 0.5f) - 6.0f, 18.0f, 12.0f),
                        juce::Justification::centredRight);
    }
}

void MixerComponent::paint (juce::Graphics& g)
{
    if (background.isValid())
        g.drawImage (background, getLocalBounds().toFloat());
    else
        g.fillAll (juce::Colour (0xff1c1d1f));

    g.addTransform (view());
    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);

    for (const auto& c : controls)
        if (g.clipRegionIntersects (c.bounds().getSmallestIntegerContainer()))
            drawControl (g, c);
    for (const auto& m : meters)
        if (g.clipRegionIntersects (m.area.expanded (4.0f).getSmallestIntegerContainer()))
            drawMeter (g, m);
    for (const auto& n : needles)
        if (g.clipRegionIntersects (n.area.getSmallestIntegerContainer()))
            drawNeedle (g, n);
    drawBubble (g);
}

void MixerComponent::drawControl (juce::Graphics& g, const Control& c)
{
    const float pos = position (c);
    switch (c.kind)
    {
        case Kind::Knob:
        {
            const auto& img = knobs[c.colour];
            const float span = knobSize * 1.6f;
            if (img.isValid())
            {
                const int px = img.getWidth();
                const int frame = juce::jlimit (0, knobFrames - 1, juce::roundToInt (pos * (float) (knobFrames - 1)));
                g.drawImage (img, juce::roundToInt (c.centre.x - span / 2), juce::roundToInt (c.centre.y - span / 2),
                             juce::roundToInt (span), juce::roundToInt (span), 0, frame * px, px, px);
            }
            else
            {
                g.setColour (juce::Colour (0xff2c2e31));
                g.fillEllipse (juce::Rectangle<float> (knobSize * 0.8f, knobSize * 0.8f).withCentre (c.centre));
                const float a = juce::degreesToRadians (-150.0f + 300.0f * pos);
                g.setColour (kInk);
                g.drawLine ({ c.centre, c.centre + juce::Point<float> (std::sin (a), -std::cos (a)) * knobSize * 0.38f }, 2.0f);
            }
            break;
        }

        case Kind::Button:
        {
            const bool on = pos >= 0.5f;
            const auto& img = on ? buttonsDown[c.colour] : buttonsUp[c.colour];
            const juce::Rectangle<float> r (btnW * 1.5f, btnH * 1.9f);
            if (img.isValid())
                g.drawImage (img, r.withCentre (c.centre), juce::RectanglePlacement::stretchToFit);
            else
            {
                g.setColour (on ? juce::Colour (0xff9a9a94) : juce::Colour (0xffd6d6cf));
                g.fillRoundedRectangle (juce::Rectangle<float> (btnW, btnH).withCentre (c.centre), 2.0f);
            }

            // Illuminated switch: the whole cap glows in its lamp colour when it is in.
            const auto cap = juce::Rectangle<float> (btnW - 3.0f, btnH - 3.0f).withCentre (c.centre + juce::Point<float> (0.0f, on ? 0.6f : 0.0f));
            const bool red = c.colour == "red";
            if (on)
            {
                const auto lamp = red ? juce::Colour (0xffff5a46) : c.lamp;
                g.setColour (lamp.withAlpha (0.22f));
                g.fillRoundedRectangle (cap.expanded (4.0f), 5.0f);
                g.setGradientFill (juce::ColourGradient (lamp.brighter (0.5f).withAlpha (0.95f), cap.getCentreX(), cap.getCentreY(),
                                                         lamp.withAlpha (0.8f), cap.getX(), cap.getY(), true));
                g.fillRoundedRectangle (cap, 2.5f);
            }

            g.setFont (legendFont (c.label.length() > 5 ? 9.0f : (c.label.length() == 1 ? 14.0f : 10.5f), true));
            g.setColour (on ? juce::Colour (0xff141414) : (red ? juce::Colour (0xfff3dcd8) : juce::Colour (0xff2a2b2d)));
            g.drawFittedText (c.label, cap.reduced (1.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.65f);
            break;
        }

        case Kind::Fader:
        {
            const float y = c.bottom - pos * (c.bottom - c.top);
            const juce::Rectangle<float> r (capW * 1.5f, capH * 2.2f);
            if (faderCap.isValid())
                g.drawImage (faderCap, r.withCentre ({ c.centre.x, y }), juce::RectanglePlacement::stretchToFit);
            else
            {
                g.setColour (juce::Colour (0xffb8babb));
                g.fillRoundedRectangle (juce::Rectangle<float> (capW, capH).withCentre ({ c.centre.x, y }), 3.0f);
            }
            break;
        }
    }
}

void MixerComponent::drawMeter (juce::Graphics& g, const Meter& m)
{
    auto led = [&g] (juce::Point<float> centre, juce::Colour colour, bool lit) {
        const float r = 3.6f;
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 2.0f, r * 2.0f + 2.0f).withCentre (centre));
        if (lit)
        {
            g.setColour (colour.withAlpha (0.28f));
            g.fillEllipse (juce::Rectangle<float> (r * 4.2f, r * 4.2f).withCentre (centre));
            g.setGradientFill (juce::ColourGradient (colour.brighter (0.6f), centre.x - 1.0f, centre.y - 1.0f, colour,
                                                     centre.x + r, centre.y + r, true));
        }
        else
            g.setColour (colour.withMultipliedBrightness (0.22f).withMultipliedSaturation (0.7f));
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (centre));
    };

    if (m.kind == MeterKind::Signal || m.kind == MeterKind::Master)
    {
        static const float steps[] = { 0.0f, -3.0f, -6.0f, -9.0f, -12.0f, -15.0f, -18.0f, -21.0f, -24.0f, -30.0f, -36.0f, -42.0f };
        const int n = 12;
        const float step = m.area.getHeight() / (float) n;
        for (int i = 0; i < n; ++i)
        {
            const auto colour = i == 0 ? kLampRed : (i < 3 ? kLampYellow : kLampGreen);
            led ({ m.area.getCentreX(), m.area.getY() + step * ((float) i + 0.5f) }, colour, m.shown >= steps[i] - 0.5f);
        }
    }
    else
    {
        static const float steps[] = { 20.0f, 14.0f, 10.0f, 6.0f, 3.0f };
        const float step = m.area.getHeight() / 5.0f;
        for (int i = 0; i < 5; ++i)
            led ({ m.area.getCentreX(), m.area.getY() + step * ((float) i + 0.5f) },
                 m.kind == MeterKind::CompGr ? kLampYellow : kLampGreen, m.shown >= steps[i]);
    }
}

void MixerComponent::drawNeedle (juce::Graphics& g, const Needle& n)
{
    auto r = n.area;
    // Face.
    g.setColour (juce::Colour (0xff0d0e0f));
    g.fillRoundedRectangle (r, 4.0f);
    auto face = r.reduced (5.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff3ead0), face.getCentreX(), face.getY(),
                                             juce::Colour (0xffd8cda8), face.getCentreX(), face.getBottom(), false));
    g.fillRoundedRectangle (face, 2.5f);

    const juce::Point<float> pivot (face.getCentreX(), face.getBottom() + face.getHeight() * 0.9f);
    const float radius = face.getHeight() * 1.62f;
    const float sweep = 0.5f; // radians either side of vertical

    auto angleFor = [&] (float t) { return -sweep + 2.0f * sweep * juce::jlimit (0.0f, 1.0f, t); };
    auto pointAt = [&] (float t, float rad) {
        const float a = angleFor (t);
        return pivot + juce::Point<float> (std::sin (a), -std::cos (a)) * rad;
    };

    g.saveState();
    g.reduceClipRegion (face.toNearestInt());
    g.setColour (juce::Colour (0xff262420));
    g.setFont (legendFont (n.which == 2 ? 9.0f : 10.0f, true));

    if (n.which == 2)
    {
        // Gain reduction: needle rests at 0 on the right and swings left.
        for (int db : { 0, 2, 4, 6, 8, 10, 15, 20 })
        {
            const float t = 1.0f - (float) db / 20.0f;
            g.drawLine ({ pointAt (t, radius * 0.8f), pointAt (t, radius * 0.88f) }, 1.2f);
            g.drawText (juce::String (db), juce::Rectangle<float> (18.0f, 10.0f).withCentre (pointAt (t, radius * 0.95f)),
                        juce::Justification::centred);
        }
        g.setFont (legendFont (8.5f, true));
        g.drawText ("GR dB", face.withTrimmedTop (face.getHeight() * 0.52f), juce::Justification::centred);
    }
    else
    {
        // VU: 0 VU = -14 dBFS.
        g.setColour (juce::Colour (0xffb1261d));
        juce::Path red;
        red.addCentredArc (pivot.x, pivot.y, radius * 0.84f, radius * 0.84f, 0.0f, angleFor ((0.0f + 20.0f) / 23.0f),
                           angleFor (1.0f), true);
        g.strokePath (red, juce::PathStrokeType (3.0f));
        for (int vu : { -20, -10, -7, -5, -3, -2, -1, 0, 1, 2, 3 })
        {
            const float t = ((float) vu + 20.0f) / 23.0f;
            g.setColour (vu >= 0 ? juce::Colour (0xffb1261d) : juce::Colour (0xff262420));
            g.drawLine ({ pointAt (t, radius * 0.8f), pointAt (t, radius * 0.88f) }, 1.2f);
            if (vu == -20 || vu == -10 || vu == -5 || vu == -3 || vu == 0 || vu == 3)
                g.drawText (juce::String (std::abs (vu)), juce::Rectangle<float> (16.0f, 10.0f).withCentre (pointAt (t, radius * 0.95f)),
                            juce::Justification::centred);
        }
        g.setColour (juce::Colour (0xff262420));
        g.setFont (legendFont (12.0f, true));
        g.drawText ("VU", face.withTrimmedTop (face.getHeight() * 0.5f), juce::Justification::centred);
    }

    // Needle.
    const float t = n.which == 2 ? 1.0f - n.shown / 20.0f : (n.shown + 20.0f) / 23.0f;
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    g.drawLine ({ pivot + juce::Point<float> (2.0f, 2.0f), pointAt (t, radius * 0.9f) + juce::Point<float> (2.0f, 2.0f) }, 1.6f);
    g.setColour (juce::Colour (0xff141414));
    g.drawLine ({ pivot, pointAt (t, radius * 0.9f) }, 1.4f);
    g.restoreState();

    // Glass.
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.16f), face.getX(), face.getY(),
                                             juce::Colours::transparentWhite, face.getX(), face.getCentreY(), false));
    g.fillRoundedRectangle (face, 2.5f);
}

void MixerComponent::drawBubble (juce::Graphics& g)
{
    const auto* c = dragging != nullptr ? dragging : hover;
    if (c == nullptr)
        return;
    static const char* stripNames[] = {
        "LINE TRIM", "PHASE", "XFMR", "HPF", "LPF", "FILTERS", "SPLIT", "COMP RATIO", "COMP THRESH",
        "COMP RELEASE", "COMP FAST ATTACK", "COMPRESSOR", "GATE THRESH", "GATE RANGE", "GATE RELEASE",
        "GATE MODE", "GATE FAST ATTACK", "EXPANDER / GATE", "HF GAIN", "HF FREQ", "HF BELL", "HMF GAIN",
        "HMF FREQ", "HMF Q", "LMF GAIN", "LMF FREQ", "LMF Q", "LF GAIN", "LF FREQ", "LF BELL", "EQ",
        "EQ BLACK (G)", "EQ PRE DYN", "EQ TO SIDE-CHAIN", "REVERB SEND", "DELAY SEND", "PAN", "FADER",
        "SOLO", "CUT", "IND OUT" };
    static const char* masterNames[] = {
        "REVERB SIZE", "REVERB DAMP", "REVERB PRE-DELAY", "REVERB RETURN", "DELAY TIME", "DELAY FEEDBACK",
        "DELAY TONE", "DELAY RETURN", "BUS THRESH", "BUS RATIO", "BUS ATTACK", "BUS RELEASE",
        "BUS MAKE-UP", "BUS COMPRESSOR", "MASTER" };
    static_assert (std::size (stripNames) == (size_t) kStripParams && std::size (masterNames) == (size_t) kMasterParams);

    juce::String name;
    if (const int s = mixerParamStrip (c->param); s >= 0)
        name = (s == kMixOutStrip ? juce::String ("MIX") : juce::String (s + 1)) + "  " + stripNames[c->param % kStripParams];
    else
        name = masterNames[c->param - kNumStrips * kStripParams];
    const auto text = name + "   " + juce::String (formatMixerParam (c->param, value (c->param)));

    const auto font = legendFont (17.0f, true);
    const float w = textWidth (font, text) + 24.0f, h = 28.0f;
    auto b = c->bounds();
    juce::Rectangle<float> r (b.getCentreX() - w / 2, b.getY() - h - 2.0f, w, h);
    if (c->kind == Kind::Fader)
        r.setY (c->bottom - position (*c) * (c->bottom - c->top) - capH - h);
    r = r.constrainedWithin ({ 2.0f, 2.0f, designW - 4.0f, designH - 4.0f });
    bubbleArea = r.expanded (3.0f);

    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRoundedRectangle (r.translated (2.0f, 3.0f), 6.0f);
    g.setColour (juce::Colour (0xf0101113));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (juce::Colour (0xff3f78c4));
    g.drawRoundedRectangle (r, 6.0f, 1.5f);
    g.setColour (juce::Colours::white);
    g.setFont (font);
    g.drawText (text, r, juce::Justification::centred);
}

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

float MixerComponent::value (int param) const { return ctl.firmware().mixerParam (param); }

void MixerComponent::setValue (int param, float v)
{
    ctl.firmware().setMixerParam (param, v);
    lastValues[(size_t) param] = v;
    for (const auto& c : controls)
        if (c.param == param)
            repaintDesign (c.bounds());
    repaintDesign (bubbleArea);
}

float MixerComponent::position (const Control& c) const { return mixerParamToPosition (c.param, value (c.param)); }

void MixerComponent::setPosition (const Control& c, float pos) { setValue (c.param, mixerPositionToParam (c.param, pos)); }

void MixerComponent::repaintDesign (juce::Rectangle<float> r)
{
    if (! r.isEmpty())
        repaint (r.transformedBy (view()).getSmallestIntegerContainer().expanded (2));
}

void MixerComponent::timerCallback()
{
    const auto& mm = ctl.engine().mixerMeters();

    auto fall = [] (float shown, float target, float rate) { return target >= shown ? target : std::max (target, shown - rate); };
    for (auto& m : meters)
    {
        float target = 0.0f, rate = 1.5f;
        switch (m.kind)
        {
            case MeterKind::Signal: target = signalDb (mm.level[(size_t) m.index].load()); break;
            case MeterKind::Master: target = signalDb (m.index == 0 ? mm.masterL.load() : mm.masterR.load()); break;
            case MeterKind::CompGr: target = mm.compGr[(size_t) m.index].load(); rate = 1.0f; break;
            case MeterKind::GateGr: target = mm.gateGr[(size_t) m.index].load(); rate = 3.0f; break;
        }
        const float next = fall (m.shown, target, rate);
        if (std::abs (next - m.shown) > 0.05f)
        {
            m.shown = next;
            repaintDesign (m.area.expanded (8.0f));
        }
    }

    for (auto& n : needles)
    {
        float target = 0.0f;
        if (n.which == 2)
            target = juce::jlimit (0.0f, 20.0f, mm.busGr.load());
        else
            target = juce::jlimit (-22.0f, 4.0f, signalDb (n.which == 0 ? mm.masterL.load() : mm.masterR.load()) + 14.0f);
        const float next = n.shown + (target - n.shown) * 0.3f; // needle ballistics
        if (std::abs (next - n.shown) > 0.02f)
        {
            n.shown = next;
            repaintDesign (n.area);
        }
    }

    // Values changed elsewhere (a project was loaded).
    for (const auto& c : controls)
    {
        const float v = value (c.param);
        if (v != lastValues[(size_t) c.param])
        {
            lastValues[(size_t) c.param] = v;
            repaintDesign (c.bounds());
        }
    }
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

const MixerComponent::Control* MixerComponent::hit (juce::Point<float> p) const
{
    for (const auto& c : controls)
    {
        switch (c.kind)
        {
            case Kind::Knob:
                if (p.getDistanceFrom (c.centre) <= knobSize * 0.6f)
                    return &c;
                break;
            case Kind::Button:
                if (juce::Rectangle<float> (btnW + 4.0f, btnH + 4.0f).withCentre (c.centre).contains (p))
                    return &c;
                break;
            case Kind::Fader:
                if (juce::Rectangle<float> (c.centre.x - capW * 0.6f, c.top - capH * 0.6f, capW * 1.2f,
                                            c.bottom - c.top + capH * 1.2f).contains (p))
                    return &c;
                break;
        }
    }
    return nullptr;
}

int MixerComponent::stripAt (juce::Point<float> p) const
{
    const int s = (int) std::floor ((p.x - margin) / stripW);
    return s >= 0 && s < kNumStrips ? s : -1;
}

void MixerComponent::setHover (const Control* c)
{
    if (c == hover)
        return;
    repaintDesign (bubbleArea);
    hover = c;
    if (c != nullptr)
        repaintDesign (c->bounds().expanded (200.0f, 60.0f));
}

void MixerComponent::mouseMove (const juce::MouseEvent& e) { setHover (hit (toDesign (e.position))); }

void MixerComponent::mouseExit (const juce::MouseEvent&) { setHover (nullptr); }

void MixerComponent::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto p = toDesign (e.position);
    const auto* c = hit (p);

    if (e.mods.isPopupMenu())
    {
        if (const int s = stripAt (p); s >= 0)
            showStripMenu (s);
        else
            showStripMenu (-1);
        return;
    }
    if (c == nullptr)
        return;

    if (e.mods.isAltDown() || e.mods.isCommandDown())
    {
        setValue (c->param, mixerParamInfo (c->param).def);
        return;
    }

    if (c->kind == Kind::Button)
    {
        setValue (c->param, value (c->param) >= 0.5f ? 0.0f : 1.0f);
        return;
    }

    dragging = c;
    dragStartPos = position (*c);
    if (c->kind == Kind::Knob)
        setMouseCursor (juce::MouseCursor::NoCursor);
}

void MixerComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == nullptr)
        return;
    const float fine = e.mods.isShiftDown() ? 0.2f : 1.0f;
    const auto d = (e.position - e.mouseDownPosition) / scale;
    float pos = dragStartPos;
    if (dragging->kind == Kind::Fader)
        pos -= d.y / (dragging->bottom - dragging->top) * fine;
    else
        pos += (d.x - d.y) / 220.0f * fine;
    pos = juce::jlimit (0.0f, 1.0f, pos);

    if (const int steps = mixerParamSteps (dragging->param); steps > 1)
        pos = std::round (pos * (float) (steps - 1)) / (float) (steps - 1);

    const float before = position (*dragging);
    if (pos != before)
    {
        if (dragging->kind == Kind::Fader)
            repaintDesign (dragging->bounds());
        setPosition (*dragging, pos);
    }
}

void MixerComponent::mouseUp (const juce::MouseEvent& e)
{
    if (dragging != nullptr)
    {
        const bool knob = dragging->kind == Kind::Knob;
        dragging = nullptr;
        repaintDesign (bubbleArea);
        if (knob)
        {
            // The pointer was hidden while turning: bring it back where the turn started.
            setMouseCursor (juce::MouseCursor::NormalCursor);
            if (e.mouseWasDraggedSinceMouseDown())
                juce::Desktop::getInstance().getMainMouseSource().setScreenPosition (e.getMouseDownScreenPosition().toFloat());
        }
    }
}

void MixerComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (const auto* c = hit (toDesign (e.position)); c != nullptr && c->kind != Kind::Button)
        setValue (c->param, mixerParamInfo (c->param).def);
}

void MixerComponent::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const auto* c = hit (toDesign (e.position));
    if (c == nullptr || c->kind == Kind::Button)
        return;
    const float delta = (std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : -w.deltaX) * (w.isReversed ? -1.0f : 1.0f);
    if (delta == 0.0f)
        return;
    float pos = position (*c);
    if (const int steps = mixerParamSteps (c->param); steps > 1)
        pos += (delta > 0 ? 1.0f : -1.0f) / (float) (steps - 1);
    else
        pos += delta * (e.mods.isShiftDown() ? 0.02f : 0.08f);
    setHover (c);
    setPosition (*c, juce::jlimit (0.0f, 1.0f, pos));
}

void MixerComponent::showStripMenu (int strip)
{
    juce::PopupMenu m;
    const juce::String name = strip < 0 ? juce::String() : (strip == kMixOutStrip ? juce::String ("Mix Out") : "Channel " + juce::String (strip + 1));
    if (strip >= 0)
    {
        m.addItem (1, "Reset " + name);
        m.addItem (2, "Copy " + name + " settings");
        m.addItem (3, "Paste settings to " + name, clipboard.has_value());
        m.addSeparator();
    }
    m.addItem (4, "Reset whole console");
    if (isOnTop != nullptr)
    {
        m.addSeparator();
        m.addItem (5, "Keep mixer window on top", true, isOnTop());
    }

    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [this, strip] (int result) {
        // Routing (solo, cut, the IND OUT jack) is not part of a channel's sound.
        auto isRouting = [] (int p) {
            return p == (int) StripParam::Solo || p == (int) StripParam::Cut || p == (int) StripParam::Plugged;
        };
        if (result == 1)
        {
            for (int p = 0; p < kStripParams; ++p)
                if (! isRouting (p))
                    setValue (stripParam (strip, (StripParam) p), mixerParamInfo (stripParam (strip, (StripParam) p)).def);
        }
        else if (result == 2)
        {
            std::array<float, kStripParams> values {};
            for (int p = 0; p < kStripParams; ++p)
                values[(size_t) p] = value (stripParam (strip, (StripParam) p));
            clipboard = values;
        }
        else if (result == 3 && clipboard)
        {
            for (int p = 0; p < kStripParams; ++p)
                if (! isRouting (p))
                    setValue (stripParam (strip, (StripParam) p), (*clipboard)[(size_t) p]);
        }
        else if (result == 4)
        {
            const auto defaults = defaultMixerSettings();
            for (int i = 0; i < kNumMixerParams; ++i)
                setValue (i, defaults[(size_t) i]);
        }
        else if (result == 5 && toggleOnTop != nullptr)
        {
            toggleOnTop();
        }
        repaint();
    });
}

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------

MixerWindow::MixerWindow (Controller& controller, juce::PropertiesFile* s)
    : juce::DocumentWindow ("RK-1200 Console", juce::Colour (0xff1c1d1f), juce::DocumentWindow::allButtons),
      settings (s)
{
    setUsingNativeTitleBar (true);
    auto* mixer = new MixerComponent (controller);
    mixerComponent = mixer;
    mixer->setWantsKeyboardFocus (true);
    mixer->isOnTop = [this] { return onTop; };
    mixer->toggleOnTop = [this] { setKeepOnTop (! onTop); };
    setContentOwned (mixer, false);
    setResizable (true, true);

    const float ratio = mixer->aspectRatio();
    if (auto* c = getConstrainer())
    {
        c->setFixedAspectRatio (ratio);
        c->setSizeLimits (600, juce::roundToInt (600 / ratio), 5000, juce::roundToInt (5000 / ratio));
    }

    // Fit the screen it opens on.
    auto area = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userBounds.toNearestInt().reduced (8);
    int w = juce::jmin (area.getWidth(), juce::roundToInt ((float) (area.getHeight() - 40) * ratio));
    centreWithSize (w, juce::roundToInt ((float) w / ratio));

    if (settings != nullptr)
        if (auto pos = settings->getValue ("mixerWindow"); pos.isNotEmpty())
            restoreWindowStateFromString (pos);

    // Above the sampler by default, so pads can be played with the mouse while mixing.
    setKeepOnTop (settings == nullptr || settings->getBoolValue ("mixerOnTop", true));
}

void MixerWindow::setKeepOnTop (bool shouldStayOnTop)
{
    onTop = shouldStayOnTop;
    setAlwaysOnTop (onTop);
    if (settings != nullptr)
        settings->setValue ("mixerOnTop", onTop);
}

MixerWindow::~MixerWindow()
{
    if (settings != nullptr)
        settings->setValue ("mixerWindow", getWindowStateAsString());
}

} // namespace rk

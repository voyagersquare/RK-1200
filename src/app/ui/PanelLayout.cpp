// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "PanelLayout.h"

#include "RK1200Assets.h"

namespace rk
{
namespace
{
juce::var parseJson (const char* data, int size)
{
    return juce::JSON::parse (juce::String::fromUTF8 (data, size));
}

juce::Image loadImage (const char* data, int size)
{
    return juce::ImageCache::getFromMemory (data, size);
}

/** Soft shadows from the sprite renders can reach the edge of the frame; fade every tile
    out towards an inscribed ellipse so no rectangular edge shows on the panel. */
juce::Image featherTiles (const juce::Image& source, int tiles, float fadeStart = 0.78f)
{
    if (! source.isValid() || tiles <= 0)
        return source;

    auto img = source.convertedToFormat (juce::Image::ARGB).createCopy();
    const int w = img.getWidth();
    const int tileH = img.getHeight() / tiles;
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
            for (int c = 0; c < 4; ++c) // premultiplied: scale colour and alpha alike
                p[c] = (juce::uint8) std::lround (p[c] * k * k);
        }
    }
    return img;
}

float num (const juce::var& v, const char* key, float fallback = 0.0f)
{
    const auto x = v.getProperty (key, fallback);
    return (float) static_cast<double> (x);
}
} // namespace

PanelLayout PanelLayout::loadEmbedded()
{
    PanelLayout p;

    const auto layout = parseJson (RK1200Assets::layout_json, RK1200Assets::layout_jsonSize);
    const auto manifest = parseJson (RK1200Assets::manifest_json, RK1200Assets::manifest_jsonSize);

    const auto design = layout["design"];
    p.width = num (design, "width", 1382.0f);
    p.height = num (design, "height", 1073.0f);

    if (const auto* arr = layout["buttons"].getArray())
        for (const auto& b : *arr)
            p.buttons.add ({ b["id"].toString(), { num (b, "x"), num (b, "y") }, num (b, "size"), b["style"].toString() });

    if (const auto* arr = layout["leds"].getArray())
        for (const auto& l : *arr)
            p.leds.add ({ l["id"].toString(), { num (l, "x"), num (l, "y") } });

    const auto faders = layout["faders"];
    if (const auto* xs = faders["x"].getArray())
        for (const auto& x : *xs)
            p.faderX.add ((float) static_cast<double> (x));
    p.faderTop = num (faders, "top");
    p.faderBottom = num (faders, "bottom");
    p.capWidth = num (faders, "capWidth");
    p.capHeight = num (faders, "capHeight");

    const auto screen = layout["lcd"]["screen"];
    p.lcdScreen = { num (screen, "x"), num (screen, "y"), num (screen, "w"), num (screen, "h") };

    p.base = loadImage (RK1200Assets::panel_base_jpg, RK1200Assets::panel_base_jpgSize);
    p.pressed = loadImage (RK1200Assets::panel_pressed_jpg, RK1200Assets::panel_pressed_jpgSize);
    p.lit = loadImage (RK1200Assets::panel_leds_jpg, RK1200Assets::panel_leds_jpgSize);
    p.faderCap = featherTiles (loadImage (RK1200Assets::fader_cap_png, RK1200Assets::fader_cap_pngSize), 1);

    const auto sprites = manifest["sprites"];
    p.capSpriteW = num (sprites["fader_cap"], "w", p.capWidth * 1.5f);
    p.capSpriteH = num (sprites["fader_cap"], "h", p.capHeight * 3.0f);

    if (const auto* arr = layout["knobs"].getArray())
    {
        for (const auto& k : *arr)
        {
            Knob knob;
            knob.id = k["id"].toString();
            knob.centre = { num (k, "x"), num (k, "y") };
            knob.size = num (k, "size");

            const auto sprite = sprites.getProperty (juce::Identifier ("knob_" + knob.id), juce::var());
            knob.frames = juce::jmax (1, (int) num (sprite, "frames", 1.0f));
            knob.spriteSize = num (sprite, "w", knob.size * 1.7f);

            const auto resource = ("knob_" + knob.id + "_png").toStdString();
            int size = 0;
            if (const auto* data = RK1200Assets::getNamedResource (resource.c_str(), size))
                knob.strip = featherTiles (loadImage (data, size), knob.frames);

            p.knobs.add (knob);
        }
    }

    return p;
}

const PanelLayout::Button* PanelLayout::findButton (const juce::String& id) const
{
    for (const auto& b : buttons)
        if (b.id == id)
            return &b;
    return nullptr;
}

} // namespace rk

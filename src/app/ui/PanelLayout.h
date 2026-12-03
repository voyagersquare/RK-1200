// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace rk
{
/** The front-panel geometry from assets/panel/layout.json plus the rendered image layers
    described by the Blender manifest. All coordinates are design units. */
struct PanelLayout
{
    struct Button
    {
        juce::String id;
        juce::Point<float> centre;
        float size = 0.0f;
        juce::String style;
        juce::Rectangle<float> bounds() const
        {
            return juce::Rectangle<float> (size, size).withCentre (centre);
        }
    };

    struct Led
    {
        juce::String id;
        juce::Point<float> centre;
    };

    struct Knob
    {
        juce::String id;
        juce::Point<float> centre;
        float size = 0.0f;
        juce::Image strip;
        int frames = 1;
        float spriteSize = 0.0f;
    };

    float width = 1382.0f, height = 1073.0f;

    juce::Array<Button> buttons;
    juce::Array<Led> leds;
    juce::Array<Knob> knobs;

    juce::Array<float> faderX;
    float faderTop = 0.0f, faderBottom = 0.0f, capWidth = 0.0f, capHeight = 0.0f;
    float capSpriteW = 0.0f, capSpriteH = 0.0f;

    juce::Rectangle<float> lcdScreen;

    juce::Image base, pressed, lit, faderCap;

    /** Loads everything from the embedded binary resources. */
    static PanelLayout loadEmbedded();

    const Button* findButton (const juce::String& id) const;
    float pixelsPerUnit() const { return base.isValid() ? (float) base.getWidth() / width : 1.0f; }
};

} // namespace rk

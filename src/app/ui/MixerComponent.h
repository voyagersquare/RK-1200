// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "../Controller.h"

#include <map>
#include <optional>

namespace rk
{
/** The outboard console: one channel strip per individual output, the Mix Out strip and the
    master section. Drawn from Blender renders (plates, knobs, buttons, fader caps) in design
    units and scaled to the window; legends, meters and values are drawn live. */
class MixerComponent : public juce::Component, private juce::Timer
{
public:
    explicit MixerComponent (Controller& controller);
    ~MixerComponent() override;

    float aspectRatio() const noexcept { return designW / designH; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** The computer keyboard keeps playing the sampler while the mixer has focus. */
    bool keyPressed (const juce::KeyPress& key) override { return onKey != nullptr && onKey (key); }
    bool keyStateChanged (bool down) override { return onKeyState != nullptr && onKeyState (down); }
    std::function<bool (const juce::KeyPress&)> onKey;
    std::function<bool (bool)> onKeyState;
    std::function<bool()> isOnTop;
    std::function<void()> toggleOnTop;

private:
    enum class Kind { Knob, Button, Fader };

    struct Control
    {
        Kind kind;
        int param;
        juce::Point<float> centre;   ///< design units
        juce::String label;          ///< printed under a knob / on a button / for the value bubble
        juce::String colour;         ///< knob cap or button colour
        juce::Colour lamp;           ///< button legend colour when on
        float top = 0.0f, bottom = 0.0f; ///< fader travel
        juce::Rectangle<float> bounds() const;
    };

    enum class MeterKind { Signal, CompGr, GateGr, Master };
    struct Meter
    {
        MeterKind kind;
        int index;                   ///< strip, or 0/1 = master L/R
        juce::Rectangle<float> area;
        float shown = 0.0f;          ///< dB (signal) or dB of reduction
    };

    struct Needle
    {
        int which;                   ///< 0 = left output, 1 = right output, 2 = bus compressor
        juce::Rectangle<float> area;
        float shown = -40.0f;
    };

    void buildLayout();
    void addStrip (int strip, float x0);
    void addMaster (float x0);
    void renderBackground();
    void drawBackgroundLegends (juce::Graphics&);
    void drawControl (juce::Graphics&, const Control&);
    void drawMeter (juce::Graphics&, const Meter&);
    void drawNeedle (juce::Graphics&, const Needle&);
    void drawBubble (juce::Graphics&);
    void timerCallback() override;

    float value (int param) const;
    void setValue (int param, float v);
    float position (const Control& c) const;
    void setPosition (const Control& c, float pos);
    const Control* hit (juce::Point<float> design) const;
    int stripAt (juce::Point<float> design) const;
    juce::Point<float> toDesign (juce::Point<float> p) const { return (p - offset) / scale; }
    juce::AffineTransform view() const { return juce::AffineTransform::scale (scale).translated (offset); }
    void repaintDesign (juce::Rectangle<float> r);
    void setHover (const Control* c);
    void showStripMenu (int strip);

    Controller& ctl;
    float designW = 1806.0f, designH = 1100.0f, scale = 1.0f;
    juce::Point<float> offset;
    float margin = 5.0f, stripW = 172.0f, masterW = 248.0f, knobSize = 40.0f;
    float btnW = 40.0f, btnH = 20.0f, capW = 40.0f, capH = 30.0f;
    float faderOffset = -22.0f, faderTop = 850.0f, faderBottom = 1060.0f;
    float masterFaderOffset = -40.0f;

    juce::Image console, background;
    std::map<juce::String, juce::Image> knobs;
    std::map<juce::String, juce::Image> buttonsUp, buttonsDown;
    juce::Image faderCap;
    int knobFrames = 64;

    std::vector<Control> controls;
    std::vector<Meter> meters;
    std::vector<Needle> needles;
    struct Legend { juce::String text; juce::Rectangle<float> area; float size; bool bold; juce::Justification just; };
    std::vector<Legend> legends;
    struct Rule { float x0, x1, y; };
    std::vector<Rule> rules;
    std::vector<juce::Rectangle<float>> eqPanels;
    struct Tick { juce::Point<float> centre; bool bipolar; int steps; };
    std::vector<Tick> knobTicks;
    std::vector<std::pair<juce::Point<float>, float>> faderScales; ///< slot centre x / top, travel

    const Control* hover = nullptr;
    const Control* dragging = nullptr;
    float dragStartPos = 0.0f;
    juce::Rectangle<float> bubbleArea;
    std::optional<std::array<float, kStripParams>> clipboard;
    std::array<float, kNumMixerParams> lastValues {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerComponent)
};

class MixerWindow : public juce::DocumentWindow
{
public:
    MixerWindow (Controller& controller, juce::PropertiesFile* settings);
    ~MixerWindow() override;
    void closeButtonPressed() override { setVisible (false); }

    MixerComponent& mixer() noexcept { return *mixerComponent; }
    bool keepsOnTop() const noexcept { return onTop; }
    void setKeepOnTop (bool shouldStayOnTop);

private:
    juce::PropertiesFile* settings;
    MixerComponent* mixerComponent = nullptr;
    bool onTop = true;
};

} // namespace rk

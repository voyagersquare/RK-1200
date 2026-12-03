// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "../Controller.h"
#include "PanelLayout.h"

#include <map>
#include <set>

namespace rk
{
/** The photographic front panel: composites the Blender-rendered layers, draws the LCD,
    and routes mouse, keyboard and file drops to the Controller. */
class PanelComponent : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer
{
public:
    explicit PanelComponent (Controller& controller);
    ~PanelComponent() override;

    void paint (juce::Graphics&) override;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragMove (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    float aspectRatio() const { return layout.width / layout.height; }

private:
    struct Hit
    {
        enum class Kind { None, Button, Fader, Knob } kind = Kind::None;
        juce::String id;
        int index = -1;
    };

    void timerCallback() override;

    juce::Rectangle<float> panelArea() const;
    float scale() const;
    juce::Point<float> toDesign (juce::Point<float> screen) const;
    juce::Rectangle<float> toScreen (juce::Rectangle<float> design) const;
    Hit hitTestDesign (juce::Point<float> design) const;
    int padIndexFromId (const juce::String& id) const;

    void drawLayerRegion (juce::Graphics&, const juce::Image&, juce::Rectangle<float> design) const;
    void drawLcd (juce::Graphics&) const;
    void press (const juce::String& id, int velocity);
    void release (const juce::String& id);
    float faderValueAt (float designY) const;
    void showPadMenu (int padInBank);
    juce::String stateSignature() const;

    Controller& ctl;
    PanelLayout layout;

    std::set<juce::String> mouseHeld;
    std::map<int, juce::String> keysHeld; // key code → button id
    int draggingFader = -1;
    juce::String draggingKnob;
    float dragStartValue = 0.0f;
    float dragStartY = 0.0f;
    int dropPad = -1;
    juce::String lastSignature;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelComponent)
};

} // namespace rk

// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "../Controller.h"

namespace rk
{
/** "Step Program": a grid of the current segment for the eight pads of the current bank.
    Click toggles a hit, right-click toggles a soft (accent-off) hit, the pad label auditions. */
class StepEditor : public juce::Component, private juce::Timer
{
public:
    explicit StepEditor (Controller& controller);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    struct Snapshot
    {
        int bars = 2, beats = 4, grid = kPpqn / 4;
        std::vector<NoteEvent> events;
    };

    void timerCallback() override;
    Snapshot snapshot() const;
    int columns (const Snapshot& s) const { return s.bars * s.beats * kPpqn / s.grid; }
    juce::Rectangle<float> gridArea() const;

    Controller& ctl;
    juce::TextButton bankButtons[kNumBanks], prevSeg { "<" }, nextSeg { ">" };
    juce::Label segLabel;
    int lastTick = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StepEditor)
};

class StepEditorWindow : public juce::DocumentWindow
{
public:
    explicit StepEditorWindow (Controller& controller);
    void closeButtonPressed() override { setVisible (false); }
};

} // namespace rk

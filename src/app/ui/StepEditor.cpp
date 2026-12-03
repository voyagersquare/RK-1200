// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "StepEditor.h"

namespace rk
{
namespace
{
const juce::Colour kPlate (0xff44484b);
const juce::Colour kCell (0xff35393c);
const juce::Colour kCellBeat (0xff3d4144);
const juce::Colour kCream (0xffefeadc);
const juce::Colour kBlue (0xff3f78c4);
const juce::Colour kRed (0xffd0283c);
constexpr int kLabelWidth = 260;
constexpr int kHeader = 64;
} // namespace

StepEditor::StepEditor (Controller& controller) : ctl (controller)
{
    for (int b = 0; b < kNumBanks; ++b)
    {
        auto& btn = bankButtons[b];
        btn.setButtonText (juce::String::charToString ((juce::juce_wchar) ('A' + b)));
        btn.setClickingTogglesState (false);
        btn.onClick = [this, b] { ctl.setBank (b); repaint(); };
        addAndMakeVisible (btn);
    }

    prevSeg.onClick = [this] { ctl.setSegment (ctl.currentSegment() - 1); repaint(); };
    nextSeg.onClick = [this] { ctl.setSegment (ctl.currentSegment() + 1); repaint(); };
    addAndMakeVisible (prevSeg);
    addAndMakeVisible (nextSeg);

    segLabel.setColour (juce::Label::textColourId, kCream);
    segLabel.setJustificationType (juce::Justification::centredLeft);
    segLabel.setFont (juce::FontOptions (26.0f));
    addAndMakeVisible (segLabel);

    startTimerHz (25);
}

StepEditor::Snapshot StepEditor::snapshot() const
{
    Snapshot s;
    auto& store = ctl.engine().sequences();
    ScopedSpinLock sl (store.lock);
    const auto& seg = store.segments[(size_t) ctl.currentSegment()];
    s.bars = seg.bars;
    s.beats = seg.beatsPerBar;
    const int q = quantizeTicks (seg.quantize);
    s.grid = q > 0 ? q : kPpqn / 4;
    s.events.assign (seg.events.begin(), seg.events.begin() + seg.numEvents);
    return s;
}

juce::Rectangle<float> StepEditor::gridArea() const
{
    return getLocalBounds().toFloat().withTrimmedTop ((float) kHeader).withTrimmedLeft ((float) kLabelWidth).reduced (6.0f);
}

void StepEditor::resized()
{
    auto top = getLocalBounds().removeFromTop (kHeader).reduced (6);
    prevSeg.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (4);
    nextSeg.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (10);
    for (int b = kNumBanks - 1; b >= 0; --b)
    {
        bankButtons[b].setBounds (top.removeFromRight (50));
        top.removeFromRight (4);
    }
    segLabel.setBounds (top);
}

void StepEditor::paint (juce::Graphics& g)
{
    g.fillAll (kPlate);

    const auto snap = snapshot();
    const int cols = columns (snap);
    const auto area = gridArea();
    const float cw = area.getWidth() / (float) cols;
    const float rh = area.getHeight() / (float) kPadsPerBank;
    const int bank = ctl.currentBank();

    segLabel.setText ("SEGMENT " + juce::String (ctl.currentSegment()).paddedLeft ('0', 2) + "   "
                          + juce::String (snap.bars) + " BAR" + (snap.bars > 1 ? "S" : "") + "   "
                          + juce::String (snap.beats) + "/4   GRID " + juce::String (snap.grid) + " TICKS",
                      juce::dontSendNotification);

    for (int b = 0; b < kNumBanks; ++b)
        bankButtons[b].setColour (juce::TextButton::buttonColourId, b == bank ? kBlue : kCell);

    g.setFont (juce::FontOptions (24.0f));
    for (int r = 0; r < kPadsPerBank; ++r)
    {
        const int pad = bank * kPadsPerBank + r;
        const auto& sample = ctl.project().pads[(size_t) pad].sample;
        const auto label = juce::Rectangle<float> (6.0f, area.getY() + r * rh, (float) kLabelWidth - 10.0f, rh).reduced (0, 2);
        g.setColour (pad == ctl.selectedPad() ? kBlue : kCell);
        g.fillRoundedRectangle (label, 3.0f);
        g.setColour (kCream);
        g.drawText (juce::String::charToString ((juce::juce_wchar) ('A' + bank)) + juce::String (r + 1) + "  "
                        + (sample ? juce::String (sample->name) : juce::String ("-")),
                    label.reduced (8, 0), juce::Justification::centredLeft, true);

        for (int c = 0; c < cols; ++c)
        {
            const auto cell = juce::Rectangle<float> (area.getX() + c * cw, area.getY() + r * rh, cw, rh).reduced (1.5f);
            const bool onBeat = (c * snap.grid) % kPpqn == 0;
            g.setColour (onBeat ? kCellBeat : kCell);
            g.fillRect (cell);
        }
    }

    // Bar lines.
    g.setColour (kBlue);
    const int colsPerBar = snap.beats * kPpqn / snap.grid;
    for (int c = 0; c <= cols; c += colsPerBar)
        g.fillRect (area.getX() + c * cw - 1.0f, area.getY(), 2.0f, area.getHeight());

    // Hits (also those not on the grid, drawn where they fall).
    for (const auto& e : snap.events)
    {
        if (padBank (e.pad) != bank)
            continue;
        const int r = padChannel (e.pad);
        const float x = area.getX() + (float) e.tick / (float) snap.grid * cw;
        const auto cell = juce::Rectangle<float> (x, area.getY() + r * rh, cw, rh).reduced (3.0f);
        g.setColour (kCream.withAlpha (0.35f + 0.65f * (float) e.velocity / 127.0f));
        g.fillRoundedRectangle (cell, 2.0f);
    }

    // Playhead.
    const auto& st = ctl.engine().status();
    if (st.playing.load() && st.segment.load() == ctl.currentSegment())
    {
        const float x = area.getX() + (float) st.tick.load() / (float) snap.grid * cw;
        g.setColour (kRed);
        g.fillRect (x - 1.0f, area.getY(), 2.0f, area.getHeight());
    }
}

void StepEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto snap = snapshot();
    const auto area = gridArea();
    const int bank = ctl.currentBank();
    const float rh = area.getHeight() / (float) kPadsPerBank;
    const int row = (int) ((e.position.y - area.getY()) / rh);
    if (row < 0 || row >= kPadsPerBank)
        return;
    const int pad = bank * kPadsPerBank + row;

    if (e.position.x < area.getX())
    {
        ctl.selectPad (pad);
        ctl.auditionPad (pad);
        repaint();
        return;
    }

    const int cols = columns (snap);
    const int col = (int) ((e.position.x - area.getX()) / (area.getWidth() / (float) cols));
    if (col < 0 || col >= cols)
        return;

    const int tick = col * snap.grid;
    auto& store = ctl.engine().sequences();
    bool added = false;
    {
        ScopedSpinLock sl (store.lock);
        auto& seg = store.segments[(size_t) ctl.currentSegment()];
        if (! seg.remove (tick, pad))
        {
            NoteEvent ev;
            ev.tick = tick;
            ev.pad = (uint8_t) pad;
            ev.velocity = (uint8_t) (e.mods.isPopupMenu() ? 70 : 127);
            added = seg.insert (ev);
        }
    }
    if (added && ! ctl.engine().status().playing.load())
        ctl.auditionPad (pad);
    ctl.sequenceEdited();
    repaint();
}

void StepEditor::timerCallback()
{
    const int tick = ctl.engine().status().tick.load();
    if (tick != lastTick)
    {
        lastTick = tick;
        repaint();
    }
}

StepEditorWindow::StepEditorWindow (Controller& controller)
    : juce::DocumentWindow ("RK-1200 Step Program", kPlate, juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new StepEditor (controller), false);
    setResizable (true, true);
    setResizeLimits (900, 500, 4000, 2000);
    centreWithSize (1500, 720);
}

} // namespace rk

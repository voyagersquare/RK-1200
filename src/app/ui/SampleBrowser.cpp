// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "SampleBrowser.h"

#include "../AppFolders.h"

namespace rk
{
namespace
{
const juce::Colour kBackground (0xff2a2d30);
const juce::Colour kWaveBack (0xff050607);
const juce::Colour kWave (0xffeceeee);
const juce::Colour kAccent (0xff3f78c4);

juce::String padLabel (int pad)
{
    return juce::String::charToString ((juce::juce_wchar) ('A' + padBank (pad))) + juce::String (padChannel (pad) + 1);
}

/** The folder the browser opened last (remembered between runs); first time: Samples. */
juce::File lastFolder()
{
    return AppFolders::lastFolder ("samples", AppFolders::samples());
}
} // namespace

SampleBrowser::SampleBrowser (Controller& c, int p)
    : ctl (c),
      pad (p),
      browser (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                   | juce::FileBrowserComponent::filenameBoxIsReadOnly,
               lastFolder(), &filter, nullptr)
{
    browser.addListener (this);
    addAndMakeVisible (browser);

    // Taller rows: the file names are drawn at 70 % of the row height.
    std::function<void (juce::Component&)> enlarge = [&enlarge] (juce::Component& c) {
        if (auto* list = dynamic_cast<juce::ListBox*> (&c))
            list->setRowHeight (36);
        for (auto* child : c.getChildren())
            enlarge (*child);
    };
    enlarge (browser);

    autoplay.setToggleState (true, juce::dontSendNotification);
    addAndMakeVisible (autoplay);

    playButton.onClick = [this] { play(); };
    addAndMakeVisible (playButton);

    loadButton.setButtonText ("Load into " + padLabel (pad));
    loadButton.onClick = [this] { loadAndClose(); };
    loadButton.setEnabled (false);
    addAndMakeVisible (loadButton);

    cancelButton.onClick = [this] { close(); };
    addAndMakeVisible (cancelButton);

    info.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.85f));
    info.setText ("Select a sound: it plays as it will sound on the pad (12-bit, 26.04 kHz).", juce::dontSendNotification);
    addAndMakeVisible (info);

    setWantsKeyboardFocus (true);
}

SampleBrowser::~SampleBrowser()
{
    browser.removeListener (this);
    ctl.firmware().previewSample (nullptr);
    if (! loaded)
        ctl.firmware().message ("Load Sound", "Cancelled", 800);
}

void SampleBrowser::show (Controller& controller, int pad)
{
    juce::DialogWindow::LaunchOptions o;
    auto* content = new SampleBrowser (controller, pad);
    content->setSize (1180, 820);
    o.content.setOwned (content);
    o.dialogTitle = "Load sound into pad " + padLabel (pad);
    o.dialogBackgroundColour = kBackground;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

juce::Rectangle<int> SampleBrowser::waveformArea() const
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromBottom (56);           // buttons
    r.removeFromBottom (36);           // info line
    return r.removeFromBottom (170);
}

void SampleBrowser::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto buttons = r.removeFromBottom (48);
    r.removeFromBottom (8);
    info.setBounds (r.removeFromBottom (32));
    r.removeFromBottom (170 + 8);      // waveform
    browser.setBounds (r);

    cancelButton.setBounds (buttons.removeFromRight (160));
    buttons.removeFromRight (12);
    loadButton.setBounds (buttons.removeFromRight (240));
    playButton.setBounds (buttons.removeFromLeft (130));
    buttons.removeFromLeft (16);
    autoplay.setBounds (buttons.removeFromLeft (220));
}

void SampleBrowser::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);

    const auto area = waveformArea().toFloat();
    g.setColour (kWaveBack);
    g.fillRoundedRectangle (area, 6.0f);

    if (sound == nullptr || sound->pcm.empty())
    {
        g.setColour (juce::Colours::white.withAlpha (0.4f));
        g.setFont (juce::FontOptions (22.0f));
        g.drawText ("No sound selected", area, juce::Justification::centred);
        return;
    }

    // Min/max per pixel column of the 12-bit data.
    const auto wave = area.reduced (10.0f, 12.0f);
    const float mid = wave.getCentreY(), half = wave.getHeight() * 0.5f;
    const auto& pcm = sound->pcm;
    const int width = juce::jmax (1, (int) wave.getWidth());

    g.setColour (kAccent.withAlpha (0.5f));
    g.drawHorizontalLine ((int) mid, wave.getX(), wave.getRight());

    g.setColour (kWave);
    for (int x = 0; x < width; ++x)
    {
        const size_t from = (size_t) ((double) x / width * (double) pcm.size());
        const size_t to = std::max (from + 1, (size_t) ((double) (x + 1) / width * (double) pcm.size()));
        int lo = 0, hi = 0;
        for (size_t i = from; i < to && i < pcm.size(); ++i)
        {
            lo = std::min (lo, (int) pcm[i]);
            hi = std::max (hi, (int) pcm[i]);
        }
        const float top = mid - (float) hi / 2048.0f * half;
        const float bottom = mid - (float) lo / 2048.0f * half;
        g.drawVerticalLine ((int) wave.getX() + x, top, juce::jmax (top + 1.0f, bottom));
    }
}

void SampleBrowser::selectionChanged()
{
    const auto f = browser.getSelectedFile (0);
    if (f.existsAsFile() && f != current)
        audition (f);
}

void SampleBrowser::fileDoubleClicked (const juce::File& file)
{
    if (file.existsAsFile())
    {
        if (file != current)
            audition (file);
        loadAndClose();
    }
}

void SampleBrowser::browserRootChanged (const juce::File& newRoot)
{
    AppFolders::setLastFolder ("samples", newRoot);
}

void SampleBrowser::audition (const juce::File& file)
{
    current = file;
    juce::String error;
    sound = ProjectIO::importAudioFile (file, ctl.samplingOptions(), error);
    loadButton.setEnabled (sound != nullptr);

    if (sound == nullptr)
    {
        info.setText (error, juce::dontSendNotification);
        ctl.firmware().previewSample (nullptr);
    }
    else
    {
        info.setText (file.getFileName() + "   " + juce::String (sound->seconds(), 2) + " s"
                          + (sound->seconds() >= ctl.project().sampleSeconds - 0.01 ? "  (cut to sample length)" : ""),
                      juce::dontSendNotification);
        if (autoplay.getToggleState())
            play();
    }
    repaint();
}

void SampleBrowser::play()
{
    if (sound != nullptr)
        ctl.firmware().previewSample (sound);
}

void SampleBrowser::loadAndClose()
{
    if (sound == nullptr)
        return;
    AppFolders::setLastFolder ("samples", current.getParentDirectory());
    ctl.firmware().previewSample (nullptr);
    ctl.firmware().sampleImported (pad, sound);
    loaded = true;
    close();
}

void SampleBrowser::close()
{
    if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
        dw->exitModalState (0);
}

bool SampleBrowser::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::spaceKey)
    {
        play();
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        loadAndClose();
        return true;
    }
    return false;
}

} // namespace rk

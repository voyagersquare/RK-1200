// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "../Controller.h"

namespace rk
{
/** "Load sound" browser: pick a file while hearing it. Selecting a file converts it through
    the 12-bit / 26.04 kHz path, shows its waveform and (with Autoplay on) plays it through the
    engine's preview voice, so what you hear is exactly what lands on the pad. */
class SampleBrowser : public juce::Component, private juce::FileBrowserListener
{
public:
    SampleBrowser (Controller& controller, int pad);
    ~SampleBrowser() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Opens the browser in its own dialog window for `pad`. */
    static void show (Controller& controller, int pad);

private:
    void selectionChanged() override;
    void fileClicked (const juce::File& file, const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void fileDoubleClicked (const juce::File& file) override;
    void browserRootChanged (const juce::File& newRoot) override;

    void audition (const juce::File& file);
    void changeSpeed (int semitones);
    double speedRatio() const noexcept { return std::pow (2.0, speedSemitones / 12.0); }
    void showFavourites();
    void showListMenu();
    void openFolder (const juce::File& folder);
    void play();
    void loadAndClose();
    void close();
    juce::Rectangle<int> waveformArea() const;

    Controller& ctl;
    const int pad;
    juce::WildcardFileFilter filter { "*.wav;*.aif;*.aiff;*.flac;*.ogg", "*", "Audio files" };
    juce::FileBrowserComponent browser;
    juce::ToggleButton autoplay { "Autoplay" };
    juce::TextButton playButton { "Play" }, favouritesButton { "FAVORITES" }, loadButton, cancelButton { "Cancel" };
    juce::TextButton slower { juce::String::fromUTF8 ("\xe2\x88\x92") }, faster { "+" };
    juce::Label speedLabel;
    juce::ToggleButton tuneBack { "Tune pad back" };
    juce::Label info;
    static int speedSemitones;     ///< sampling speed, in semitones (kept while the program runs)
    static bool tuneBackOn;
    double fullSeconds = 0.0;      ///< length of the whole sound at the chosen speed

    juce::File current;
    SamplePtr sound;
    bool loaded = false;
    juce::File menuTarget;        ///< folder a right-click menu acts on
    bool menuPending = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SampleBrowser)
};

} // namespace rk

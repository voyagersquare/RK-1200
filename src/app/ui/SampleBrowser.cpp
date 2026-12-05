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

/** Long files are previewed from their beginning only, so browsing stays quick; the whole
    file is converted when it is loaded. */
constexpr double kPreviewSeconds = 30.0;
constexpr int kMaxSpeedSemitones = 12;

/** The folder the browser opened last (remembered between runs); first time: Samples. */
juce::File lastFolder()
{
    return AppFolders::lastFolder ("samples", AppFolders::samples());
}
} // namespace

int SampleBrowser::speedSemitones = 0;
bool SampleBrowser::tuneBackOn = true;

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
            list->setRowHeight (29);
        for (auto* child : c.getChildren())
            enlarge (*child);
    };
    enlarge (browser);

    autoplay.setToggleState (true, juce::dontSendNotification);
    addAndMakeVisible (autoplay);

    playButton.onClick = [this] { play(); };
    addAndMakeVisible (playButton);

    favouritesButton.setTooltip ("Favourite sample folders. Right-click a folder in the list to add it.");
    favouritesButton.onClick = [this] { showFavourites(); };
    addAndMakeVisible (favouritesButton);

    // Right-clicks anywhere in the file list (also on empty space) open the folder menu.
    browser.addMouseListener (this, true);

    loadButton.setButtonText ("Load into " + padLabel (pad));
    loadButton.onClick = [this] { loadAndClose(); };
    loadButton.setEnabled (false);
    addAndMakeVisible (loadButton);

    cancelButton.onClick = [this] { close(); };
    addAndMakeVisible (cancelButton);

    // Sampling speed: faster fits a longer sound into memory; tune the pad back down for
    // the original speed and the gritty sound.
    slower.setTooltip ("Sample slower (one semitone down)");
    faster.setTooltip ("Sample faster (one semitone up): more time fits into memory");
    slower.onClick = [this] { changeSpeed (-1); };
    faster.onClick = [this] { changeSpeed (+1); };
    addAndMakeVisible (slower);
    addAndMakeVisible (faster);
    speedLabel.setJustificationType (juce::Justification::centred);
    speedLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    speedLabel.setTooltip ("Sampling speed in semitones and as a ratio");
    addAndMakeVisible (speedLabel);
    tuneBack.setToggleState (tuneBackOn, juce::dontSendNotification);
    tuneBack.setTooltip ("After loading, tune the pad by the opposite amount so it plays at the original speed");
    tuneBack.onClick = [this] {
        tuneBackOn = tuneBack.getToggleState();
        if (autoplay.getToggleState())
            play(); // hear the difference
    };
    addAndMakeVisible (tuneBack);
    changeSpeed (0);

    info.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.85f));
    info.setText ("Select a sound: it plays as it will sound on the pad (12-bit, 26.04 kHz).", juce::dontSendNotification);
    addAndMakeVisible (info);

    setWantsKeyboardFocus (true);
}

SampleBrowser::~SampleBrowser()
{
    browser.removeMouseListener (this);
    browser.removeListener (this);
    ctl.firmware().previewSample (nullptr);
    if (! loaded)
        ctl.firmware().message ("Load Sound", "Cancelled", 800);
}

void SampleBrowser::show (Controller& controller, int pad)
{
    juce::DialogWindow::LaunchOptions o;
    auto* content = new SampleBrowser (controller, pad);
    content->setSize (944, 656);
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
    auto r = getLocalBounds().reduced (12);
    r.removeFromBottom (46);           // buttons
    r.removeFromBottom (32);           // info line
    return r.removeFromBottom (136);
}

void SampleBrowser::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto buttons = r.removeFromBottom (40);
    r.removeFromBottom (6);
    auto infoRow = r.removeFromBottom (26);
    tuneBack.setBounds (infoRow.removeFromRight (190));
    info.setBounds (infoRow);
    r.removeFromBottom (136 + 6);      // waveform
    browser.setBounds (r);

    cancelButton.setBounds (buttons.removeFromRight (110));
    buttons.removeFromRight (8);
    loadButton.setBounds (buttons.removeFromRight (170));
    playButton.setBounds (buttons.removeFromLeft (84));
    buttons.removeFromLeft (8);
    autoplay.setBounds (buttons.removeFromLeft (140));
    buttons.removeFromLeft (4);
    favouritesButton.setBounds (buttons.removeFromLeft (150));

    // − [speed] + between FAVORITES and Load.
    auto speed = buttons.reduced (8, 0);
    slower.setBounds (speed.removeFromLeft (44));
    faster.setBounds (speed.removeFromRight (44));
    speedLabel.setBounds (speed);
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

void SampleBrowser::fileClicked (const juce::File& file, const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu())
        return;
    // A right-clicked folder is the one to add; for a file, the folder it is in.
    menuTarget = file.isDirectory() ? file : file.getParentDirectory();
    if (! menuPending)
    {
        menuPending = true;
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SampleBrowser> (this)] {
            if (safe != nullptr)
                safe->showListMenu();
        });
    }
}

void SampleBrowser::mouseDown (const juce::MouseEvent& e)
{
    // Right-click on empty space in the list: act on the folder being shown.
    if (! e.mods.isPopupMenu() || menuPending)
        return;
    menuTarget = browser.getRoot();
    menuPending = true;
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SampleBrowser> (this)] {
        if (safe != nullptr)
            safe->showListMenu();
    });
}

void SampleBrowser::showListMenu()
{
    menuPending = false;
    const auto folder = menuTarget.isDirectory() ? menuTarget : browser.getRoot();
    const bool already = AppFolders::favourites().contains (folder);

    juce::PopupMenu m;
    m.addSectionHeader (folder.getFileName().isNotEmpty() ? folder.getFileName() : folder.getFullPathName());
    m.addItem (1, "Add folder to favorites", ! already);
    m.addItem (2, "Remove folder from favorites", already);
    if (folder != browser.getRoot())
        m.addItem (3, "Open folder");
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                     [safe = juce::Component::SafePointer<SampleBrowser> (this), folder] (int r) {
                         if (safe == nullptr)
                             return;
                         if (r == 1)
                         {
                             AppFolders::addFavourite (folder);
                             safe->info.setText ("Added to favorites: " + folder.getFullPathName(), juce::dontSendNotification);
                         }
                         if (r == 2)
                         {
                             AppFolders::removeFavourite (folder);
                             safe->info.setText ("Removed from favorites: " + folder.getFullPathName(), juce::dontSendNotification);
                         }
                         if (r == 3)
                             safe->openFolder (folder);
                     });
}

void SampleBrowser::showFavourites()
{
    const auto builtIn = AppFolders::samples();
    auto favs = AppFolders::favourites();
    favs.removeAllInstancesOf (builtIn); // always listed first anyway

    juce::PopupMenu m;
    m.addSectionHeader ("Favorite folders");
    m.addItem (1, "RK-1200 Samples  (" + builtIn.getFullPathName() + ")");
    for (int i = 0; i < favs.size(); ++i)
    {
        const auto& f = favs.getReference (i);
        const auto name = f.getFileName().isNotEmpty() ? f.getFileName() : f.getFullPathName();
        m.addItem (100 + i, name + "  (" + f.getFullPathName() + ")", f.isDirectory());
    }
    if (favs.isEmpty())
        m.addItem (-1, "(right-click a folder in the list to add it)", false);

    m.addSeparator();
    m.addItem (2, "Add current folder to favorites", ! favs.contains (browser.getRoot()) && browser.getRoot() != builtIn);
    if (! favs.isEmpty())
    {
        juce::PopupMenu remove;
        for (int i = 0; i < favs.size(); ++i)
            remove.addItem (500 + i, favs.getReference (i).getFullPathName());
        m.addSubMenu ("Remove from favorites", remove);
    }

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&favouritesButton),
                     [safe = juce::Component::SafePointer<SampleBrowser> (this), favs, builtIn] (int r) {
                         if (safe == nullptr || r <= 0)
                             return;
                         if (r == 1)
                             safe->openFolder (builtIn);
                         else if (r == 2)
                         {
                             AppFolders::addFavourite (safe->browser.getRoot());
                             safe->info.setText ("Added to favorites: " + safe->browser.getRoot().getFullPathName(), juce::dontSendNotification);
                         }
                         else if (r >= 500)
                             AppFolders::removeFavourite (favs[r - 500]);
                         else if (r >= 100)
                             safe->openFolder (favs[r - 100]);
                     });
}

void SampleBrowser::openFolder (const juce::File& folder)
{
    if (! folder.isDirectory())
        return;
    browser.setRoot (folder);
    AppFolders::setLastFolder ("samples", folder);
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

void SampleBrowser::changeSpeed (int semitones)
{
    speedSemitones = juce::jlimit (-kMaxSpeedSemitones, kMaxSpeedSemitones, speedSemitones + semitones);
    speedLabel.setText (speedSemitones == 0 ? juce::String ("Speed 1x")
                                            : (speedSemitones > 0 ? "+" : "") + juce::String (speedSemitones) + " st  x"
                                                  + juce::String (speedRatio(), 2),
                        juce::dontSendNotification);
    speedLabel.setFont (juce::FontOptions (19.0f, juce::Font::bold));
    if (semitones != 0 && current.existsAsFile())
        audition (current);
}

void SampleBrowser::audition (const juce::File& file)
{
    current = file;
    juce::String error;
    auto options = ctl.samplingOptions();
    options.speed = speedRatio();
    fullSeconds = ProjectIO::audioFileSeconds (file) / options.speed;
    options.maxSeconds = kPreviewSeconds;
    sound = ProjectIO::importAudioFile (file, options, error);
    loadButton.setEnabled (sound != nullptr);

    if (sound == nullptr)
    {
        info.setText (error, juce::dontSendNotification);
        ctl.firmware().previewSample (nullptr);
    }
    else
    {
        juce::String text = file.getFileName() + "   " + juce::String (fullSeconds, 2) + " s";
        if (speedSemitones != 0)
            text << "  (at " << (speedSemitones > 0 ? "+" : "") << speedSemitones << " st)";
        if (fullSeconds > sound->seconds() + 0.05)
            text << "  preview: first " << juce::String ((int) kPreviewSeconds) << " s";
        info.setText (text, juce::dontSendNotification);
        if (autoplay.getToggleState())
            play();
    }
    repaint();
}

void SampleBrowser::play()
{
    if (sound != nullptr)
        ctl.firmware().previewSample (sound, tuneBack.getToggleState() ? (float) -speedSemitones : 0.0f);
}

void SampleBrowser::loadAndClose()
{
    if (sound == nullptr)
        return;
    AppFolders::setLastFolder ("samples", current.getParentDirectory());
    ctl.firmware().previewSample (nullptr);

    // The preview may hold only the beginning: convert the whole file now.
    if (fullSeconds > sound->seconds() + 0.05)
    {
        juce::String error;
        auto options = ctl.samplingOptions();
        options.speed = speedRatio();
        if (auto whole = ProjectIO::importAudioFile (current, options, error))
            sound = std::move (whole);
    }

    ctl.firmware().sampleImported (pad, sound);
    if (speedSemitones != 0 && tuneBack.getToggleState())
    {
        // Back to the original speed on the pad: the sound keeps the sped-up sampling's grit.
        ctl.firmware().setPadTune (pad, (float) -speedSemitones);
        if (std::abs (speedSemitones) > 7)
            ctl.firmware().message ("Tune back", "Range is -8..+7", 2500);
    }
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

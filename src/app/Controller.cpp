// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Controller.h"

#include "AppFolders.h"
#include "ui/SampleBrowser.h"

namespace rk
{
Controller::Controller (AudioHost& h) : host (h), fw (h.engine(), *this)
{
    fw.setMidiSettings (host.midiChannel.load(), host.midiBaseNote.load());
    host.onDeviceStarted = [this] { fw.resyncEngine(); };
    startTimerHz (60); // LED flashes and the LCD follow the engine closely
}

Controller::~Controller()
{
    host.onDeviceStarted = nullptr;
}

void Controller::timerCallback()
{
    fw.tick (nowMs());

    // Without a running audio device the engine never sees its commands: say so on the LCD.
    static uint32_t lastWarning = 0;
    if (host.deviceManager().getCurrentAudioDevice() == nullptr && ! fw.menuActive()
        && (lastWarning == 0 || nowMs() - lastWarning > 30000))
    {
        lastWarning = nowMs();
        fw.message ("No audio output", "File>Audio/MIDI", 3000);
    }
}

void Controller::projectChanged()
{
    if (! dirty)
    {
        dirty = true;
        if (onStateChanged)
            onStateChanged();
    }
}

void Controller::setClean (const juce::File& file)
{
    projectFile = file;
    dirty = false;
    if (onStateChanged)
        onStateChanged();
}

void Controller::openStepEditor()
{
    if (onOpenStepEditor)
        onOpenStepEditor();
}

void Controller::midiSettingsChanged (int channel, int baseNote)
{
    host.midiChannel = channel;
    host.midiBaseNote = baseNote;
}

bool Controller::selectInputSource (int source, std::string& error)
{
    return host.setInputSource (source == 1 ? AudioHost::InputSource::Computer : AudioHost::InputSource::AudioInterface, error);
}

SamplingOptions Controller::samplingOptions() const
{
    const auto& st = fw.project();
    SamplingOptions o;
    o.inputFilter = st.inputFilter;
    o.inputGainDb = st.inputGainDb;
    o.normalise = false;
    o.maxSeconds = 0.0; // files are imported whole (Sample Length applies to live sampling)
    return o;
}

juce::File Controller::defaultFolder (DiskAction action) const
{
    switch (action)
    {
        case DiskAction::SaveSounds:
        case DiskAction::LoadSounds:
        case DiskAction::LoadSound:
        case DiskAction::CatalogSounds:
            return AppFolders::lastFolder ("sounds", AppFolders::sounds());
        case DiskAction::SaveSequences:
        case DiskAction::LoadSequences:
        case DiskAction::LoadSegment:
        case DiskAction::CatalogSequences:
            return AppFolders::lastFolder ("sequences", AppFolders::sequences());
        case DiskAction::SaveAll:
        case DiskAction::LoadAll:
        case DiskAction::ImportSample:
            break;
    }
    return projectFile.existsAsFile() ? projectFile.getParentDirectory()
                                      : AppFolders::lastFolder ("projects", AppFolders::projects());
}

static const char* folderKind (DiskAction action)
{
    switch (action)
    {
        case DiskAction::SaveSounds: case DiskAction::LoadSounds: case DiskAction::LoadSound: case DiskAction::CatalogSounds:
            return "sounds";
        case DiskAction::SaveSequences: case DiskAction::LoadSequences: case DiskAction::LoadSegment: case DiskAction::CatalogSequences:
            return "sequences";
        default:
            return "projects";
    }
}

// ---------------------------------------------------------------------------
// Disk operations requested from the panel
// ---------------------------------------------------------------------------

void Controller::requestFile (DiskAction action)
{
    const bool saving = action == DiskAction::SaveSequences || action == DiskAction::SaveSounds || action == DiskAction::SaveAll;

    if (action == DiskAction::ImportSample)
    {
        chooseSoundForPad (fw.selectedPad());
        return;
    }

    if (saving)
    {
        const char* ext = action == DiskAction::SaveSounds      ? ProjectIO::kSoundsExtension
                          : action == DiskAction::SaveSequences ? ProjectIO::kSequencesExtension
                                                                : ProjectIO::kFileExtension;
        const auto name = projectFile != juce::File() ? projectFile.getFileNameWithoutExtension() : juce::String ("Untitled");
        chooser = std::make_unique<juce::FileChooser> ("Save", defaultFolder (action).getChildFile (name + ext), juce::String ("*") + ext);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, action, ext] (const juce::FileChooser& fc) {
                                  const auto f = fc.getResult();
                                  if (f == juce::File())
                                      fw.message ("Cancelled", {}, 800);
                                  else
                                      writeFile (action, f.withFileExtension (ext));
                              });
        return;
    }

    chooser = std::make_unique<juce::FileChooser> ("Load", defaultFolder (action), ProjectIO::kAllPatterns);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, action] (const juce::FileChooser& fc) {
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                                  readFile (action, f);
                              else
                                  fw.message ("Cancelled", {}, 800);
                          });
}

void Controller::writeFile (DiskAction action, juce::File file)
{
    AppFolders::setLastFolder (folderKind (action), file.getParentDirectory());
    const int parts = action == DiskAction::SaveSounds      ? ProjectIO::Sounds
                      : action == DiskAction::SaveSequences ? ProjectIO::Sequences
                                                            : ProjectIO::All;
    const auto result = ProjectIO::save (file, fw.project(), engine().sequences(), parts);
    if (result.failed())
    {
        fw.fileFailed (result.getErrorMessage().toStdString());
        return;
    }
    if (parts == ProjectIO::All)
        setClean (file);
    fw.fileSaved (action, file.getFileName().toStdString());
}

void Controller::readFile (DiskAction action, const juce::File& file)
{
    AppFolders::setLastFolder (folderKind (action), file.getParentDirectory());
    auto loaded = std::make_unique<LoadedFile>();
    const auto result = ProjectIO::load (file, *loaded);
    if (result.failed())
    {
        fw.fileFailed (result.getErrorMessage().toStdString());
        return;
    }
    fw.fileLoaded (action, std::move (loaded));
    if (action == DiskAction::LoadAll)
        setClean (file.hasFileExtension (ProjectIO::kFileExtension) ? file : juce::File());
}

// ---------------------------------------------------------------------------
// File menu
// ---------------------------------------------------------------------------

void Controller::newProject()
{
    fw.loadProject (ProjectState {}, nullptr);
    setClean (juce::File());
    fw.message ("New Project");
}

void Controller::openProject()
{
    requestFile (DiskAction::LoadAll);
}

void Controller::openProject (const juce::File& file)
{
    readFile (DiskAction::LoadAll, file);
}

void Controller::saveProject (bool saveAs)
{
    if (! saveAs && projectFile != juce::File())
    {
        writeFile (DiskAction::SaveAll, projectFile);
        return;
    }
    requestFile (DiskAction::SaveAll);
}

void Controller::importSound (int pad, const juce::File& file)
{
    juce::String error;
    auto sample = ProjectIO::importAudioFile (file, samplingOptions(), error);
    if (sample == nullptr)
    {
        fw.fileFailed (file.getFileName().toUpperCase().toStdString());
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", error);
        return;
    }
    fw.sampleImported (pad, std::move (sample));
}

void Controller::chooseSoundForPad (int pad)
{
    SampleBrowser::show (*this, juce::jlimit (0, kNumPads - 1, pad));
}

void Controller::exportPadSound (int pad)
{
    const auto sample = fw.project().pads[(size_t) pad].sample;
    if (sample == nullptr)
    {
        fw.message ("Nothing to save", "Pad is empty");
        return;
    }

    chooser = std::make_unique<juce::FileChooser> ("Export sound",
                                                   AppFolders::lastFolder ("exports", AppFolders::exports())
                                                       .getChildFile (juce::String (sample->name).trim() + ".wav"),
                                                   "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, sample] (const juce::FileChooser& fc) {
                              auto f = fc.getResult();
                              if (f == juce::File())
                                  return;
                              const auto result = ProjectIO::exportSample (*sample, f.withFileExtension ("wav"));
                              fw.message (result.wasOk() ? "Exported" : "Export failed", f.getFileName().toStdString());
                          });
}

} // namespace rk

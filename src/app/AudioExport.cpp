// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "AudioExport.h"

#include <cmath>
#include <cstdio>
#include <optional>

#include "Mp3Encoder.h"
#include "core/OfflineRender.h"

namespace rk
{
namespace
{
enum class Format { Wav16, Wav24, Flac, Ogg, Mp3_320, Mp3_192 };

struct FormatInfo
{
    Format format;
    const char* name;
    const char* extension;
};

std::vector<FormatInfo> formats()
{
    std::vector<FormatInfo> f {
        { Format::Wav16, "WAV 16-bit", "wav" },
        { Format::Wav24, "WAV 24-bit", "wav" },
        { Format::Flac,  "FLAC (lossless)", "flac" },
        { Format::Ogg,   "Ogg Vorbis (high quality)", "ogg" },
    };
    if (Mp3Encoder::isAvailable())
    {
        f.push_back ({ Format::Mp3_320, "MP3 320 kbps", "mp3" });
        f.push_back ({ Format::Mp3_192, "MP3 192 kbps", "mp3" });
    }
    return f;
}

juce::String timeText (double seconds)
{
    const int s = (int) seconds;
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}

/** Renders `request` into `file` in the given format. Returns an error message, or an empty
    string on success; `cancelled` is set if `progress` returned false. Any thread. */
juce::String renderToFile (const ProjectState& project, const SequenceStore& sequences, const RenderRequest& request,
                           const FormatInfo& format, const juce::File& file,
                           const std::function<bool (double)>& progress, double& seconds, bool& cancelled,
                           float* peakOut = nullptr)
{
    float peak = 0.0f;
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
    if (stream == nullptr)
        return "Cannot write " + file.getFullPathName();

    std::unique_ptr<juce::AudioFormatWriter> writer;
    Mp3Encoder mp3;
    const bool isMp3 = format.format == Format::Mp3_320 || format.format == Format::Mp3_192;

    if (isMp3)
    {
        std::string e;
        if (! mp3.start ((int) request.sampleRate, format.format == Format::Mp3_320 ? 320 : 192, e))
            return e;
    }
    else
    {
        std::unique_ptr<juce::AudioFormat> af;
        int bits = 16, quality = 0;
        switch (format.format)
        {
            case Format::Wav16: af = std::make_unique<juce::WavAudioFormat>(); break;
            case Format::Wav24: af = std::make_unique<juce::WavAudioFormat>(); bits = 24; break;
            case Format::Flac:  af = std::make_unique<juce::FlacAudioFormat>(); bits = 24; break;
            case Format::Ogg:
                af = std::make_unique<juce::OggVorbisAudioFormat>();
                quality = juce::jmax (0, af->getQualityOptions().size() - 2);
                break;
            case Format::Mp3_320:
            case Format::Mp3_192: break;
        }
        writer = af->createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                  .withSampleRate (request.sampleRate)
                                                  .withNumChannels (2)
                                                  .withBitsPerSample (bits)
                                                  .withQualityOptionIndex (quality));
        if (writer == nullptr)
            return "Cannot create the " + juce::String (format.name) + " file";
    }

    auto* mp3Stream = stream.get();
    auto mp3Sink = [mp3Stream] (const uint8_t* data, int size) { mp3Stream->write (data, (size_t) size); };

    const auto result = renderOffline (
        project, sequences, request,
        [&] (const float* l, const float* r, int n) {
            for (int i = 0; i < n; ++i)
                peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
            if (isMp3)
            {
                mp3.write (l, r, n, mp3Sink);
            }
            else
            {
                const float* channels[2] = { l, r };
                writer->writeFromFloatArrays (channels, 2, n);
            }
        },
        progress);

    if (isMp3 && result.ok)
        mp3.finish (mp3Sink);
    writer.reset();
    stream.reset();

    seconds = (double) result.frames / request.sampleRate;
    cancelled = result.cancelled;
    if (peakOut != nullptr)
        *peakOut = peak;
    if (result.cancelled || ! result.ok)
    {
        file.deleteFile();
        return result.cancelled ? juce::String() : juce::String (result.error);
    }
    return {};
}

/** Renders on a background thread with a progress window, writing straight to the file. */
class ExportJob : public juce::ThreadWithProgressWindow
{
public:
    ExportJob (Controller& c, RenderRequest r, FormatInfo f, juce::File out)
        : juce::ThreadWithProgressWindow ("Exporting " + out.getFileName(), true, true),
          ctl (c), request (r), format (f), file (std::move (out))
    {
        // Snapshot everything now, on the message thread: the render must not see later edits.
        project = ctl.project();
        sequences = SequenceStore::create();
        ScopedSpinLock sl (ctl.engine().sequences().lock);
        sequences->copyFrom (ctl.engine().sequences());
    }

    void run() override
    {
        setProgress (-1.0); // length unknown in advance (songs can change tempo)
        error = renderToFile (project, *sequences, request, format, file,
                              [this] (double s) {
                                  setStatusMessage ("Rendered " + timeText (s));
                                  return ! threadShouldExit();
                              },
                              rendered, cancelled);
    }

    void threadComplete (bool userPressedCancel) override
    {
        if (userPressedCancel || cancelled)
            ctl.firmware().message ("Export", "Cancelled");
        else if (error.isNotEmpty())
        {
            ctl.firmware().message ("Export failed", error.toStdString().substr (0, 16), 2500);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export failed", error);
        }
        else
        {
            ctl.firmware().message ("Exported " + timeText (rendered).toStdString(), file.getFileName().toStdString(), 2500);
        }
        delete this;
    }

private:
    Controller& ctl;
    RenderRequest request;
    FormatInfo format;
    juce::File file;
    ProjectState project;
    std::unique_ptr<SequenceStore> sequences;
    juce::String error;
    bool cancelled = false;
    double rendered = 0.0;
};

juce::File& lastExportFolder()
{
    static juce::File folder = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    return folder;
}

std::unique_ptr<juce::FileChooser> exportChooser;
} // namespace

void showAudioExport (Controller& ctl)
{
    auto& fw = ctl.firmware();
    const int song = fw.currentSong(), segment = fw.currentSegment();

    juce::StringArray what;
    what.add ("Song " + juce::String (song).paddedLeft ('0', 2));
    for (int loops : { 1, 2, 4, 8 })
        what.add ("Segment " + juce::String (segment).paddedLeft ('0', 2) + "  x" + juce::String (loops));

    juce::StringArray formatNames;
    for (const auto& f : formats())
        formatNames.add (f.name);

    auto* w = new juce::AlertWindow ("Export Song / Segment",
                                     "Renders exactly what you hear (without the metronome), plus a short tail for decays.",
                                     juce::MessageBoxIconType::NoIcon);
    w->addComboBox ("what", what, "Render");
    w->getComboBoxComponent ("what")->setSelectedItemIndex (fw.inSongMode() ? 0 : 1);
    w->addComboBox ("format", formatNames, "Format");
    w->getComboBoxComponent ("format")->setSelectedItemIndex (0);
    w->addComboBox ("rate", juce::StringArray { "44100 Hz", "48000 Hz" }, "Sample rate");
    w->getComboBoxComponent ("rate")->setSelectedItemIndex (0);
    w->addButton ("Export...", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, &ctl, song, segment] (int result) {
        if (result != 1)
            return;

        const int whatIndex = w->getComboBoxComponent ("what")->getSelectedItemIndex();
        const auto format = formats()[(size_t) juce::jmax (0, w->getComboBoxComponent ("format")->getSelectedItemIndex())];

        RenderRequest req;
        req.song = whatIndex == 0;
        req.index = req.song ? song : segment;
        req.loops = req.song ? 1 : (1 << (whatIndex - 1));
        req.sampleRate = w->getComboBoxComponent ("rate")->getSelectedItemIndex() == 1 ? 48000.0 : 44100.0;

        const auto name = (req.song ? "Song " : "Segment ") + juce::String (req.index).paddedLeft ('0', 2);
        exportChooser = std::make_unique<juce::FileChooser> ("Export " + name,
                                                             lastExportFolder().getChildFile (name + "." + format.extension),
                                                             juce::String ("*.") + format.extension);
        exportChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                    [&ctl, req, format] (const juce::FileChooser& fc) {
                                        auto file = fc.getResult();
                                        if (file == juce::File())
                                            return;
                                        file = file.withFileExtension (format.extension);
                                        lastExportFolder() = file.getParentDirectory();
                                        (new ExportJob (ctl, req, format, file))->launchThread();
                                    });
    }), true);
}

int renderFromCommandLine (const juce::StringArray& args)
{
    // --render <project> <output.wav|.flac|.ogg|.mp3> [--song N | --segment N] [--loops L] [--rate 44100|48000]
    const int at = args.indexOf ("--render");
    if (at < 0 || at + 2 >= args.size())
        return -1;

    const juce::File projectFile (args[at + 1].unquoted()), out (args[at + 2].unquoted());
    LoadedFile loaded;
    if (const auto r = ProjectIO::load (projectFile, loaded); r.failed())
    {
        std::fprintf (stderr, "%s\n", r.getErrorMessage().toRawUTF8());
        return 1;
    }

    RenderRequest req;
    req.song = args.contains ("--song");
    const auto value = [&args] (const char* key, int fallback) {
        const int i = args.indexOf (key);
        return i >= 0 && i + 1 < args.size() ? args[i + 1].getIntValue() : fallback;
    };
    req.index = req.song ? value ("--song", 0) : value ("--segment", 0);
    req.loops = value ("--loops", 1);
    req.sampleRate = value ("--rate", 44100);

    const auto ext = out.getFileExtension().toLowerCase();
    std::optional<FormatInfo> format;
    for (const auto& f : formats())
        if (ext == juce::String (".") + f.extension && ! format)
            format = f;
    if (! format)
    {
        std::fprintf (stderr, "Unsupported output format: %s\n", ext.toRawUTF8());
        return 1;
    }

    double seconds = 0.0;
    bool cancelled = false;
    float peak = 0.0f;
    const auto error = renderToFile (loaded.state, *loaded.sequences, req, *format, out, {}, seconds, cancelled, &peak);
    if (error.isNotEmpty())
    {
        std::fprintf (stderr, "%s\n", error.toRawUTF8());
        return 1;
    }
    std::printf ("Rendered %.2f s, peak %.1f dBFS, to %s\n", seconds,
                 peak > 0.0f ? 20.0 * std::log10 (peak) : -999.0, out.getFullPathName().toRawUTF8());
    return 0;
}

} // namespace rk

// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Project.h"

namespace rk
{
namespace
{
juce::String encodePcm (const SampleData& s)
{
    juce::MemoryBlock block (s.pcm.size() * 2);
    auto* bytes = static_cast<uint8_t*> (block.getData());
    for (size_t i = 0; i < s.pcm.size(); ++i)
    {
        const auto v = (uint16_t) s.pcm[i];
        bytes[i * 2] = (uint8_t) (v & 0xff);
        bytes[i * 2 + 1] = (uint8_t) (v >> 8);
    }
    return block.toBase64Encoding();
}

std::vector<int16_t> decodePcm (const juce::String& text)
{
    juce::MemoryBlock block;
    if (! block.fromBase64Encoding (text))
        return {};
    const auto* bytes = static_cast<const uint8_t*> (block.getData());
    std::vector<int16_t> pcm (block.getSize() / 2);
    for (size_t i = 0; i < pcm.size(); ++i)
    {
        const auto v = (int16_t) (uint16_t) (bytes[i * 2] | (bytes[i * 2 + 1] << 8));
        pcm[i] = (int16_t) juce::jlimit (kSampleMin, kSampleMax, (int) v);
    }
    return pcm;
}
} // namespace

namespace ProjectIO
{
juce::Result save (const juce::File& file, const ProjectState& state, const SequenceStore& store)
{
    juce::XmlElement root ("RK1200Project");
    root.setAttribute ("version", 1);
    root.setAttribute ("tempo", state.tempo);
    root.setAttribute ("masterVolume", state.masterVolume);
    root.setAttribute ("metronomeVolume", state.metronomeVolume);
    root.setAttribute ("metronome", state.metronome);

    auto* pads = root.createNewChildElement ("Pads");
    for (int i = 0; i < kNumPads; ++i)
    {
        const auto& p = state.pads[(size_t) i];
        auto* e = pads->createNewChildElement ("Pad");
        e->setAttribute ("index", i);
        e->setAttribute ("tune", p.params.tune);
        e->setAttribute ("decay", p.params.decay);
        e->setAttribute ("level", p.params.level);
        e->setAttribute ("dynamic", p.params.velocitySensitive);
        e->setAttribute ("start", (int) p.params.start);
        e->setAttribute ("end", (int) p.params.end);
        if (p.sample != nullptr)
        {
            e->setAttribute ("name", juce::String (p.sample->name));
            e->addTextElement (encodePcm (*p.sample));
        }
    }

    auto* channels = root.createNewChildElement ("Channels");
    for (int i = 0; i < kNumChannels; ++i)
    {
        const auto& c = state.channels[(size_t) i];
        auto* e = channels->createNewChildElement ("Channel");
        e->setAttribute ("index", i);
        e->setAttribute ("volume", c.volume);
        e->setAttribute ("pan", c.pan);
        e->setAttribute ("mute", c.mute);
    }

    {
        ScopedSpinLock sl (store.lock);
        auto* segs = root.createNewChildElement ("Segments");
        for (int i = 0; i < kNumSegments; ++i)
        {
            const auto& s = store.segments[(size_t) i];
            const Segment defaults;
            if (s.isEmpty() && s.bars == defaults.bars && s.beatsPerBar == defaults.beatsPerBar
                && s.swing == defaults.swing && s.quantize == defaults.quantize)
                continue;

            auto* e = segs->createNewChildElement ("Segment");
            e->setAttribute ("index", i);
            e->setAttribute ("bars", s.bars);
            e->setAttribute ("beats", s.beatsPerBar);
            e->setAttribute ("swing", s.swing);
            e->setAttribute ("quantize", (int) s.quantize);

            juce::String events;
            for (int k = 0; k < s.numEvents; ++k)
            {
                const auto& ev = s.events[(size_t) k];
                events << ev.tick << ',' << (int) ev.pad << ',' << (int) ev.velocity << ';';
            }
            e->addTextElement (events);
        }

        juce::String song;
        for (int i = 0; i < store.songLength; ++i)
            song << (int) store.song[(size_t) i].segment << ':' << (int) store.song[(size_t) i].repeats << ';';
        root.createNewChildElement ("Song")->addTextElement (song);
    }

    if (! root.writeTo (file))
        return juce::Result::fail ("Could not write " + file.getFullPathName());
    return juce::Result::ok();
}

juce::Result load (const juce::File& file, ProjectState& state, SequenceStore& store)
{
    auto root = juce::XmlDocument::parse (file);
    if (root == nullptr || ! root->hasTagName ("RK1200Project"))
        return juce::Result::fail (file.getFileName() + " is not an RK-1200 project.");

    ProjectState loaded;
    loaded.tempo = juce::jlimit (kMinTempo, kMaxTempo, root->getDoubleAttribute ("tempo", 90.0));
    loaded.masterVolume = (float) root->getDoubleAttribute ("masterVolume", 0.8);
    loaded.metronomeVolume = (float) root->getDoubleAttribute ("metronomeVolume", 0.5);
    loaded.metronome = root->getBoolAttribute ("metronome", false);

    if (auto* pads = root->getChildByName ("Pads"))
    {
        for (auto* e : pads->getChildWithTagNameIterator ("Pad"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumPads)
                continue;
            auto& p = loaded.pads[(size_t) i];
            p.params.tune = juce::jlimit (kMinTune, kMaxTune, (float) e->getDoubleAttribute ("tune", 0.0));
            p.params.decay = juce::jlimit (0, kMaxDecay, e->getIntAttribute ("decay", kMaxDecay));
            p.params.level = juce::jlimit (0.0f, 1.0f, (float) e->getDoubleAttribute ("level", 1.0));
            p.params.velocitySensitive = e->getBoolAttribute ("dynamic", true);
            p.params.start = (uint32_t) juce::jmax (0, e->getIntAttribute ("start", 0));
            p.params.end = (uint32_t) juce::jmax (0, e->getIntAttribute ("end", 0));

            const auto text = e->getAllSubText().trim();
            if (text.isNotEmpty())
            {
                auto data = std::make_shared<SampleData>();
                data->name = e->getStringAttribute ("name").toStdString();
                data->pcm = decodePcm (text);
                p.sample = std::move (data);
            }
        }
    }

    if (auto* channels = root->getChildByName ("Channels"))
    {
        for (auto* e : channels->getChildWithTagNameIterator ("Channel"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumChannels)
                continue;
            auto& c = loaded.channels[(size_t) i];
            c.volume = juce::jlimit (0.0f, 1.0f, (float) e->getDoubleAttribute ("volume", 0.8));
            c.pan = juce::jlimit (-1.0f, 1.0f, (float) e->getDoubleAttribute ("pan", 0.0));
            c.mute = e->getBoolAttribute ("mute", false);
        }
    }

    // Build the sequence data off to the side, then swap it in under the lock.
    auto fresh = SequenceStore::create();
    if (auto* segs = root->getChildByName ("Segments"))
    {
        for (auto* e : segs->getChildWithTagNameIterator ("Segment"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumSegments)
                continue;
            auto& s = fresh->segments[(size_t) i];
            s.bars = juce::jlimit (1, kMaxBars, e->getIntAttribute ("bars", 2));
            s.beatsPerBar = juce::jlimit (1, 16, e->getIntAttribute ("beats", 4));
            s.swing = juce::jlimit (50, 75, e->getIntAttribute ("swing", 50));
            s.quantize = (Quantize) juce::jlimit (0, (int) Quantize::ThirtySecondTriplet,
                                                  e->getIntAttribute ("quantize", (int) Quantize::Sixteenth));

            for (const auto& token : juce::StringArray::fromTokens (e->getAllSubText(), ";", ""))
            {
                const auto parts = juce::StringArray::fromTokens (token, ",", "");
                if (parts.size() != 3)
                    continue;
                NoteEvent ev;
                ev.tick = parts[0].getIntValue();
                ev.pad = (uint8_t) juce::jlimit (0, kNumPads - 1, parts[1].getIntValue());
                ev.velocity = (uint8_t) juce::jlimit (1, 127, parts[2].getIntValue());
                if (ev.tick >= 0 && ev.tick < s.lengthTicks())
                    s.insert (ev);
            }
        }
    }

    if (auto* song = root->getChildByName ("Song"))
    {
        for (const auto& token : juce::StringArray::fromTokens (song->getAllSubText(), ";", ""))
        {
            const auto parts = juce::StringArray::fromTokens (token, ":", "");
            if (parts.size() != 2 || fresh->songLength >= kMaxSongSteps)
                continue;
            auto& step = fresh->song[(size_t) fresh->songLength++];
            step.segment = (uint8_t) juce::jlimit (0, kNumSegments - 1, parts[0].getIntValue());
            step.repeats = (uint8_t) juce::jlimit (1, 99, parts[1].getIntValue());
        }
    }

    {
        ScopedSpinLock sl (store.lock);
        store.segments = fresh->segments;
        store.song = fresh->song;
        store.songLength = fresh->songLength;
    }

    state = std::move (loaded);
    return juce::Result::ok();
}

SamplePtr importAudioFile (const juce::File& file, const SamplingOptions& options, juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Unsupported or unreadable audio file: " + file.getFileName();
        return nullptr;
    }

    const double rate = reader->sampleRate;
    auto frames = (int64_t) reader->lengthInSamples;
    if (options.maxSeconds > 0.0)
        frames = std::min<int64_t> (frames, (int64_t) std::ceil ((options.maxSeconds + 0.05) * rate));
    if (frames <= 0 || rate <= 0.0)
    {
        error = file.getFileName() + " contains no audio.";
        return nullptr;
    }

    const int numChannels = (int) juce::jmax (1u, reader->numChannels);
    juce::AudioBuffer<float> buffer (numChannels, (int) frames);
    reader->read (&buffer, 0, (int) frames, 0, true, true);

    std::vector<float> mono ((size_t) frames, 0.0f);
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const auto* src = buffer.getReadPointer (ch);
        for (int64_t i = 0; i < frames; ++i)
            mono[(size_t) i] += src[i] / (float) numChannels;
    }

    return sampleFromAudio (mono.data(), mono.size(), rate, options,
                            file.getFileNameWithoutExtension().toUpperCase().substring (0, 12).toStdString());
}

juce::Result exportSample (const SampleData& sample, const juce::File& file)
{
    juce::WavAudioFormat wav;
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
    if (stream == nullptr)
        return juce::Result::fail ("Could not create " + file.getFullPathName());

    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                   .withSampleRate (kNativeSampleRate)
                                                   .withNumChannels (1)
                                                   .withBitsPerSample (16));
    if (writer == nullptr)
        return juce::Result::fail ("Could not create a WAV writer.");

    juce::AudioBuffer<float> buffer (1, (int) sample.pcm.size());
    for (size_t i = 0; i < sample.pcm.size(); ++i)
        buffer.setSample (0, (int) i, sample.pcm[i] * kSampleScale);
    writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    return juce::Result::ok();
}
} // namespace ProjectIO

} // namespace rk

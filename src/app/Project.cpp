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
    // JUCE's own base64 variant ("size.data", what this program writes); standard Base64 is
    // accepted too so that files made by other tools load.
    juce::MemoryBlock block;
    if (! block.fromBase64Encoding (text))
    {
        juce::MemoryOutputStream decoded (block, false);
        if (! juce::Base64::convertFromBase64 (decoded, text.trim()))
            return {};
    }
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
juce::Result save (const juce::File& file, const ProjectState& state, const SequenceStore& store, int parts)
{
    juce::XmlElement root ("RK1200Project");
    root.setAttribute ("version", 2);
    root.setAttribute ("sounds", (parts & Sounds) != 0);
    root.setAttribute ("sequences", (parts & Sequences) != 0);

    root.setAttribute ("tempo", state.tempo);
    root.setAttribute ("masterVolume", state.masterVolume);
    root.setAttribute ("metronomeVolume", state.metronomeVolume);
    root.setAttribute ("metronome", state.metronome);
    root.setAttribute ("metronomeTicks", state.metronomeTicks);
    root.setAttribute ("countIn", state.countInBars);
    root.setAttribute ("dynamicButtons", state.dynamicButtons);
    root.setAttribute ("inputFilter", state.inputFilter);
    root.setAttribute ("inputGainDb", state.inputGainDb);
    root.setAttribute ("sampleSeconds", state.sampleSeconds);
    root.setAttribute ("thresholdDb", state.thresholdDb);
    root.setAttribute ("smpteFps", state.smpteFps);
    root.setAttribute ("smpteStart", state.smpteStart);
    root.setAttribute ("clickTicks", state.clickTicks);

    if ((parts & Sounds) != 0)
    {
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
            e->setAttribute ("loop", p.params.loop);
            e->setAttribute ("loopStart", (int) p.params.loopStart);
            e->setAttribute ("channel", p.params.channel);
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
    }

    if (parts == All)
    {
        // The console: one element per strip plus the master section, attributes by key.
        auto* mixer = root.createNewChildElement ("Mixer");
        for (int st = 0; st < kNumStrips; ++st)
        {
            auto* e = mixer->createNewChildElement ("Strip");
            e->setAttribute ("index", st);
            for (int p = 0; p < kStripParams; ++p)
            {
                const int id = stripParam (st, (StripParam) p);
                e->setAttribute (mixerParamInfo (id).key, state.mixer[(size_t) id]);
            }
        }
        auto* master = mixer->createNewChildElement ("Master");
        for (int p = 0; p < kMasterParams; ++p)
        {
            const int id = masterParam ((MasterParam) p);
            master->setAttribute (mixerParamInfo (id).key, state.mixer[(size_t) id]);
        }
    }

    if ((parts & Sequences) != 0)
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
                events << ev.tick << ',' << (int) ev.pad << ',' << (int) ev.velocity;
                if (ev.tune != kPadTune || (ev.flags & NoteEvent::fixedLevel) != 0)
                    events << ',' << (int) ev.tune << ',' << (int) (ev.flags & NoteEvent::fixedLevel);
                events << ';';
            }
            e->addTextElement (events);
        }

        auto* songs = root.createNewChildElement ("Songs");
        for (int i = 0; i < kNumSongs; ++i)
        {
            const auto& song = store.songs[(size_t) i];
            if (song.isEmpty())
                continue;
            auto* e = songs->createNewChildElement ("Song");
            e->setAttribute ("index", i);
            e->setAttribute ("firstStep", song.firstStep);
            juce::String steps;
            for (int k = 0; k < song.length; ++k)
            {
                const auto& st = song.steps[(size_t) k];
                steps << (int) st.type << ':' << (int) st.value << ':' << (int) st.value2 << ';';
            }
            e->addTextElement (steps);
        }

        auto* mixes = root.createNewChildElement ("Mixes");
        for (int i = 0; i < kNumMixes; ++i)
        {
            const auto& mix = store.mixes[(size_t) i];
            if (! mix.defined)
                continue;
            juce::StringArray v;
            for (auto x : mix.volume)
                v.add (juce::String (x, 4));
            auto* e = mixes->createNewChildElement ("Mix");
            e->setAttribute ("index", i);
            e->setAttribute ("volumes", v.joinIntoString (","));
        }
    }

    if (! root.writeTo (file))
        return juce::Result::fail ("Could not write " + file.getFullPathName());
    return juce::Result::ok();
}

juce::Result load (const juce::File& file, LoadedFile& out)
{
    auto root = juce::XmlDocument::parse (file);
    if (root == nullptr || ! root->hasTagName ("RK1200Project"))
        return juce::Result::fail (file.getFileName() + " is not an RK-1200 file.");

    const int version = root->getIntAttribute ("version", 1);
    out.name = file.getFileNameWithoutExtension().toUpperCase().toStdString();
    out.hasSounds = root->getChildByName ("Pads") != nullptr;
    out.hasSequences = root->getChildByName ("Segments") != nullptr || root->getChildByName ("Songs") != nullptr
                       || root->getChildByName ("Song") != nullptr;

    auto& st = out.state;
    st.tempo = juce::jlimit (kMinTempo, kMaxTempo, root->getDoubleAttribute ("tempo", 90.0));
    st.masterVolume = (float) root->getDoubleAttribute ("masterVolume", 0.8);
    st.metronomeVolume = (float) root->getDoubleAttribute ("metronomeVolume", 0.5);
    st.metronome = root->getBoolAttribute ("metronome", false);
    st.metronomeTicks = juce::jlimit (1, kPpqn * 4, root->getIntAttribute ("metronomeTicks", kPpqn));
    st.countInBars = juce::jlimit (0, 4, root->getIntAttribute ("countIn", 1));
    st.dynamicButtons = root->getBoolAttribute ("dynamicButtons", false);
    st.inputFilter = root->getBoolAttribute ("inputFilter", true);
    st.inputGainDb = (float) juce::jlimit (-12.0, 12.0, root->getDoubleAttribute ("inputGainDb", 0.0));
    st.sampleSeconds = (float) juce::jlimit (0.1, kMaxSampleSeconds, root->getDoubleAttribute ("sampleSeconds", kMaxSampleSeconds));
    st.thresholdDb = (float) juce::jlimit (-60.0, 0.0, root->getDoubleAttribute ("thresholdDb", -30.0));
    st.smpteFps = juce::jlimit (24, 30, root->getIntAttribute ("smpteFps", 25));
    st.smpteStart = juce::jmax (0, root->getIntAttribute ("smpteStart", 90000));
    st.clickTicks = juce::jlimit (1, kPpqn * 4, root->getIntAttribute ("clickTicks", kPpqn));

    if (auto* pads = root->getChildByName ("Pads"))
    {
        for (auto* e : pads->getChildWithTagNameIterator ("Pad"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumPads)
                continue;
            auto& p = st.pads[(size_t) i];
            p.params.tune = juce::jlimit (kMinTune, kMaxTune, (float) e->getDoubleAttribute ("tune", 0.0));
            p.params.decay = juce::jlimit (0, kMaxDecay, e->getIntAttribute ("decay", kMaxDecay));
            p.params.level = juce::jlimit (0.0f, 1.0f, (float) e->getDoubleAttribute ("level", 1.0));
            p.params.velocitySensitive = e->getBoolAttribute ("dynamic", true);
            p.params.start = (uint32_t) juce::jmax (0, e->getIntAttribute ("start", 0));
            p.params.end = (uint32_t) juce::jmax (0, e->getIntAttribute ("end", 0));
            p.params.loop = e->getBoolAttribute ("loop", false);
            p.params.loopStart = (uint32_t) juce::jmax (0, e->getIntAttribute ("loopStart", 0));
            p.params.channel = juce::jlimit (-1, kNumChannels - 1, e->getIntAttribute ("channel", -1));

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
            auto& c = st.channels[(size_t) i];
            c.volume = juce::jlimit (0.0f, 1.0f, (float) e->getDoubleAttribute ("volume", 0.8));
            c.pan = juce::jlimit (-1.0f, 1.0f, (float) e->getDoubleAttribute ("pan", 0.0));
            c.mute = e->getBoolAttribute ("mute", false);
        }
    }

    st.mixer = defaultMixerSettings();
    auto readParam = [&st] (const juce::XmlElement& e, int id) {
        const auto& info = mixerParamInfo (id);
        if (e.hasAttribute (info.key))
            st.mixer[(size_t) id] = juce::jlimit (std::min (info.min, info.max), std::max (info.min, info.max),
                                                  (float) e.getDoubleAttribute (info.key));
    };
    if (auto* mixer = root->getChildByName ("Mixer"))
    {
        for (auto* e : mixer->getChildWithTagNameIterator ("Strip"))
        {
            const int index = e->getIntAttribute ("index", -1);
            if (index >= 0 && index < kNumStrips)
                for (int p = 0; p < kStripParams; ++p)
                    readParam (*e, stripParam (index, (StripParam) p));
        }
        if (auto* master = mixer->getChildByName ("Master"))
            for (int p = 0; p < kMasterParams; ++p)
                readParam (*master, masterParam ((MasterParam) p));
    }
    else
    {
        // Older projects kept a pan per output: it now lives on the console.
        for (int ch = 0; ch < kNumChannels; ++ch)
            st.mixer[(size_t) stripParam (ch, StripParam::Pan)] = st.channels[(size_t) ch].pan;
    }

    auto& seq = *out.sequences;
    if (auto* segs = root->getChildByName ("Segments"))
    {
        for (auto* e : segs->getChildWithTagNameIterator ("Segment"))
        {
            // Version 1 numbered segments from 1 in the interface but stored 0-based: unchanged.
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumSegments)
                continue;
            auto& s = seq.segments[(size_t) i];
            s.bars = juce::jlimit (1, kMaxBars, e->getIntAttribute ("bars", 2));
            s.beatsPerBar = juce::jlimit (1, 16, e->getIntAttribute ("beats", 4));
            s.swing = juce::jlimit (50, 75, e->getIntAttribute ("swing", 50));
            s.quantize = (Quantize) juce::jlimit (0, kNumQuantize - 1, e->getIntAttribute ("quantize", (int) Quantize::Sixteenth));

            for (const auto& token : juce::StringArray::fromTokens (e->getAllSubText(), ";", ""))
            {
                const auto parts = juce::StringArray::fromTokens (token, ",", "");
                if (parts.size() != 3 && parts.size() != 5)
                    continue;
                NoteEvent ev;
                ev.tick = parts[0].getIntValue();
                ev.pad = (uint8_t) juce::jlimit (0, kNumPads - 1, parts[1].getIntValue());
                ev.velocity = (uint8_t) juce::jlimit (1, 127, parts[2].getIntValue());
                if (parts.size() == 5)
                {
                    ev.tune = (int8_t) juce::jlimit (-128, 127, parts[3].getIntValue());
                    ev.flags = parts[4].getIntValue() != 0 ? NoteEvent::fixedLevel : 0;
                }
                if (ev.tick >= 0 && ev.tick < s.lengthTicks())
                    s.insert (ev);
            }
        }
    }

    if (auto* songs = root->getChildByName ("Songs"))
    {
        for (auto* e : songs->getChildWithTagNameIterator ("Song"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumSongs)
                continue;
            auto& song = seq.songs[(size_t) i];
            for (const auto& token : juce::StringArray::fromTokens (e->getAllSubText(), ";", ""))
            {
                const auto parts = juce::StringArray::fromTokens (token, ":", "");
                if (parts.size() != 3)
                    continue;
                SongStep step;
                step.type = (SongStep::Type) juce::jlimit (0, (int) SongStep::Type::MixChange, parts[0].getIntValue());
                step.value = (uint8_t) juce::jlimit (0, 255, parts[1].getIntValue());
                step.value2 = (uint16_t) juce::jlimit (0, 65535, parts[2].getIntValue());
                song.insert (song.length, step);
            }
            song.firstStep = juce::jlimit (0, juce::jmax (0, song.length - 1), e->getIntAttribute ("firstStep", 0));
        }
    }
    else if (auto* old = root->getChildByName ("Song"); old != nullptr && version < 2)
    {
        // Version 1: "segment:repeats;" for a single song.
        auto& song = seq.songs[0];
        for (const auto& token : juce::StringArray::fromTokens (old->getAllSubText(), ";", ""))
        {
            const auto parts = juce::StringArray::fromTokens (token, ":", "");
            if (parts.size() != 2)
                continue;
            const int segIndex = juce::jlimit (0, kNumSegments - 1, parts[0].getIntValue());
            const int reps = juce::jlimit (1, 99, parts[1].getIntValue());
            if (reps > 1)
                song.insert (song.length, { SongStep::Type::RepeatStart, (uint8_t) reps, 0 });
            song.insert (song.length, SongStep::segment (segIndex));
            if (reps > 1)
                song.insert (song.length, { SongStep::Type::RepeatEnd, 0, 0 });
        }
    }

    if (auto* mixes = root->getChildByName ("Mixes"))
    {
        for (auto* e : mixes->getChildWithTagNameIterator ("Mix"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumMixes)
                continue;
            const auto v = juce::StringArray::fromTokens (e->getStringAttribute ("volumes"), ",", "");
            auto& mix = seq.mixes[(size_t) i];
            for (int ch = 0; ch < kNumChannels && ch < v.size(); ++ch)
                mix.volume[(size_t) ch] = juce::jlimit (0.0f, 1.0f, v[ch].getFloatValue());
            mix.defined = true;
        }
    }

    return juce::Result::ok();
}

double audioFileSeconds (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    return reader != nullptr && reader->sampleRate > 0.0 ? (double) reader->lengthInSamples / reader->sampleRate : 0.0;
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
        frames = std::min<int64_t> (frames, (int64_t) std::ceil ((options.maxSeconds + 0.05) * rate * std::max (0.125, options.speed)));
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

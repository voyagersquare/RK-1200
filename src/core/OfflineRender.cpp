// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "OfflineRender.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace rk
{
RenderResult renderOffline (const ProjectState& project, const SequenceStore& sequences, const RenderRequest& req,
                            const std::function<void (const float*, const float*, int)>& sink,
                            const std::function<bool (double)>& progress)
{
    RenderResult result;
    auto engine = std::make_unique<Engine>();
    engine->prepare (req.sampleRate);
    engine->setStopAtSongLoop (true);
    {
        ScopedSpinLock sl (sequences.lock);
        engine->sequences().copyFrom (sequences);
    }

    if (req.song && engine->sequences().songs[(size_t) std::clamp (req.index, 0, kNumSongs - 1)].isEmpty())
    {
        result.error = "The song is empty.";
        return result;
    }

    // The sounds stay alive for the whole render through these references.
    std::vector<SamplePtr> keepAlive;
    auto post = [&engine] (Command c) { engine->postFromUi (c); };
    auto simple = [&post] (Command::Type t, float value = 0.0f, int index = 0) {
        Command c;
        c.type = t;
        c.value = value;
        c.index = index;
        post (c);
    };

    for (int p = 0; p < kNumPads; ++p)
    {
        const auto& pad = project.pads[(size_t) p];
        keepAlive.push_back (pad.sample);
        Command s;
        s.type = Command::Type::SetSample;
        s.index = p;
        s.sample = pad.sample.get();
        post (s);
        Command c;
        c.type = Command::Type::SetPadParams;
        c.index = p;
        c.pad = pad.params;
        post (c);
    }
    for (int ch = 0; ch < kNumChannels; ++ch)
    {
        Command c;
        c.type = Command::Type::SetChannel;
        c.index = ch;
        c.channel = project.channels[(size_t) ch];
        post (c);
    }
    for (int i = 0; i < kNumMixerParams; ++i)
        engine->setMixerParam (i, project.mixer[(size_t) i]);
    simple (Command::Type::SetTempo, (float) project.tempo);
    simple (Command::Type::SetMasterVolume, project.masterVolume);
    simple (Command::Type::SetMetronome, 0.0f);
    simple (Command::Type::SetPlayMode, 0.0f, (int) (req.song ? PlayMode::Song : PlayMode::Segment));
    if (req.song)
        simple (Command::Type::SelectSong, 0.0f, req.index);
    else
        simple (Command::Type::SelectSegment, 0.0f, req.index);
    simple (Command::Type::Play);

    constexpr int block = 512;
    std::vector<float> left (block), right (block);
    const auto maxFrames = (int64_t) (req.maxSeconds * req.sampleRate);

    // A segment loops forever: stop it after exactly `loops` passes.
    int64_t segmentFrames = -1;
    if (! req.song)
    {
        const auto& seg = engine->sequences().segments[(size_t) std::clamp (req.index, 0, kNumSegments - 1)];
        const double seconds = std::max (1, req.loops) * seg.lengthTicks() * 60.0 / (project.tempo * kPpqn);
        segmentFrames = (int64_t) std::llround (seconds * req.sampleRate);
    }

    bool started = false, stopping = false;
    int64_t tailFrames = 0, quietFrames = 0;

    while (result.frames < maxFrames)
    {
        int n = block;
        if (segmentFrames >= 0 && ! stopping)
        {
            if (result.frames >= segmentFrames)
            {
                simple (Command::Type::Stop); // takes effect before the next block's first event
                stopping = true;
            }
            else
            {
                n = (int) std::min<int64_t> (block, segmentFrames - result.frames);
            }
        }

        engine->process (nullptr, left.data(), right.data(), n);
        const auto& st = engine->status();

        if (st.playing.load())
            started = true;
        if (req.song && started && ! st.playing.load())
            stopping = true;

        sink (left.data(), right.data(), n);
        result.frames += n;

        if (stopping)
        {
            float peak = 0.0f;
            for (int i = 0; i < n; ++i)
                peak = std::max ({ peak, std::abs (left[(size_t) i]), std::abs (right[(size_t) i]) });
            quietFrames = peak < 1.0e-5f ? quietFrames + n : 0;
            tailFrames += n;
            if (tailFrames >= req.tailSeconds * req.sampleRate || quietFrames >= 0.25 * req.sampleRate)
                break;
        }

        if (progress && (result.frames / block) % 64 == 0 && ! progress (result.frames / req.sampleRate))
        {
            result.cancelled = true;
            return result;
        }
    }

    result.ok = true;
    return result;
}

} // namespace rk

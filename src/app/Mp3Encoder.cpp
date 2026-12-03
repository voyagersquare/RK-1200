// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "Mp3Encoder.h"

#include <algorithm>
#include <cmath>
#include <vector>

#if RK1200_HAS_MP3
extern "C" {
 #include <layer3.h>
}
#endif

namespace rk
{
struct Mp3Encoder::Impl
{
#if RK1200_HAS_MP3
    shine_t shine = nullptr;
    int perPass = 1152;
    std::vector<int16_t> left, right;

    void encodePass (const Sink& sink)
    {
        int16_t* channels[2] = { left.data(), right.data() };
        int written = 0;
        if (auto* data = shine_encode_buffer (shine, channels, &written); data != nullptr && written > 0)
            sink (data, written);
        left.clear();
        right.clear();
    }

    ~Impl()
    {
        if (shine != nullptr)
            shine_close (shine);
    }
#endif
};

Mp3Encoder::Mp3Encoder() : impl (std::make_unique<Impl>()) {}
Mp3Encoder::~Mp3Encoder() = default;

bool Mp3Encoder::isAvailable() noexcept
{
#if RK1200_HAS_MP3
    return true;
#else
    return false;
#endif
}

bool Mp3Encoder::start (int sampleRate, int kbps, std::string& error)
{
#if RK1200_HAS_MP3
    shine_config_t config;
    shine_set_config_mpeg_defaults (&config.mpeg);
    config.wave.channels = PCM_STEREO;
    config.wave.samplerate = sampleRate;
    config.mpeg.mode = STEREO;
    config.mpeg.bitr = kbps;
    if (shine_check_config (sampleRate, kbps) < 0)
    {
        error = "MP3 does not support this sample rate / bit rate";
        return false;
    }
    impl->shine = shine_initialise (&config);
    if (impl->shine == nullptr)
    {
        error = "Could not start the MP3 encoder";
        return false;
    }
    impl->perPass = shine_samples_per_pass (impl->shine);
    impl->left.reserve ((size_t) impl->perPass);
    impl->right.reserve ((size_t) impl->perPass);
    return true;
#else
    (void) sampleRate;
    (void) kbps;
    error = "This build has no MP3 encoder";
    return false;
#endif
}

void Mp3Encoder::write (const float* l, const float* r, int n, const Sink& sink)
{
#if RK1200_HAS_MP3
    auto toPcm = [] (float x) { return (int16_t) std::lround (std::clamp (x, -1.0f, 1.0f) * 32767.0f); };
    for (int i = 0; i < n; ++i)
    {
        impl->left.push_back (toPcm (l[i]));
        impl->right.push_back (toPcm (r[i]));
        if ((int) impl->left.size() == impl->perPass)
            impl->encodePass (sink);
    }
#else
    (void) l;
    (void) r;
    (void) n;
    (void) sink;
#endif
}

void Mp3Encoder::finish (const Sink& sink)
{
#if RK1200_HAS_MP3
    if (! impl->left.empty())
    {
        impl->left.resize ((size_t) impl->perPass, 0);
        impl->right.resize ((size_t) impl->perPass, 0);
        impl->encodePass (sink);
    }
    int written = 0;
    if (auto* data = shine_flush (impl->shine, &written); data != nullptr && written > 0)
        sink (data, written);
#else
    (void) sink;
#endif
}

} // namespace rk

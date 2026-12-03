// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace rk
{
/** Stereo MP3 encoding with the shine fixed-point encoder (LGPL-2), when it was built in. */
class Mp3Encoder
{
public:
    using Sink = std::function<void (const uint8_t* data, int size)>;

    Mp3Encoder();
    ~Mp3Encoder();

    /** True if the program was built with MP3 support. */
    static bool isAvailable() noexcept;

    /** 32000, 44100 or 48000 Hz; kbps e.g. 128, 192, 256, 320. */
    bool start (int sampleRate, int kbps, std::string& error);
    void write (const float* left, const float* right, int numFrames, const Sink& sink);
    void finish (const Sink& sink);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace rk

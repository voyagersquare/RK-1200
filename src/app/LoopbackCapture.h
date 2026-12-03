// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include "core/Input.h"

#include <atomic>
#include <memory>
#include <string>

namespace rk
{
/** Captures what the computer is playing (the default playback device) through WASAPI
    loopback, mixes it to mono and pushes it into a FifoResampler for the audio thread.
    Windows only; elsewhere start() fails with an explanation. */
class LoopbackCapture
{
public:
    /** `active` is set once `fifo` is prepared and receiving audio; the audio thread must
        only pull from `fifo` while it is true. */
    LoopbackCapture (FifoResampler& fifo, std::atomic<bool>& active);
    ~LoopbackCapture();

    static bool isSupported() noexcept;

    /** Message thread. `outputRate` is the audio device's sample rate. */
    bool start (double outputRate);
    void stop();
    bool isRunning() const noexcept;
    std::string lastError() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace rk

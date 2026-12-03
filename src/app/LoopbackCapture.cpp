// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "LoopbackCapture.h"

#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <mmreg.h>
 #include <mmdeviceapi.h>
 #include <audioclient.h>
 #if defined(_MSC_VER)
  #pragma comment(lib, "ole32.lib")
 #endif
#endif

namespace rk
{
struct LoopbackCapture::Impl
{
    Impl (FifoResampler& f, std::atomic<bool>& a) : fifo (f), active (a) {}

    FifoResampler& fifo;
    std::atomic<bool>& active;
    std::thread thread;
    std::atomic<bool> quit { false }, running { false };
    double outputRate = 48000.0;
    mutable std::mutex errorLock;
    std::string error;

    void setError (const std::string& e)
    {
        std::lock_guard<std::mutex> g (errorLock);
        error = e;
    }

#if defined(_WIN32)
    template <typename T>
    static void release (T*& p)
    {
        if (p != nullptr)
        {
            p->Release();
            p = nullptr;
        }
    }

    /** One capture session on the current default output; returns when stopped or when the
        device goes away (the caller then retries). */
    void runSession()
    {
        IMMDeviceEnumerator* enumerator = nullptr;
        IMMDevice* device = nullptr;
        IAudioClient* client = nullptr;
        IAudioCaptureClient* capture = nullptr;
        WAVEFORMATEX* format = nullptr;

        auto cleanup = [&] {
            active.store (false);
            if (client != nullptr)
                client->Stop();
            release (capture);
            release (client);
            release (device);
            release (enumerator);
            if (format != nullptr)
                CoTaskMemFree (format);
            format = nullptr;
        };

        if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator),
                                      (void**) &enumerator))
            || FAILED (enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &device))
            || FAILED (device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client))
            || FAILED (client->GetMixFormat (&format))
            || FAILED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, format, nullptr))
            || FAILED (client->GetService (__uuidof (IAudioCaptureClient), (void**) &capture)))
        {
            setError ("Cannot open the computer's playback device for capture");
            cleanup();
            return;
        }

        const int channels = std::max<int> (1, format->nChannels);
        const int bytes = std::max<int> (1, format->wBitsPerSample / 8);
        bool isFloat = format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
            isFloat = reinterpret_cast<WAVEFORMATEXTENSIBLE*> (format)->SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT;
        const double rate = (double) format->nSamplesPerSec;

        fifo.prepare (rate, outputRate, 1.0);
        setError ({});
        active.store (true);

        if (FAILED (client->Start()))
        {
            setError ("Cannot start capturing the computer's audio");
            cleanup();
            return;
        }

        std::vector<float> mono;
        auto lastFill = std::chrono::steady_clock::now();

        auto readSample = [&] (const BYTE* p) -> float {
            if (isFloat && bytes == 4)
            {
                float v;
                std::memcpy (&v, p, 4);
                return v;
            }
            switch (bytes)
            {
                case 2: { int16_t v; std::memcpy (&v, p, 2); return v / 32768.0f; }
                case 3: { const int32_t v = (int32_t) ((uint32_t) p[0] << 8 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 24); return (float) (v / 2147483648.0); }
                case 4: { int32_t v; std::memcpy (&v, p, 4); return (float) (v / 2147483648.0); }
                default: return 0.0f;
            }
        };

        while (! quit.load())
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (5));

            UINT32 packet = 0;
            if (FAILED (capture->GetNextPacketSize (&packet)))
                break; // device changed or disappeared: reopen

            bool gotData = false;
            while (packet > 0)
            {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED (capture->GetBuffer (&data, &frames, &flags, nullptr, nullptr)))
                    break;

                mono.assign (frames, 0.0f);
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0 && data != nullptr)
                {
                    const float scale = 1.0f / (float) channels;
                    for (UINT32 f = 0; f < frames; ++f)
                    {
                        float sum = 0.0f;
                        for (int ch = 0; ch < channels; ++ch)
                            sum += readSample (data + ((size_t) f * channels + (size_t) ch) * (size_t) bytes);
                        mono[f] = sum * scale;
                    }
                }
                fifo.push (mono.data(), (int) frames);
                capture->ReleaseBuffer (frames);
                gotData = true;

                if (FAILED (capture->GetNextPacketSize (&packet)))
                    break;
            }

            // Nothing is playing: Windows sends no packets, so keep time running with silence.
            const auto now = std::chrono::steady_clock::now();
            if (gotData)
            {
                lastFill = now;
            }
            else if (now - lastFill > std::chrono::milliseconds (30))
            {
                const double seconds = std::chrono::duration<double> (now - lastFill).count();
                mono.assign ((size_t) std::min (rate * 0.1, seconds * rate), 0.0f);
                fifo.push (mono.data(), (int) mono.size());
                lastFill = now;
            }
        }

        cleanup();
    }

    void run()
    {
        const bool comReady = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
        while (! quit.load())
        {
            runSession();
            for (int i = 0; i < 50 && ! quit.load(); ++i) // retry after a device change
                std::this_thread::sleep_for (std::chrono::milliseconds (20));
        }
        if (comReady)
            CoUninitialize();
        running.store (false);
    }
#else
    void run()
    {
        setError ("Computer audio capture works on Windows only");
        running.store (false);
    }
#endif
};

LoopbackCapture::LoopbackCapture (FifoResampler& fifo, std::atomic<bool>& active)
    : impl (std::make_unique<Impl> (fifo, active))
{
}

LoopbackCapture::~LoopbackCapture()
{
    stop();
}

bool LoopbackCapture::isSupported() noexcept
{
#if defined(_WIN32)
    return true;
#else
    return false;
#endif
}

bool LoopbackCapture::start (double outputRate)
{
    stop();
    if (! isSupported())
    {
        impl->setError ("Computer audio capture works on Windows only");
        return false;
    }
    impl->outputRate = outputRate > 0.0 ? outputRate : 48000.0;
    impl->quit.store (false);
    impl->running.store (true);
    impl->thread = std::thread ([this] { impl->run(); });
    return true;
}

void LoopbackCapture::stop()
{
    impl->active.store (false);
    // Give the audio thread time to finish any pull in progress before the FIFO can change.
    std::this_thread::sleep_for (std::chrono::milliseconds (30));
    impl->quit.store (true);
    if (impl->thread.joinable())
        impl->thread.join();
    impl->running.store (false);
}

bool LoopbackCapture::isRunning() const noexcept
{
    return impl->running.load();
}

std::string LoopbackCapture::lastError() const
{
    std::lock_guard<std::mutex> g (impl->errorLock);
    return impl->error;
}

} // namespace rk

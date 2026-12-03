// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <thread>

namespace rk
{
/** Wait-free single-producer / single-consumer ring buffer. Capacity is N - 1 items. */
template <typename T, size_t N>
class SpscQueue
{
    static_assert ((N & (N - 1)) == 0, "N must be a power of two");

public:
    bool push (const T& item) noexcept
    {
        const auto w = write.load (std::memory_order_relaxed);
        const auto next = (w + 1) & (N - 1);
        if (next == read.load (std::memory_order_acquire))
            return false;
        items[w] = item;
        write.store (next, std::memory_order_release);
        return true;
    }

    bool pop (T& item) noexcept
    {
        const auto r = read.load (std::memory_order_relaxed);
        if (r == write.load (std::memory_order_acquire))
            return false;
        item = items[r];
        read.store ((r + 1) & (N - 1), std::memory_order_release);
        return true;
    }

    void clear() noexcept
    {
        T dummy {};
        while (pop (dummy)) {}
    }

private:
    std::array<T, N> items {};
    std::atomic<size_t> write { 0 }, read { 0 };
};

/** Tiny spin lock. Critical sections guarded by it must be short and never allocate
    while the audio thread may be waiting on it. */
class SpinLock
{
public:
    void lock() noexcept
    {
        for (int spins = 0; flag.test_and_set (std::memory_order_acquire); ++spins)
            if (spins > 64)
                std::this_thread::yield();
    }

    bool tryLock() noexcept { return ! flag.test_and_set (std::memory_order_acquire); }
    void unlock() noexcept { flag.clear (std::memory_order_release); }

private:
    std::atomic_flag flag = ATOMIC_FLAG_INIT;
};

class ScopedSpinLock
{
public:
    explicit ScopedSpinLock (SpinLock& l) noexcept : lock (l) { lock.lock(); }
    ~ScopedSpinLock() { lock.unlock(); }
    ScopedSpinLock (const ScopedSpinLock&) = delete;
    ScopedSpinLock& operator= (const ScopedSpinLock&) = delete;

private:
    SpinLock& lock;
};

} // namespace rk

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa
{

/// Single-producer (audio thread), single-consumer (GUI/message thread) lock-free
/// telemetry ring buffer. Zero heap allocation, trivially copyable payload.
template <typename T, std::size_t CapacityPowerOfTwo>
class LockFreeTelemetryRing
{
    static_assert (std::is_trivially_copyable_v<T>, "Telemetry payload must be trivially copyable");
    static_assert ((CapacityPowerOfTwo & (CapacityPowerOfTwo - 1)) == 0 && CapacityPowerOfTwo >= 2,
                   "Capacity must be a power of two >= 2");

public:
    static constexpr std::size_t capacity = CapacityPowerOfTwo;
    static constexpr std::size_t mask = CapacityPowerOfTwo - 1;

    /// Called exclusively on the real-time audio thread. Returns false if full (drops sample rather than blocking).
    bool tryPush (const T& item) noexcept
    {
        const auto head = writeIndex.load (std::memory_order_relaxed);
        const auto next = (head + 1) & mask;
        if (next == readIndex.load (std::memory_order_acquire))
            return false;

        buffer[head] = item;
        writeIndex.store (next, std::memory_order_release);
        return true;
    }

    /// Called exclusively on the GUI / consumer thread.
    bool tryPop (T& out) noexcept
    {
        const auto tail = readIndex.load (std::memory_order_relaxed);
        if (tail == writeIndex.load (std::memory_order_acquire))
            return false;

        out = buffer[tail];
        readIndex.store ((tail + 1) & mask, std::memory_order_release);
        return true;
    }

    void reset() noexcept
    {
        readIndex.store (0, std::memory_order_relaxed);
        writeIndex.store (0, std::memory_order_relaxed);
    }

private:
    alignas (64) std::atomic<std::size_t> writeIndex { 0 };
    alignas (64) std::atomic<std::size_t> readIndex { 0 };
    std::array<T, CapacityPowerOfTwo> buffer {};
};

/// Base telemetry snapshot common to every Sousaplug processor.
struct MeteringSnapshot
{
    std::atomic<float> inputPeakL { 0.0f };
    std::atomic<float> inputPeakR { 0.0f };
    std::atomic<float> outputPeakL { 0.0f };
    std::atomic<float> outputPeakR { 0.0f };
    std::atomic<std::uint32_t> activeVoiceOrModeCount { 0 };
};

} // namespace sousa

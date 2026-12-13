// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX telemetry consumer (message thread only), framework-free. Turns the frame stream into one finished
// View per 60 Hz presentation so the YUI model only copies values:
//
//  1. Drains LockFreeTelemetryRing<BloomTelemetryFrame, 64> with tryPop, at most 63 pops per tick. Never resets the
//     ring (the audio thread owns the write side).
//  2. The newest frame supplies every steady value (model, matrix, node energies, curve, ...). inputPeak /
//     outputPeak are max-accumulated over the frames drained in the tick.
//  3. wetHistory[64]: a scrolling record of the wet level (one entry per tick, newest LAST, dB mapped -72..0 -> 0..1),
//     the live "bloom envelope" to draw under the predicted bloomCurve.
//  4. MeteringSnapshot peaks are exchanged with 0 (per-channel meters); activeVoiceOrModeCount = active tank nodes.
//  5. `live` turns false after kLiveTimeout without frames; peaks then read 0 and the node energies fade to 0 so a
//     stopped transport never freezes a lit tank on screen.
//  discardPending() drops queued frames when an editor opens.

#pragma once

#include "../dsp/bloom_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace sousa::bloom
{

class BloomTelemetryConsumer
{
public:
    using Ring = LockFreeTelemetryRing<BloomTelemetryFrame, 64>;

    static constexpr int kMaxPopsPerTick = 63;
    static constexpr double kLiveTimeout = 0.250;
    static constexpr std::size_t kHistory = 64;
    static constexpr float kHistoryFloorDb = -72.0f;

    struct View
    {
        BloomTelemetryFrame frame {}; ///< newest steady values + accumulated peaks
        bool hasFrame = false;
        bool live = false;
        float inputPeakL = 0.0f, inputPeakR = 0.0f, outputPeakL = 0.0f, outputPeakR = 0.0f;
        std::uint32_t activeVoiceOrModeCount = 0;
        std::array<float, kHistory> wetHistory {}; ///< newest last
    };

    void discardPending (Ring& ring) noexcept
    {
        BloomTelemetryFrame f;
        for (int i = 0; i < int (Ring::capacity) && ring.tryPop (f); ++i)
        {
        }
        view.hasFrame = false;
        view.live = false;
        view.frame.coreEnergy.fill (0.0f);
        view.frame.swellEnergy.fill (0.0f);
        view.wetHistory.fill (0.0f);
    }

    /// One 60 Hz tick. `now` is a monotonic clock in seconds. Returns the number of frames drained.
    int tick (Ring& ring, MeteringSnapshot* meters, double now) noexcept
    {
        int popped = 0;
        BloomTelemetryFrame f;
        while (popped < kMaxPopsPerTick && ring.tryPop (f))
        {
            const float inPk = popped > 0 ? std::max (view.frame.inputPeak, f.inputPeak) : f.inputPeak;
            const float outPk = popped > 0 ? std::max (view.frame.outputPeak, f.outputPeak) : f.outputPeak;
            view.frame = f;
            view.frame.inputPeak = inPk;
            view.frame.outputPeak = outPk;
            view.hasFrame = true;
            ++popped;
        }
        if (popped > 0)
            lastFrameTime = now;

        if (meters != nullptr)
        {
            view.inputPeakL = meters->inputPeakL.exchange (0.0f, std::memory_order_relaxed);
            view.inputPeakR = meters->inputPeakR.exchange (0.0f, std::memory_order_relaxed);
            view.outputPeakL = meters->outputPeakL.exchange (0.0f, std::memory_order_relaxed);
            view.outputPeakR = meters->outputPeakR.exchange (0.0f, std::memory_order_relaxed);
            view.activeVoiceOrModeCount = meters->activeVoiceOrModeCount.load (std::memory_order_relaxed);
        }

        view.live = view.hasFrame && (now - lastFrameTime) < kLiveTimeout;
        std::rotate (view.wetHistory.begin(), view.wetHistory.begin() + 1, view.wetHistory.end());
        view.wetHistory.back() = view.live ? std::clamp ((view.frame.wetDb - kHistoryFloorDb) / -kHistoryFloorDb, 0.0f, 1.0f) : 0.0f;
        if (! view.live)
        {
            view.frame.inputPeak = view.frame.outputPeak = 0.0f;
            auto fadeOut = [] (auto& arr)
            {
                for (auto& v : arr)
                    v = v > 1.0e-3f ? v * 0.85f : 0.0f; // ~0.1 s fade at 60 Hz
            };
            fadeOut (view.frame.coreEnergy);
            fadeOut (view.frame.swellEnergy);
        }
        return popped;
    }

    const View& getView() const noexcept { return view; }

private:
    View view;
    double lastFrameTime = -1.0e9;
};

} // namespace sousa::bloom

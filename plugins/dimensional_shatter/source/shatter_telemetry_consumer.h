// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// DIMENSIONAL SHATTER telemetry consumer (message thread only), framework-free. Turns the frame stream into one
// finished View per 60 Hz presentation so the YUI model only copies values:
//
//  1. Drains LockFreeTelemetryRing<ShatterTelemetryFrame, 64> with tryPop, at most 63 pops per tick. Never resets
//     the ring (the audio thread owns the write side).
//  2. The newest frame supplies every steady value (dimension, disorder, participation, nodeLevel[144], ...).
//     inputPeak / outputPeak are max-accumulated over the frames drained in the tick.
//  3. MeteringSnapshot peaks are exchanged with 0 (per-channel meters); activeVoiceOrModeCount = active nodes.
//  4. `live` turns false after kLiveTimeout without frames; peaks then read 0 and nodeLevel fades to 0 so a
//     stopped transport never freezes a lit lattice on screen.
//  discardPending() drops queued frames when an editor opens.

#pragma once

#include "../dsp/shatter_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <cstdint>

namespace sousa::shatter
{

class ShatterTelemetryConsumer
{
public:
    using Ring = LockFreeTelemetryRing<ShatterTelemetryFrame, 64>;

    static constexpr int kMaxPopsPerTick = 63;
    static constexpr double kLiveTimeout = 0.250;

    struct View
    {
        ShatterTelemetryFrame frame {}; ///< newest steady values + accumulated peaks
        bool hasFrame = false;
        bool live = false;
        float inputPeakL = 0.0f, inputPeakR = 0.0f, outputPeakL = 0.0f, outputPeakR = 0.0f;
        std::uint32_t activeVoiceOrModeCount = 0;
    };

    void discardPending (Ring& ring) noexcept
    {
        ShatterTelemetryFrame f;
        for (int i = 0; i < int (Ring::capacity) && ring.tryPop (f); ++i)
        {
        }
        view.hasFrame = false;
        view.live = false;
        view.frame.nodeLevel.fill (0.0f);
    }

    /// One 60 Hz tick. `now` is a monotonic clock in seconds. Returns the number of frames drained.
    int tick (Ring& ring, MeteringSnapshot* meters, double now) noexcept
    {
        int popped = 0;
        ShatterTelemetryFrame f;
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
        if (! view.live)
        {
            view.frame.inputPeak = view.frame.outputPeak = 0.0f;
            for (auto& v : view.frame.nodeLevel)
                v = v > 1.0e-3f ? v * 0.85f : 0.0f; // ~0.1 s fade at 60 Hz
        }
        return popped;
    }

    const View& getView() const noexcept { return view; }

private:
    View view;
    double lastFrameTime = -1.0e9;
};

} // namespace sousa::shatter

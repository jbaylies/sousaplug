// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VORTEX SHEET telemetry consumer (message thread only), framework-free. Turns the frame stream into one finished View
// per 60 Hz presentation so the YUI model only copies values:
//
//  1. Drains LockFreeTelemetryRing<VortexTelemetryFrame, 32> with tryPop, at most 31 pops per tick. Never resets the
//     ring (the audio thread owns the write side).
//  2. The newest frame supplies every steady value. inputPeak / outputPeak, ripsNow and tapSpeed / wetGainMax are
//     max-accumulated over the frames drained in the tick (a rip in any drained frame lights the tick).
//  3. densityHistory[64]: vortex density (0..1 of the 81 plaquettes, x 4 and clamped, so 0.25 fills the trace) per
//     tick, newest LAST -- the Heat curve as it happens. wetHistory[64]: wet level, dB mapped -72..0 -> 0..1.
//  4. MeteringSnapshot peaks are exchanged with 0 (per-channel meters); activeVoiceOrModeCount = live vortex count.
//  5. `live` turns false after kLiveTimeout without frames; peaks then read 0 and the spectrum fades to 0 so a stopped
//     transport never freezes a lit display (the sheet itself keeps its last pose).
//  discardPending() drops queued frames when an editor opens.

#pragma once

#include "../dsp/vortex_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace sousa::vortex
{

class VortexTelemetryConsumer
{
public:
    using Ring = LockFreeTelemetryRing<VortexTelemetryFrame, 32>;

    static constexpr int kMaxPopsPerTick = 31;
    static constexpr double kLiveTimeout = 0.250;
    static constexpr std::size_t kHistory = 64;
    static constexpr float kHistoryFloorDb = -72.0f;
    static constexpr float kDensityScale = 4.0f;

    struct View
    {
        VortexTelemetryFrame frame {}; ///< newest steady values + accumulated peaks
        bool hasFrame = false;
        bool live = false;
        float inputPeakL = 0.0f, inputPeakR = 0.0f, outputPeakL = 0.0f, outputPeakR = 0.0f;
        std::uint32_t activeVoiceOrModeCount = 0;
        std::array<float, kHistory> densityHistory {}; ///< newest last
        std::array<float, kHistory> wetHistory {};     ///< newest last
    };

    void discardPending (Ring& ring) noexcept
    {
        VortexTelemetryFrame f;
        for (int i = 0; i < int (Ring::capacity) && ring.tryPop (f); ++i)
        {
        }
        view.hasFrame = false;
        view.live = false;
        view.frame.spectrum.fill (0.0f);
        view.densityHistory.fill (0.0f);
        view.wetHistory.fill (0.0f);
    }

    /// One 60 Hz tick. `now` is a monotonic clock in seconds. Returns the number of frames drained.
    int tick (Ring& ring, MeteringSnapshot* meters, double now) noexcept
    {
        int popped = 0;
        VortexTelemetryFrame f;
        while (popped < kMaxPopsPerTick && ring.tryPop (f))
        {
            const auto& p = view.frame;
            const bool acc = popped > 0;
            const float inPk = acc ? std::max (p.inputPeak, f.inputPeak) : f.inputPeak;
            const float outPk = acc ? std::max (p.outputPeak, f.outputPeak) : f.outputPeak;
            const float rips = acc ? std::max (p.ripsNow, f.ripsNow) : f.ripsNow;
            const float speed = acc ? std::max (p.tapSpeed, f.tapSpeed) : f.tapSpeed;
            const float wg = acc ? std::max (p.wetGainMax, f.wetGainMax) : f.wetGainMax;
            view.frame = f;
            view.frame.inputPeak = inPk;
            view.frame.outputPeak = outPk;
            view.frame.ripsNow = rips;
            view.frame.tapSpeed = speed;
            view.frame.wetGainMax = wg;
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
        std::rotate (view.densityHistory.begin(), view.densityHistory.begin() + 1, view.densityHistory.end());
        view.densityHistory.back() = view.hasFrame ? std::clamp (view.frame.vortexDensity * kDensityScale, 0.0f, 1.0f) : 0.0f;
        std::rotate (view.wetHistory.begin(), view.wetHistory.begin() + 1, view.wetHistory.end());
        view.wetHistory.back() = view.live ? std::clamp ((view.frame.wetDb - kHistoryFloorDb) / -kHistoryFloorDb, 0.0f, 1.0f) : 0.0f;
        if (! view.live)
        {
            view.frame.inputPeak = view.frame.outputPeak = 0.0f;
            view.frame.ripsNow = 0.0f;
            for (auto& v : view.frame.spectrum)
                v = v > 1.0e-3f ? v * 0.85f : 0.0f; // ~0.1 s fade at 60 Hz
        }
        return popped;
    }

    const View& getView() const noexcept { return view; }

private:
    View view;
    double lastFrameTime = -1.0e9;
};

} // namespace sousa::vortex

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SALEM FRACTALIZER telemetry consumer (message thread only), framework-free. Turns the frame stream into one finished
// View per 60 Hz presentation so the YUI model only copies values:
//
//  1. Drains LockFreeTelemetryRing<SalemTelemetryFrame, 64> with tryPop, at most 63 pops per tick. Never resets the
//     ring (the audio thread owns the write side).
//  2. The newest frame supplies every steady value. inputPeak / outputPeak are max-accumulated over the frames
//     drained in the tick.
//  3. bits[64]: the newest frame's 64-bit sign register expanded to 0/1 numbers, index 0 = OLDEST (draw left->right).
//  4. wetHistory[64] (wet level, dB mapped -72..0 -> 0..1) and betaHistory[64] (effective beta) scroll one entry per
//     tick, newest LAST: a level trace and the beta trail for the detent ruler.
//  5. MeteringSnapshot peaks are exchanged with 0 (per-channel meters); activeVoiceOrModeCount = sounding choir voices.
//  6. `live` turns false after kLiveTimeout without frames; peaks then read 0 and the spectrum / histogram / voice
//     levels fade to 0 so a stopped transport never freezes a lit display.
//  discardPending() drops queued frames when an editor opens.

#pragma once

#include "../dsp/salem_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace sousa::salem
{

class SalemTelemetryConsumer
{
public:
    using Ring = LockFreeTelemetryRing<SalemTelemetryFrame, 64>;

    static constexpr int kMaxPopsPerTick = 63;
    static constexpr double kLiveTimeout = 0.250;
    static constexpr std::size_t kHistory = 64;
    static constexpr float kHistoryFloorDb = -72.0f;

    struct View
    {
        SalemTelemetryFrame frame {}; ///< newest steady values + accumulated peaks
        bool hasFrame = false;
        bool live = false;
        float inputPeakL = 0.0f, inputPeakR = 0.0f, outputPeakL = 0.0f, outputPeakR = 0.0f;
        std::uint32_t activeVoiceOrModeCount = 0;
        std::array<float, 64> bits {};               ///< 0/1, oldest first
        std::array<float, kHistory> wetHistory {};   ///< newest last
        std::array<float, kHistory> betaHistory {};  ///< newest last
    };

    SalemTelemetryConsumer() { view.betaHistory.fill (view.frame.beta); }

    void discardPending (Ring& ring) noexcept
    {
        SalemTelemetryFrame f;
        for (int i = 0; i < int (Ring::capacity) && ring.tryPop (f); ++i)
        {
        }
        view.hasFrame = false;
        view.live = false;
        view.frame.spectrum.fill (0.0f);
        view.frame.histogram.fill (0.0f);
        view.frame.voiceLevel.fill (0.0f);
        view.wetHistory.fill (0.0f);
        view.bits.fill (0.0f);
    }

    /// One 60 Hz tick. `now` is a monotonic clock in seconds. Returns the number of frames drained.
    int tick (Ring& ring, MeteringSnapshot* meters, double now) noexcept
    {
        int popped = 0;
        SalemTelemetryFrame f;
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
        {
            lastFrameTime = now;
            for (std::size_t i = 0; i < 64; ++i)
                view.bits[i] = float ((view.frame.bits >> (63 - i)) & 1u);
        }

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
        std::rotate (view.betaHistory.begin(), view.betaHistory.begin() + 1, view.betaHistory.end());
        view.betaHistory.back() = view.frame.beta;
        if (! view.live)
        {
            view.frame.inputPeak = view.frame.outputPeak = 0.0f;
            auto fadeOut = [] (auto& arr)
            {
                for (auto& v : arr)
                    v = v > 1.0e-3f ? v * 0.85f : 0.0f; // ~0.1 s fade at 60 Hz
            };
            fadeOut (view.frame.spectrum);
            fadeOut (view.frame.histogram);
            fadeOut (view.frame.voiceLevel);
        }
        return popped;
    }

    const View& getView() const noexcept { return view; }

private:
    View view;
    double lastFrameTime = -1.0e9;
};

} // namespace sousa::salem

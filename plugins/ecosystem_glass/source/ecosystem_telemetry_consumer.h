// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ECOSYSTEM GLASS telemetry consumer (message thread only), framework-free. Turns the frame stream into one finished
// View per 60 Hz presentation so the YUI model only copies values:
//
//  1. Drains LockFreeTelemetryRing<EcosystemTelemetryFrame, 32> with tryPop, at most 31 pops per tick. Never resets
//     the ring (the audio thread owns the write side).
//  2. The newest frame supplies every steady value. inputPeak / outputPeak are max-accumulated over the frames drained
//     in the tick.
//  3. populationHistory[4 x 64]: the four populations x_i / 4 (0..1, balanced = 0.25) per tick, band-major
//     (band b at [b * 64 .. b * 64 + 63]), newest LAST -- the organism's breathing trace.
//     fossilHistory[64]: phi per tick, newest last -- the glass age trace. orbitHistoryX/Y[64]: the breathing orbit.
//  4. MeteringSnapshot peaks are exchanged with 0 (per-channel meters); activeVoiceOrModeCount = sounding glass voices.
//  5. `live` turns false after kLiveTimeout without frames; peaks then read 0 and the spectrum fades to 0 so a stopped
//     transport never freezes a lit display (the organism and the glass keep their last pose).
//  discardPending() drops queued frames when an editor opens.

#pragma once

#include "../dsp/ecosystem_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace sousa::ecosystem
{

class EcosystemTelemetryConsumer
{
public:
    using Ring = LockFreeTelemetryRing<EcosystemTelemetryFrame, 32>;

    static constexpr int kMaxPopsPerTick = 31;
    static constexpr double kLiveTimeout = 0.250;
    static constexpr std::size_t kHistory = 64;

    struct View
    {
        EcosystemTelemetryFrame frame {}; ///< newest steady values + accumulated peaks
        bool hasFrame = false;
        bool live = false;
        float inputPeakL = 0.0f, inputPeakR = 0.0f, outputPeakL = 0.0f, outputPeakR = 0.0f;
        std::uint32_t activeVoiceOrModeCount = 0;
        std::array<float, kSpecies * kHistory> populationHistory {}; ///< band-major, newest last, x / 4
        std::array<float, kHistory> fossilHistory {};                ///< phi, newest last
        std::array<float, kHistory> orbitHistoryX {}, orbitHistoryY {};
    };

    void discardPending (Ring& ring) noexcept
    {
        EcosystemTelemetryFrame f;
        for (int i = 0; i < int (Ring::capacity) && ring.tryPop (f); ++i)
        {
        }
        view.hasFrame = false;
        view.live = false;
        view.frame.spectrum.fill (0.0f);
        view.populationHistory.fill (0.25f);
        view.fossilHistory.fill (0.0f);
        view.orbitHistoryX.fill (0.0f);
        view.orbitHistoryY.fill (0.0f);
    }

    /// One 60 Hz tick. `now` is a monotonic clock in seconds. Returns the number of frames drained.
    int tick (Ring& ring, MeteringSnapshot* meters, double now) noexcept
    {
        int popped = 0;
        EcosystemTelemetryFrame f;
        while (popped < kMaxPopsPerTick && ring.tryPop (f))
        {
            const auto& p = view.frame;
            const bool acc = popped > 0;
            const float inPk = acc ? std::max (p.inputPeak, f.inputPeak) : f.inputPeak;
            const float outPk = acc ? std::max (p.outputPeak, f.outputPeak) : f.outputPeak;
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
        for (std::size_t b = 0; b < std::size_t (kSpecies); ++b)
        {
            auto first = view.populationHistory.begin() + std::ptrdiff_t (b * kHistory);
            std::rotate (first, first + 1, first + std::ptrdiff_t (kHistory));
            *(first + std::ptrdiff_t (kHistory - 1)) = view.hasFrame ? std::clamp (view.frame.population[b] * 0.25f, 0.0f, 1.0f) : 0.25f;
        }
        push (view.fossilHistory, view.hasFrame ? std::clamp (view.frame.fossilFraction, 0.0f, 1.0f) : 0.0f);
        push (view.orbitHistoryX, view.hasFrame ? view.frame.orbitX : 0.0f);
        push (view.orbitHistoryY, view.hasFrame ? view.frame.orbitY : 0.0f);
        if (! view.live)
        {
            view.frame.inputPeak = view.frame.outputPeak = 0.0f;
            for (auto& v : view.frame.spectrum)
                v = v > 1.0e-3f ? v * 0.85f : 0.0f; // ~0.1 s fade at 60 Hz
        }
        return popped;
    }

    const View& getView() const noexcept { return view; }

private:
    static void push (std::array<float, kHistory>& a, float v) noexcept
    {
        std::rotate (a.begin(), a.begin() + 1, a.end());
        a.back() = v;
    }

    View view = makeInitialView();
    double lastFrameTime = -1.0e9;

    static View makeInitialView() noexcept
    {
        View v;
        v.populationHistory.fill (0.25f);
        v.frame.population.fill (1.0f);
        return v;
    }
};

} // namespace sousa::ecosystem

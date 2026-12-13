// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT telemetry consumer (message thread only), framework-free. Turns the frame stream into one
// finished View per 60 Hz presentation so the YUI model only copies values:
//
//  1. Drains LockFreeTelemetryRing<PhantomTelemetryFrame, 64> with tryPop, at most 63 pops per tick. Never
//     resets the ring (the audio thread owns the write side).
//  2. Newest frame supplies the steady values (smearMs, fade, shape, stereo, bypassed, rms, peakReductionDb,
//     kernelGeneration). inputPeak / outputPeak are max-accumulated over the frames drained in the tick.
//  3. Scope: every frame's 32 min/max buckets (8 samples each) are appended to a rolling history of
//     kScopePoints buckets (256 = 2048 samples = 42.7 ms at 48 kHz), oldest first. A sequence gap or sample-rate
//     change restarts the history (scopeCount counts valid buckets, right-aligned: the newest bucket is always
//     index kScopePoints - 1).
//  4. Static kernel curves: when kernelGeneration changes, the response is fetched through the supplied
//     callable `bool fetch (uint32_t generation, KernelResponse& out)` (PhantomKernelWorker::getResponse); a
//     failed fetch is retried next tick. kernelGeneration in the View is the generation of the curves shown.
//  5. `live` turns false after kLiveTimeout without frames; peaks then read 0.
//     discardPending() drops queued frames when an editor opens.

#pragma once

#include "../dsp/phantom_kernels.h"
#include "../dsp/phantom_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace sousa::phantom
{

class PhantomTelemetryConsumer
{
public:
    using Ring = LockFreeTelemetryRing<PhantomTelemetryFrame, 64>;

    static constexpr int kMaxPopsPerTick = 63;
    static constexpr int kScopeFrames = 8;
    static constexpr int kScopePoints = kScopeFrames * int (kTracePoints); // 256
    static constexpr double kLiveTimeout = 0.250;

    struct View
    {
        PhantomTelemetryFrame frame {};   ///< newest steady values + accumulated peaks
        bool hasFrame = false;
        bool live = false;
        float inputPeakL = 0.0f, inputPeakR = 0.0f, outputPeakL = 0.0f, outputPeakR = 0.0f;
        std::uint32_t activeVoiceOrModeCount = 0;

        int scopeCount = 0;
        std::array<float, kScopePoints> scopeInMin {}, scopeInMax {}, scopeOutMin {}, scopeOutMax {};

        bool hasKernel = false;
        std::uint32_t kernelGeneration = 0; ///< generation of `kernel` (may briefly lag frame.kernelGeneration)
        KernelResponse kernel {};
    };

    /// Drops whatever is queued (editor (re)open: never show stale history).
    void discardPending (Ring& ring) noexcept
    {
        PhantomTelemetryFrame f;
        for (int i = 0; i < int (Ring::capacity) && ring.tryPop (f); ++i)
        {
        }
        clearScope();
        haveLast = false;
    }

    /// One 60 Hz tick. `now` is a monotonic clock in seconds. Returns the number of frames drained.
    template <typename FetchResponse>
    int tick (Ring& ring, MeteringSnapshot* meters, double now, FetchResponse&& fetch)
    {
        int popped = 0;
        PhantomTelemetryFrame f;
        while (popped < kMaxPopsPerTick && ring.tryPop (f))
        {
            ingest (f, popped > 0);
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
            view.frame.inputPeak = view.frame.outputPeak = 0.0f;

        const auto wanted = view.frame.kernelGeneration;
        if (view.hasFrame && wanted != 0 && (! view.hasKernel || wanted != view.kernelGeneration))
        {
            KernelResponse r;
            if (fetch (wanted, r))
            {
                view.kernel = r;
                view.kernelGeneration = wanted;
                view.hasKernel = true;
            }
        }
        return popped;
    }

    const View& getView() const noexcept { return view; }

private:
    void clearScope() noexcept
    {
        view.scopeCount = 0;
        view.scopeInMin.fill (0.0f);
        view.scopeInMax.fill (0.0f);
        view.scopeOutMin.fill (0.0f);
        view.scopeOutMax.fill (0.0f);
    }

    void ingest (const PhantomTelemetryFrame& f, bool accumulating) noexcept
    {
        const bool gap = ! haveLast || f.sequence != lastSequence + 1u || f.sampleRate != lastSampleRate;
        if (gap)
            clearScope();

        const float inPk = accumulating ? std::max (view.frame.inputPeak, f.inputPeak) : f.inputPeak;
        const float outPk = accumulating ? std::max (view.frame.outputPeak, f.outputPeak) : f.outputPeak;
        view.frame = f;
        view.frame.inputPeak = inPk;
        view.frame.outputPeak = outPk;
        view.hasFrame = true;

        // Scroll left by one frame, append the new 32 buckets on the right.
        constexpr auto n = std::size_t (kTracePoints);
        auto scroll = [&] (std::array<float, kScopePoints>& a, const std::array<float, kTracePoints>& add) {
            std::copy (a.begin() + std::ptrdiff_t (n), a.end(), a.begin());
            std::copy (add.begin(), add.end(), a.end() - std::ptrdiff_t (n));
        };
        scroll (view.scopeInMin, f.inMin);
        scroll (view.scopeInMax, f.inMax);
        scroll (view.scopeOutMin, f.outMin);
        scroll (view.scopeOutMax, f.outMax);
        view.scopeCount = std::min (kScopePoints, view.scopeCount + int (n));

        lastSequence = f.sequence;
        lastSampleRate = f.sampleRate;
        haveLast = true;
    }

    View view;
    bool haveLast = false;
    std::uint32_t lastSequence = 0;
    float lastSampleRate = 0.0f;
    double lastFrameTime = -1.0e9;
};

} // namespace sousa::phantom

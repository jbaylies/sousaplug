// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION telemetry consumer (message thread only), framework-free. Implements the UI spec's
// "Consumer and event lifetime" rules so the YUI model only has to copy a finished view:
//
//  1. One consumer drains LockFreeTelemetryRing<IgnitionTelemetryFrame, 64> with tryPop until empty,
//     bounded at 63 pops per tick (60 Hz). Never resets the ring (it is live on the audio thread).
//  2. Frames are processed in order. Peaks are max-accumulated and each event mask OR-accumulated until
//     the next presentation; masks are restricted to valid slots. The newest frame supplies the steady
//     values. Every trace pair is appended to a bounded history.
//  3. Event ages: per slot and per event type, seconds since the last ignition / release (capped at
//     kAgeCap). The GUI fades marks over its own 160 ms; a held event is never replayed on repaint.
//  4. History breaks on sequence gaps, sample-rate, focus and mode changes; mode changes also clear bank
//     state. After kLiveTimeout without data `live` turns false and transient ages are cleared.
//     discardPending() drops queued frames when an editor opens.
//
// History presentation (fixed-length arrays, kHistoryPoints): the newest 32 points intact plus up to
// 224 older points evenly sampled from the last 80 ms (capped at 1024 stored pairs), oldest first.
// historyBreak[i] = 1 when point i must not be joined to point i-1 (not adjacent in the original
// stream, or >= 0.25 orbit units apart): draw a dot there instead of a chord.

#pragma once

#include "../dsp/ignition_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace sousa::ignition
{

class IgnitionTelemetryConsumer
{
public:
    using Ring = sousa::LockFreeTelemetryRing<IgnitionTelemetryFrame, 64>;

    static constexpr int kMaxPopsPerTick = 63;
    static constexpr int kStoredPairs = 1024;
    static constexpr double kHistorySeconds = 0.080;
    static constexpr int kRecentPoints = 32;
    static constexpr int kHistoryPoints = 256;
    static constexpr float kJoinDistance = 0.25f;
    static constexpr double kLiveTimeout = 0.250;
    static constexpr float kAgeCap = 1.0f;

    /// What one presentation publishes.
    struct View
    {
        IgnitionTelemetryFrame frame {};   ///< newest steady values, accumulated peaks and masks
        bool hasFrame = false;
        bool live = false;
        int latchCount = 0;
        float inputPeakL = 0.0f, inputPeakR = 0.0f, outputPeakL = 0.0f, outputPeakR = 0.0f;
        std::uint32_t activeVoiceOrModeCount = 0;
        int historyCount = 0;
        std::array<float, kHistoryPoints> historyX {}, historyY {}, historyAge {}, historyBreak {};
        std::array<float, kMaxVoices> ignitionAge {}, releaseAge {};
    };

    IgnitionTelemetryConsumer() noexcept { clearTransients(); }

    /// Drops whatever is queued (editor (re)open: never show stale history).
    void discardPending (Ring& ring) noexcept
    {
        IgnitionTelemetryFrame f;
        for (int i = 0; i < int (Ring::capacity) && ring.tryPop (f); ++i)
        {
        }
        clearHistory();
    }

    /// One 60 Hz tick. `now` is a monotonic message-thread clock in seconds. Returns the number of frames drained.
    int tick (Ring& ring, sousa::MeteringSnapshot* meters, double now) noexcept
    {
        int popped = 0;
        bool accumulating = false;
        IgnitionTelemetryFrame f;
        while (popped < kMaxPopsPerTick && ring.tryPop (f))
        {
            ++popped;
            ingest (f, now, accumulating);
            accumulating = true;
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
            clearTransients();
            view.frame.inputPeak = view.frame.outputPeak = 0.0f;
            view.frame.ignitionEventMask = view.frame.releaseEventMask = 0;
        }
        else if (popped == 0)
        {
            // Nothing new this tick: events were already presented once.
            view.frame.ignitionEventMask = view.frame.releaseEventMask = 0;
        }

        for (int v = 0; v < int (kMaxVoices); ++v)
        {
            const auto i = std::size_t (v);
            view.ignitionAge[i] = lastIgnition[i] < 0.0 ? kAgeCap : float (std::min (double (kAgeCap), now - lastIgnition[i]));
            view.releaseAge[i] = lastRelease[i] < 0.0 ? kAgeCap : float (std::min (double (kAgeCap), now - lastRelease[i]));
        }
        presentHistory();
        return popped;
    }

    const View& getView() const noexcept { return view; }

private:
    struct Point
    {
        float x, y;
        double t;          ///< audio time in seconds (sequence-derived)
        std::uint64_t idx; ///< absolute decimated-sample index, for adjacency
    };

    void clearTransients() noexcept
    {
        lastIgnition.fill (-1.0);
        lastRelease.fill (-1.0);
    }

    void clearHistory() noexcept
    {
        histHead = 0;
        histSize = 0;
        haveLast = false;
    }

    void ingest (const IgnitionTelemetryFrame& f, double now, bool accumulating) noexcept
    {
        // (sequence wrap at 2^32 frames, ~265 days at 48 kHz, also restarts the history)
        const bool gap = ! haveLast || f.sequence != lastSequence + 1u || f.sequence == 0 || f.sampleRate != lastFrame.sampleRate
                         || f.focusVoice != lastFrame.focusVoice || f.mode != lastFrame.mode;
        if (haveLast && f.mode != lastFrame.mode)
            clearTransients(); // bank state belongs to the old mode
        if (gap)
            clearHistory();

        const int valid = std::clamp (int (f.numVoices), 0, int (kMaxVoices));
        const std::uint32_t validMask = valid >= 32 ? 0xFFFFFFFFu : ((1u << valid) - 1u);

        IgnitionTelemetryFrame merged = f;
        merged.latchedMask &= validMask;
        merged.aboveThresholdMask &= validMask;
        merged.ignitionEventMask &= validMask;
        merged.releaseEventMask &= validMask;
        if (accumulating)
        {
            merged.inputPeak = std::max (merged.inputPeak, view.frame.inputPeak);
            merged.outputPeak = std::max (merged.outputPeak, view.frame.outputPeak);
            merged.ignitionEventMask |= view.frame.ignitionEventMask;
            merged.releaseEventMask |= view.frame.releaseEventMask;
        }
        view.frame = merged;
        view.hasFrame = true;
        view.latchCount = 0;
        for (int v = 0; v < valid; ++v)
            view.latchCount += (merged.latchedMask >> v) & 1u;

        for (int v = 0; v < valid; ++v)
        {
            if ((f.ignitionEventMask >> v) & 1u)
                lastIgnition[std::size_t (v)] = now;
            if ((f.releaseEventMask >> v) & 1u)
                lastRelease[std::size_t (v)] = now;
        }

        // Trace history (only for a valid focus slot).
        if (f.sampleRate > 0.0f && f.focusVoice < valid)
        {
            constexpr std::uint64_t stride = kFrameSamples / kTracePoints;
            const std::uint64_t base = std::uint64_t (f.sequence) * kTracePoints;
            for (std::size_t k = 0; k < kTracePoints; ++k)
            {
                const float x = f.traceX[k], y = f.traceY[k];
                if (! std::isfinite (x) || ! std::isfinite (y))
                {
                    lastWasInvalid = true;
                    continue;
                }
                const std::uint64_t idx = base + k + (lastWasInvalid ? (std::uint64_t (1) << 40) : 0); // force a break
                lastWasInvalid = false;
                const double t = double (base + k) * double (stride) / double (f.sampleRate);
                hist[std::size_t ((histHead + histSize) % kStoredPairs)] = { x, y, t, idx };
                if (histSize < kStoredPairs)
                    ++histSize;
                else
                    histHead = (histHead + 1) % kStoredPairs;
            }
        }

        lastFrame = f;
        lastSequence = f.sequence;
        haveLast = true;
    }

    const Point& histAt (int i) const noexcept { return hist[std::size_t ((histHead + i) % kStoredPairs)]; }

    void presentHistory() noexcept
    {
        view.historyX.fill (0.0f);
        view.historyY.fill (0.0f);
        view.historyAge.fill (0.0f);
        view.historyBreak.fill (1.0f);
        view.historyCount = 0;
        if (histSize == 0 || ! view.live)
            return;

        // Keep the last 80 ms.
        const double newestT = histAt (histSize - 1).t;
        int first = 0;
        while (first < histSize - 1 && newestT - histAt (first).t > kHistorySeconds)
            ++first;
        const int avail = histSize - first;
        const int recent = std::min (kRecentPoints, avail);
        const int older = avail - recent;
        const int olderOut = std::min (older, kHistoryPoints - kRecentPoints);

        int out = 0;
        int prevSrc = -1;
        auto emit = [&] (int src) {
            const auto& pt = histAt (src);
            const auto o = std::size_t (out);
            view.historyX[o] = pt.x;
            view.historyY[o] = pt.y;
            view.historyAge[o] = float (newestT - pt.t);
            bool join = prevSrc >= 0 && src == prevSrc + 1 && pt.idx == histAt (prevSrc).idx + 1;
            if (join)
            {
                const float dx = pt.x - histAt (prevSrc).x, dy = pt.y - histAt (prevSrc).y;
                join = std::sqrt (dx * dx + dy * dy) < kJoinDistance;
            }
            view.historyBreak[o] = join ? 0.0f : 1.0f;
            prevSrc = src;
            ++out;
        };
        for (int k = 0; k < olderOut; ++k)
            emit (first + int ((long long) k * older / olderOut));
        for (int k = 0; k < recent; ++k)
            emit (first + older + k);
        view.historyCount = out;
    }

    View view;
    std::array<Point, kStoredPairs> hist {};
    int histHead = 0, histSize = 0;
    bool haveLast = false, lastWasInvalid = false;
    std::uint32_t lastSequence = 0;
    IgnitionTelemetryFrame lastFrame {};
    double lastFrameTime = -1.0e9;
    std::array<double, kMaxVoices> lastIgnition {}, lastRelease {};
};

} // namespace sousa::ignition

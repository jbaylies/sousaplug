// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT stereo engine prototype (T-007). Framework-free.
//
// Signal flow (per sample, zero latency):
//     m = (L + R) / 2, s = (L - R) / 2
//     m' = Kmid * m, s' = Kside * s            (ZeroLatencyConvolver, two slots each for crossfades)
//     L' = m' + s',  R' = m' - s'
//     out = output gain * mix(dry, wet; bypass fade)
// Stereo "Linked": Kmid == Kside (identical to running L and R through the same kernel).
// Stereo "M/S Wide": Kside is a different, decorrelated flat kernel. Mono sum (L' + R') / 2 = Kmid * m stays
// flat, unlike an L/R-decorrelated design whose mono sum has nulls deeper than -50 dB (report §4.4).
//
// Threads:
//   * prepare()                    message thread (allocates), audio stopped.
//   * postKernels()                any ONE non-audio thread (design worker). Lock-free single-slot mailbox;
//                                  returns false if the previous kernel has not been picked up yet.
//   * process(), setOutputGainDb(), setBypassed()   audio thread. Allocation-free, lock-free.
//   * telemetry().tryPop()         GUI thread.
// Kernel swaps: the audio thread picks up a posted kernel pair at the start of a process() call when no fade is
// running, loads it into the idle convolver slot (P small FFTs, allocation-free) and crossfades equal-gain over
// params::kKernelFadeMs.

#pragma once

#include "phantom_kernels.h"
#include "phantom_params.h"
#include "phantom_telemetry.h"

#include <sousa_dsp/zero_latency_convolver.h>
#include <sousa_params/telemetry.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sousa::phantom
{

enum class Stereo : int
{
    Linked = 0,
    MidSideWide = 1
};

/// A designed kernel pair + metadata, produced off the audio thread.
struct KernelPair
{
    std::vector<float> mid, side;
    KernelSpec spec;
    Stereo stereo = Stereo::Linked;
    KernelResponse response; ///< of the mid kernel (what the mono / centre image hears)
};

/// Design the mid/side kernels for a spec. Not real-time safe.
inline KernelPair designKernelPair (const KernelSpec& spec, Stereo stereo)
{
    KernelPair p;
    p.spec = spec;
    p.stereo = stereo;
    p.mid = designKernel (spec);
    if (stereo == Stereo::Linked)
        p.side = p.mid;
    else
    {
        KernelSpec s = spec;
        switch (spec.shape)
        {
            case Shape::Fall: s.shape = Shape::Rise; break;
            case Shape::Rise: s.shape = Shape::Fall; break;
            case Shape::Scatter: s.seed = spec.seed + 1; break;
            case Shape::Littlewood:
            case Shape::count: break;
        }
        p.side = designKernel (s);
        if (spec.shape == Shape::Littlewood)
            std::reverse (p.side.begin(), p.side.end()); // time reversal: same |H|, different phase
    }
    p.response = analyseKernel (p.mid, spec.sampleRate);
    return p;
}

class PhantomEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<PhantomTelemetryFrame, 64>;

    /// Partition size: 64 up to 50 kHz, 128 up to 100 kHz, 256 above (T-007 §5 benchmark).
    static std::size_t partitionSizeFor (double sampleRate) noexcept
    {
        return sampleRate <= 50000.0 ? 64 : (sampleRate <= 100000.0 ? 128 : 256);
    }

    /// Allocates. maxTaps covers the 40 ms Smear maximum at this rate.
    void prepare (double sampleRate, std::size_t maxBlockSize)
    {
        sr = sampleRate;
        maxBlock = std::max<std::size_t> (maxBlockSize, 1);
        maxTaps = std::size_t (std::ceil (double (params::spec (params::smearMs).maxValue) * 1e-3 * sr)) + 1;
        const std::size_t B = partitionSizeFor (sr);
        convM.prepare (maxTaps, B);
        convS.prepare (maxTaps, B);
        for (auto* v : { &m, &s, &m0, &m1, &s0, &s1 })
            v->assign (maxBlock, 0.0f);
        mbMid.assign (maxTaps, 0.0f);
        mbSide.assign (maxTaps, 0.0f);
        fadeLen = std::max (1, int (std::lround (params::kKernelFadeMs * 1e-3 * sr)));
        peakFrames = std::clamp (int (std::ceil (0.05 * sr / double (kFrameSamples))), 1, int (kPeakHist));
        gainSmoothCoeff = float (std::exp (-1.0 / (params::spec (params::outputDb).smoothingMs * 1e-3 * sr)));
        reset();
    }

    void reset() noexcept
    {
        convM.reset();
        convS.reset();
        fading = false;
        fadePos = 0;
        gain = gainTarget;
        bypassMix = bypassTarget ? 1.0f : 0.0f;
        frame = {};
        framePos = 0;
        std::fill (std::begin (inPeakHist), std::end (inPeakHist), 0.0f);
        std::fill (std::begin (outPeakHist), std::end (outPeakHist), 0.0f);
    }

    /// Load kernels immediately (no fade). Message thread, audio stopped (e.g. end of prepareToPlay).
    void setKernelsImmediately (const KernelPair& p) noexcept
    {
        convM.deactivate (1 - activeSlot);
        convS.deactivate (1 - activeSlot);
        convM.loadKernel (activeSlot, p.mid.data(), p.mid.size());
        convS.loadKernel (activeSlot, p.side.data(), p.side.size());
        cur = Meta { ++generationCounter, float (double (p.mid.size()) / sr * 1e3), std::uint8_t (p.spec.shape), std::uint8_t (p.stereo) };
        fading = false;
    }

    /// Post a kernel pair from the design thread. Returns false (and copies nothing) if the mailbox is busy.
    bool postKernels (const KernelPair& p) noexcept
    {
        int expected = kEmpty;
        if (! mbState.compare_exchange_strong (expected, kWriting, std::memory_order_acquire))
            return false;
        mbNMid = std::min (p.mid.size(), maxTaps);
        mbNSide = std::min (p.side.size(), maxTaps);
        std::copy_n (p.mid.begin(), mbNMid, mbMid.begin());
        std::copy_n (p.side.begin(), mbNSide, mbSide.begin());
        mbMeta = Meta { 0, float (double (p.mid.size()) / sr * 1e3), std::uint8_t (p.spec.shape), std::uint8_t (p.stereo) };
        mbState.store (kReady, std::memory_order_release);
        return true;
    }

    bool kernelPending() const noexcept { return mbState.load (std::memory_order_acquire) != kEmpty; }
    bool isFading() const noexcept { return fading; }
    std::uint32_t kernelGeneration() const noexcept { return cur.generation; }

    void setOutputGainDb (float db) noexcept { gainTarget = std::pow (10.0f, params::legalise (params::outputDb, db) / 20.0f); }
    void setBypassed (bool b) noexcept { bypassTarget = b; }

    TelemetryRing& telemetry() noexcept { return ring; }

    /// In-place stereo processing. Any n (internally chunked to maxBlock).
    void process (float* left, float* right, std::size_t n) noexcept
    {
        while (n > 0)
        {
            const std::size_t c = std::min (n, maxBlock);
            processChunk (left, right, c);
            left += c;
            right += c;
            n -= c;
        }
    }

private:
    struct Meta
    {
        std::uint32_t generation = 0;
        float smearMs = 0.0f;
        std::uint8_t shape = 0, stereo = 0;
    };

    void processChunk (float* L, float* R, std::size_t n) noexcept
    {
        if (! fading && mbState.load (std::memory_order_acquire) == kReady)
        {
            const int idle = 1 - activeSlot;
            convM.loadKernel (idle, mbMid.data(), mbNMid);
            convS.loadKernel (idle, mbSide.data(), mbNSide);
            cur = mbMeta;
            cur.generation = ++generationCounter;
            mbState.store (kEmpty, std::memory_order_release);
            fading = true;
            fadePos = 0;
        }

        for (std::size_t i = 0; i < n; ++i)
        {
            m[i] = 0.5f * (L[i] + R[i]);
            s[i] = 0.5f * (L[i] - R[i]);
        }
        convM.process (m.data(), m0.data(), m1.data(), n);
        convS.process (s.data(), s0.data(), s1.data(), n);

        const float* mA = activeSlot == 0 ? m0.data() : m1.data();
        const float* sA = activeSlot == 0 ? s0.data() : s1.data();
        const float* mB = activeSlot == 0 ? m1.data() : m0.data();
        const float* sB = activeSlot == 0 ? s1.data() : s0.data();
        const float invFade = 1.0f / float (fadeLen);
        const float bypassStep = invFade;

        for (std::size_t i = 0; i < n; ++i)
        {
            float mw = mA[i], sw = sA[i];
            if (fading)
            {
                const float g = float (fadePos) * invFade; // equal-gain: no boost where kernels agree
                mw += g * (mB[i] - mw);
                sw += g * (sB[i] - sw);
                if (++fadePos >= fadeLen)
                    finishFade();
                // after finishFade() the new slot is active for the next samples; the buffers stay valid
                if (! fading)
                {
                    mA = activeSlot == 0 ? m0.data() : m1.data();
                    sA = activeSlot == 0 ? s0.data() : s1.data();
                }
            }
            const float dryL = L[i], dryR = R[i];
            float wl = mw + sw, wr = mw - sw;

            // bypass crossfade (linear, kKernelFadeMs)
            const float bt = bypassTarget ? 1.0f : 0.0f;
            if (bypassMix != bt)
                bypassMix = bt > bypassMix ? std::min (bt, bypassMix + bypassStep) : std::max (bt, bypassMix - bypassStep);
            wl += bypassMix * (dryL - wl);
            wr += bypassMix * (dryR - wr);

            gain = gainTarget + gainSmoothCoeff * (gain - gainTarget);
            L[i] = gain * wl;
            R[i] = gain * wr;

            // telemetry (mid channel trace, stereo peaks)
            frame.inputPeak = std::max (frame.inputPeak, std::max (std::fabs (dryL), std::fabs (dryR)));
            frame.outputPeak = std::max (frame.outputPeak, std::max (std::fabs (L[i]), std::fabs (R[i])));
            preGainPeak = std::max (preGainPeak, std::max (std::fabs (wl), std::fabs (wr)));
            sumIn += 0.5 * (double (dryL) * dryL + double (dryR) * dryR);
            sumOut += 0.5 * (double (L[i]) * L[i] + double (R[i]) * R[i]);
            const std::size_t b = framePos / (kFrameSamples / kTracePoints);
            const float mi = 0.5f * (dryL + dryR), mo = 0.5f * (wl + wr);
            if (framePos % (kFrameSamples / kTracePoints) == 0)
            {
                frame.inMin[b] = frame.inMax[b] = mi;
                frame.outMin[b] = frame.outMax[b] = mo;
            }
            else
            {
                frame.inMin[b] = std::min (frame.inMin[b], mi);
                frame.inMax[b] = std::max (frame.inMax[b], mi);
                frame.outMin[b] = std::min (frame.outMin[b], mo);
                frame.outMax[b] = std::max (frame.outMax[b], mo);
            }
            if (++framePos == kFrameSamples)
                emitFrame();
        }
    }

    void finishFade() noexcept
    {
        const int old = activeSlot;
        activeSlot = 1 - activeSlot;
        convM.deactivate (old);
        convS.deactivate (old);
        fading = false;
    }

    void emitFrame() noexcept
    {
        inPeakHist[histPos] = frame.inputPeak;
        outPeakHist[histPos] = preGainPeak;
        histPos = (histPos + 1) % std::size_t (peakFrames);
        float ip = 0.0f, op = 0.0f;
        for (int k = 0; k < peakFrames; ++k)
        {
            ip = std::max (ip, inPeakHist[k]);
            op = std::max (op, outPeakHist[k]);
        }
        frame.peakReductionDb = (ip > 1e-6f && op > 1e-9f) ? 20.0f * std::log10 (ip / op) : 0.0f;
        frame.sequence = ++sequence;
        frame.kernelGeneration = cur.generation;
        frame.sampleRate = float (sr);
        frame.smearMs = cur.smearMs;
        frame.fade = fading ? float (fadePos) / float (fadeLen) : 1.0f;
        frame.inputRms = float (std::sqrt (sumIn / double (kFrameSamples)));
        frame.outputRms = float (std::sqrt (sumOut / double (kFrameSamples)));
        frame.shape = cur.shape;
        frame.stereo = cur.stereo;
        frame.bypassed = bypassTarget ? 1 : 0;
        ring.tryPush (frame); // drops if the GUI is not draining: never blocks
        frame.inputPeak = frame.outputPeak = 0.0f;
        preGainPeak = 0.0f;
        sumIn = sumOut = 0.0;
        framePos = 0;
    }

    static constexpr int kEmpty = 0, kWriting = 1, kReady = 2;
    static constexpr std::size_t kPeakHist = 32;

    double sr = 48000.0;
    std::size_t maxBlock = 512, maxTaps = 0;
    dsp::ZeroLatencyConvolver convM, convS;
    std::vector<float> m, s, m0, m1, s0, s1;
    int activeSlot = 0;
    bool fading = false;
    int fadePos = 0, fadeLen = 1440;

    std::atomic<int> mbState { kEmpty };
    std::vector<float> mbMid, mbSide;
    std::size_t mbNMid = 0, mbNSide = 0;
    Meta mbMeta, cur;
    std::uint32_t generationCounter = 0;

    float gain = 1.0f, gainTarget = 1.0f, gainSmoothCoeff = 0.999f;
    bool bypassTarget = false;
    float bypassMix = 0.0f;

    TelemetryRing ring;
    PhantomTelemetryFrame frame {};
    std::uint32_t sequence = 0;
    std::uint32_t framePos = 0;
    float preGainPeak = 0.0f;
    double sumIn = 0.0, sumOut = 0.0;
    float inPeakHist[kPeakHist] {}, outPeakHist[kPeakHist] {};
    std::size_t histPos = 0;
    int peakFrames = 10;
};

} // namespace sousa::phantom

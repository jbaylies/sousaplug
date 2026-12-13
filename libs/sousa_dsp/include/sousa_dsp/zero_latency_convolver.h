// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Zero-latency FIR convolver for kernels up to a few thousand taps (T-007, PHANTOM TRANSIENT).
//
// Structure (Gardner-style hybrid, single partition size B):
//   * head  = taps [0, B)        : direct-form FIR, evaluated per sample  -> zero latency
//   * tail  = taps [B, N)        : uniformly partitioned overlap-save (UPOLS) in the frequency domain,
//                                  FFT size 2B, ceil((N - B) / B) partitions. The tail is delayed by B taps,
//                                  so the tail output for block j+1 is computed at the end of block j:
//                                  no added latency, exact linear convolution (to float rounding).
//
// Two kernel *slots* share one input history / frequency-domain delay line (FDL). Loading a kernel into the
// idle slot is allocation-free and gives that slot full input history immediately, so the caller can
// crossfade slot outputs with no start-up transient (PhantomEngine does this for parameter changes).
//
// Real-time contract: prepare() allocates (call from prepareToPlay / message thread). process(),
// loadKernel(), deactivate(), reset() are allocation-free, lock-free, noexcept. loadKernel() costs
// P real FFTs of size 2B (~0.05-0.2 ms at N = 2048-4096 on Apple M4) - call it from the audio thread only
// at a block boundary of the host callback, or from the owning thread while the audio thread is stopped.
//
// Work is spread unevenly: every B samples one FFT + P complex MACs + one IFFT per active slot is done
// at the block boundary. Host callbacks of any size (including 1 sample) are supported.

#pragma once

#include "real_fft.h"
#include "simd4.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstring>
#include <vector>

namespace sousa::dsp
{

class ZeroLatencyConvolver
{
public:
    static constexpr int kSlots = 2;

    /// maxTaps >= 1, blockSize power of two >= 16. Allocates.
    void prepare (std::size_t maxTaps, std::size_t blockSize)
    {
        B = blockSize;
        K = B + 1;
        maxN = maxTaps;
        P = maxTaps > B ? (maxTaps - B + B - 1) / B : 0;
        fft.prepare (2 * B);
        window.assign (2 * B, 0.0f);
        fdlRe.assign (std::max<std::size_t> (P, 1) * K, 0.0f);
        fdlIm.assign (fdlRe.size(), 0.0f);
        accRe.assign (K, 0.0f);
        accIm.assign (K, 0.0f);
        timeBuf.assign (2 * B, 0.0f);
        for (auto& s : slots)
        {
            s.headRev.assign (B, 0.0f);
            s.hRe.assign (fdlRe.size(), 0.0f);
            s.hIm.assign (fdlRe.size(), 0.0f);
            s.tailOut.assign (B, 0.0f);
            s.parts = 0;
            s.active = false;
        }
        reset();
    }

    void reset() noexcept
    {
        std::fill (window.begin(), window.end(), 0.0f);
        std::fill (fdlRe.begin(), fdlRe.end(), 0.0f);
        std::fill (fdlIm.begin(), fdlIm.end(), 0.0f);
        for (auto& s : slots)
            std::fill (s.tailOut.begin(), s.tailOut.end(), 0.0f);
        pos = 0;
        newest = 0;
    }

    std::size_t blockSize() const noexcept { return B; }
    std::size_t maxTaps() const noexcept { return maxN; }
    bool isActive (int slot) const noexcept { return slots[slot].active; }

    /// Load h[0..n) into `slot` (n is clamped to maxTaps) and activate it. Allocation-free.
    /// The slot's output is exact from the next processed sample on (full input history is used).
    void loadKernel (int slot, const float* h, std::size_t n) noexcept
    {
        auto& s = slots[slot];
        n = std::min (n, maxN);
        // head, reversed: y[n] = sum_k h[k] x[n-k] = dot (window[pos+1 .. pos+B], headRev)
        for (std::size_t k = 0; k < B; ++k)
            s.headRev[B - 1 - k] = k < n ? h[k] : 0.0f;
        s.parts = n > B ? (n - B + B - 1) / B : 0;
        for (std::size_t p = 0; p < s.parts; ++p)
        {
            std::fill (timeBuf.begin(), timeBuf.end(), 0.0f);
            const std::size_t first = B + p * B;
            const std::size_t cnt = std::min (B, n - first);
            std::memcpy (timeBuf.data(), h + first, cnt * sizeof (float));
            fft.forward (timeBuf.data(), &s.hRe[p * K], &s.hIm[p * K]);
        }
        s.active = true;
        computeTail (s); // tail for the block currently being filled, from history already in the FDL
    }

    void deactivate (int slot) noexcept { slots[slot].active = false; }

    /// in[n] -> out0[n] (slot 0) and out1[n] (slot 1). Inactive slots, or null outputs, are skipped
    /// (an inactive slot's output buffer is left untouched).
    void process (const float* in, float* out0, float* out1, std::size_t n) noexcept
    {
        float* outs[kSlots] = { out0, out1 };
        std::size_t done = 0;
        while (done < n)
        {
            const std::size_t c = std::min (n - done, B - pos);
            std::memcpy (&window[B + pos], in + done, c * sizeof (float));
            for (int si = 0; si < kSlots; ++si)
            {
                auto& s = slots[si];
                if (! s.active || outs[si] == nullptr)
                    continue;
                float* o = outs[si] + done;
                for (std::size_t i = 0; i < c; ++i)
                    o[i] = dot (&window[pos + i + 1], s.headRev.data(), B) + s.tailOut[pos + i];
            }
            pos += c;
            done += c;
            if (pos == B)
                blockBoundary();
        }
    }

    /// Dot product: 4 x F4 independent accumulators (16 floats / iteration, NEON / SSE via simd4.h), no
    /// fast-math needed. Deterministic summation order for a given n.
    static float dot (const float* a, const float* b, std::size_t n) noexcept
    {
        F4 s0 = F4::zero(), s1 = F4::zero(), s2 = F4::zero(), s3 = F4::zero();
        std::size_t i = 0;
        for (; i + 16 <= n; i += 16)
        {
            s0 = s0 + F4::load (a + i) * F4::load (b + i);
            s1 = s1 + F4::load (a + i + 4) * F4::load (b + i + 4);
            s2 = s2 + F4::load (a + i + 8) * F4::load (b + i + 8);
            s3 = s3 + F4::load (a + i + 12) * F4::load (b + i + 12);
        }
        for (; i + 4 <= n; i += 4)
            s0 = s0 + F4::load (a + i) * F4::load (b + i);
        const F4 s = (s0 + s1) + (s2 + s3);
        float r = (s[0] + s[2]) + (s[1] + s[3]);
        for (; i < n; ++i)
            r += a[i] * b[i];
        return r;
    }

private:
    struct Slot
    {
        std::vector<float> headRev, hRe, hIm, tailOut;
        std::size_t parts = 0;
        bool active = false;
    };

    void blockBoundary() noexcept
    {
        if (P > 0)
        {
            newest = (newest + 1) % P;
            fft.forward (window.data(), &fdlRe[newest * K], &fdlIm[newest * K]);
            for (auto& s : slots)
                if (s.active)
                    computeTail (s);
        }
        std::memcpy (window.data(), window.data() + B, B * sizeof (float));
        pos = 0;
    }

    // tailOut[i] = (x * h[B..])[jB + i] for the newest complete input block j; used during block j + 1.
    void computeTail (Slot& s) noexcept
    {
        if (s.parts == 0)
        {
            std::fill (s.tailOut.begin(), s.tailOut.end(), 0.0f);
            return;
        }
        std::fill (accRe.begin(), accRe.end(), 0.0f);
        std::fill (accIm.begin(), accIm.end(), 0.0f);
        for (std::size_t p = 0; p < s.parts; ++p)
        {
            const std::size_t xi = ((newest + P - p) % P) * K;
            const float* xr = &fdlRe[xi];
            const float* xim = &fdlIm[xi];
            const float* hr = &s.hRe[p * K];
            const float* hi = &s.hIm[p * K];
            float* ar = accRe.data();
            float* ai = accIm.data();
            for (std::size_t k = 0; k < K; ++k)
            {
                ar[k] += xr[k] * hr[k] - xim[k] * hi[k];
                ai[k] += xr[k] * hi[k] + xim[k] * hr[k];
            }
        }
        fft.inverse (accRe.data(), accIm.data(), timeBuf.data());
        std::memcpy (s.tailOut.data(), timeBuf.data() + B, B * sizeof (float));
    }

    RealFft fft;
    std::size_t B = 0, K = 0, P = 0, maxN = 0, pos = 0, newest = 0;
    std::vector<float> window, fdlRe, fdlIm, accRe, accIm, timeBuf;
    Slot slots[kSlots];
};

} // namespace sousa::dsp

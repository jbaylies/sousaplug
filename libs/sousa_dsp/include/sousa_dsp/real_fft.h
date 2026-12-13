// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Small framework-free real FFT (float), power-of-two sizes, for partitioned convolution.
//
//  * forward(): L real samples -> L/2 + 1 complex bins, split format (re[], im[]), unscaled.
//  * inverse(): L/2 + 1 complex bins -> L real samples, scaled by 1/L (so inverse(forward(x)) == x).
//  * Implementation: one complex radix-2 FFT of size L/2 on the even/odd-packed signal + the standard
//    real-split post/pre-twiddle. All tables and scratch are allocated in prepare(); forward()/inverse()
//    are allocation-free, lock-free and noexcept (real-time safe).
//
// Accuracy: ~1e-6 relative (float twiddles computed in double). Speed is adequate for block sizes 32-512;
// it is deliberately simple (no SIMD radix-4) because the partition multiply-accumulate dominates the
// convolver cost (see T-007 report §5).

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

namespace sousa::dsp
{

class RealFft
{
public:
    /// L = fftSize, power of two >= 4. Allocates (call off the audio thread).
    void prepare (std::size_t fftSize)
    {
        L = fftSize;
        H = L / 2;
        int bits = 0;
        while ((std::size_t (1) << bits) < H)
            ++bits;
        bitrev.assign (H, 0);
        for (std::size_t i = 0; i < H; ++i)
        {
            std::size_t r = 0;
            for (int b = 0; b < bits; ++b)
                r |= ((i >> b) & 1u) << (bits - 1 - b);
            bitrev[i] = std::uint32_t (r);
        }
        // complex twiddles for size-H FFT: w^k = exp(-2 pi i k / H), k < H/2
        twr.resize (H / 2 > 0 ? H / 2 : 1);
        twi.resize (twr.size());
        for (std::size_t k = 0; k < H / 2; ++k)
        {
            const double a = -2.0 * std::numbers::pi * double (k) / double (H);
            twr[k] = float (std::cos (a));
            twi[k] = float (std::sin (a));
        }
        // real-split twiddles exp(-2 pi i k / L), k <= H
        spr.resize (H + 1);
        spi.resize (H + 1);
        for (std::size_t k = 0; k <= H; ++k)
        {
            const double a = -2.0 * std::numbers::pi * double (k) / double (L);
            spr[k] = float (std::cos (a));
            spi[k] = float (std::sin (a));
        }
        zr.assign (H, 0.0f);
        zi.assign (H, 0.0f);
    }

    std::size_t size() const noexcept { return L; }
    std::size_t numBins() const noexcept { return H + 1; }

    /// x[L] -> (re, im)[L/2 + 1]
    void forward (const float* x, float* re, float* im) noexcept
    {
        for (std::size_t n = 0; n < H; ++n)
        {
            const std::size_t r = bitrev[n];
            zr[r] = x[2 * n];
            zi[r] = x[2 * n + 1];
        }
        butterflies();
        // X[k] = E + W^k O, E = (Z[k] + conj Z[H-k]) / 2, O = (Z[k] - conj Z[H-k]) / 2i
        for (std::size_t k = 0; k <= H / 2; ++k)
        {
            const std::size_t kk = (k == 0) ? 0 : H - k;
            const float ar = zr[k == H ? 0 : k], ai = zi[k == H ? 0 : k];
            const float br = zr[kk], bi = -zi[kk]; // conj Z[H-k]
            const float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi);
            // (a - b) / 2i = (ai - bi)/2 - i (ar - br)/2
            const float or_ = 0.5f * (ai - bi), oi = -0.5f * (ar - br);
            const float wr = spr[k], wi = spi[k];
            re[k] = er + (wr * or_ - wi * oi);
            im[k] = ei + (wr * oi + wi * or_);
            if (k != 0 && k != H - k)
            {
                // mirror bin H - k: E' = conj E, O' = conj O (real-sequence symmetry of E, O)
                const std::size_t m = H - k;
                const float wr2 = spr[m], wi2 = spi[m];
                re[m] = er + (wr2 * or_ + wi2 * oi);
                im[m] = -ei + (wi2 * or_ - wr2 * oi);
            }
        }
        // Nyquist: X[H] = E[0] - O[0]
        {
            const float er = zr[0], or_ = zi[0];
            re[0] = er + or_;
            im[0] = 0.0f;
            re[H] = er - or_;
            im[H] = 0.0f;
        }
    }

    /// (re, im)[L/2 + 1] -> x[L], scaled 1/L. The input arrays are not modified.
    void inverse (const float* re, const float* im, float* x) noexcept
    {
        // E = (X[k] + conj X[H-k]) / 2, O = (X[k] - conj X[H-k]) / 2 * W^-k, Z = E + i O
        for (std::size_t k = 0; k < H; ++k)
        {
            const std::size_t m = H - k;
            const float ar = re[k], ai = im[k], br = re[m], bi = -im[m];
            const float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi);
            const float dr = 0.5f * (ar - br), di = 0.5f * (ai - bi);
            const float wr = spr[k], wi = -spi[k]; // W^-k
            const float or_ = dr * wr - di * wi, oi = dr * wi + di * wr;
            // Z = E + i O, then conjugate for inverse-via-forward trick
            const std::size_t r = bitrev[k];
            zr[r] = er - oi;
            zi[r] = -(ei + or_);
        }
        butterflies();
        const float s = 1.0f / float (H); // conj trick: z = conj (FFT (conj Z)) / H
        for (std::size_t n = 0; n < H; ++n)
        {
            x[2 * n] = zr[n] * s;
            x[2 * n + 1] = -zi[n] * s;
        }
    }

private:
    void butterflies() noexcept
    {
        for (std::size_t len = 2, stride = H / 2; len <= H; len <<= 1, stride >>= 1)
        {
            const std::size_t half = len / 2;
            for (std::size_t i = 0; i < H; i += len)
                for (std::size_t j = 0; j < half; ++j)
                {
                    const float wr = twr[j * stride], wi = twi[j * stride];
                    float* ur = &zr[i + j];
                    float* ui = &zi[i + j];
                    float* vr = &zr[i + j + half];
                    float* vi = &zi[i + j + half];
                    const float tr = *vr * wr - *vi * wi, ti = *vr * wi + *vi * wr;
                    *vr = *ur - tr;
                    *vi = *ui - ti;
                    *ur += tr;
                    *ui += ti;
                }
        }
    }

    std::size_t L = 0, H = 0;
    std::vector<std::uint32_t> bitrev;
    std::vector<float> twr, twi, spr, spi, zr, zi;
};

} // namespace sousa::dsp

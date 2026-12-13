// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Linear-phase FIR half-band 2x oversampling (T-013), framework-free and allocation-free.
//
//  * HalfbandDesign: Kaiser-windowed sinc half-band of length N = 4J - 1. Every even offset from the centre is
//    exactly 0 and the centre tap is exactly 1/2, so a 2x interpolator / decimator costs J multiply-adds per
//    base-rate sample (taps are folded in symmetric pairs). Group delay = 2J - 1 samples at the 2x rate.
//  * HalfbandUpsampler: one base-rate sample in, two 2x-rate samples out (gain 2 applied, so passband gain = 1).
//  * HalfbandDecimator: two 2x-rate samples in, one base-rate sample out.
//
// The default design (J = 16, N = 63, 90 dB Kaiser) passes 0 .. 0.204 fs2x within +-0.0003 dB and stops
// 0.296 .. 0.5 fs2x by >= 90 dB, i.e. at 48 kHz: flat to ~19.6 kHz, aliases / images above 28.4 kHz removed.
// Up + down delay = 2J - 1 base-rate samples = 31 (0.65 ms at 48 kHz).
//
// All state lives in fixed std::arrays (mirrored circular buffers, contiguous reads); nothing allocates.

#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace sousa::dsp
{

struct HalfbandDesign
{
    static constexpr int kMaxHalfTaps = 32; ///< J max (N <= 127)

    int halfTaps = 0;                       ///< J: number of non-zero odd-offset coefficient pairs
    std::array<float, kMaxHalfTaps> h {};   ///< h[m] = coefficient at offsets +-(2m + 1) from the centre (centre = 1/2)

    int length() const noexcept { return 4 * halfTaps - 1; }
    /// Group delay at the 2x rate (the centre index).
    int delay2x() const noexcept { return 2 * halfTaps - 1; }

    static double besselI0 (double x) noexcept
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 64; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
            if (term < 1.0e-17 * sum)
                break;
        }
        return sum;
    }

    /// Kaiser half-band design. J in [2, kMaxHalfTaps], stopband attenuation in dB (> 21).
    static HalfbandDesign kaiser (int J = 16, double attenuationDb = 90.0) noexcept
    {
        HalfbandDesign d;
        J = J < 2 ? 2 : (J > kMaxHalfTaps ? kMaxHalfTaps : J);
        d.halfTaps = J;
        const double beta = attenuationDb > 50.0 ? 0.1102 * (attenuationDb - 8.7)
                                                 : 0.5842 * std::pow (attenuationDb - 21.0, 0.4) + 0.07886 * (attenuationDb - 21.0);
        const double centre = 2.0 * J - 1.0; // N = 4J - 1, indices 0 .. 4J - 2
        const double i0b = besselI0 (beta);
        for (int m = 0; m < J; ++m)
        {
            const double off = 2.0 * m + 1.0; // odd offset from the centre
            const double sinc = std::sin (0.5 * std::numbers::pi * off) / (std::numbers::pi * off); // 0.5 sinc(off / 2)
            const double r = off / centre;
            const double win = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0b;
            d.h[std::size_t (m)] = float (sinc * win);
        }
        return d;
    }

    /// Frequency response magnitude at f (cycles per 2x-rate sample, 0 .. 0.5) of the half-band itself
    /// (passband gain 1 at DC up to the design ripple). Used by the tests.
    double magnitude (double f) const noexcept
    {
        double acc = 0.5;
        for (int m = 0; m < halfTaps; ++m)
            acc += 2.0 * double (h[std::size_t (m)]) * std::cos (2.0 * std::numbers::pi * f * (2.0 * m + 1.0));
        return std::abs (acc);
    }
};

/// 1 sample at the base rate -> 2 samples at 2x (passband gain 1). Delay: design.delay2x() samples at 2x.
class HalfbandUpsampler
{
public:
    void setDesign (const HalfbandDesign& d) noexcept { design = d; reset(); }
    void reset() noexcept { buf.fill (0.0f); pos = 0; }

    /// out[0] is the earlier of the two 2x-rate samples.
    void process (float x, float* out) noexcept
    {
        // Mirrored circular buffer: buf[pos] and buf[pos + kSize] hold the same sample -> contiguous reads.
        pos = (pos + kSize - 1) & kMask;
        buf[pos] = buf[pos + kSize] = x;
        const float* z = buf.data() + pos; // z[i] = x[n - i]
        const int J = design.halfTaps;

        // Even 2x output: FIR branch over x[n - (c -+ (2m + 1)) / 2], c = 2J - 1 -> indices J - 1 - m and J + m.
        float acc = 0.0f;
        for (int m = 0; m < J; ++m)
            acc += design.h[std::size_t (m)] * (z[J - 1 - m] + z[J + m]);
        out[0] = 2.0f * acc;
        // Odd 2x output: the centre tap (1/2, gain 2) -> x[n - (J - 1)].
        out[1] = z[J - 1];
    }

private:
    static constexpr int kSize = 64, kMask = kSize - 1; // >= 2J base samples
    HalfbandDesign design = HalfbandDesign::kaiser();
    std::array<float, 2 * kSize> buf {};
    int pos = 0;
};

/// 2 samples at 2x -> 1 sample at the base rate (the output is aligned to the second input sample).
/// Delay: design.delay2x() samples at the 2x rate.
class HalfbandDecimator
{
public:
    void setDesign (const HalfbandDesign& d) noexcept { design = d; reset(); }
    void reset() noexcept { buf.fill (0.0f); pos = 0; }

    float process (float a, float b) noexcept
    {
        push (a);
        push (b);
        const float* z = buf.data() + pos; // z[i] = y[q - i], q = index of b
        const int J = design.halfTaps;
        const int c = 2 * J - 1;
        float acc = 0.5f * z[c];
        for (int m = 0; m < J; ++m)
            acc += design.h[std::size_t (m)] * (z[c - (2 * m + 1)] + z[c + (2 * m + 1)]);
        return acc;
    }

private:
    void push (float v) noexcept
    {
        pos = (pos + kSize - 1) & kMask;
        buf[pos] = buf[pos + kSize] = v;
    }

    static constexpr int kSize = 128, kMask = kSize - 1; // >= 4J samples at 2x
    HalfbandDesign design = HalfbandDesign::kaiser();
    std::array<float, 2 * kSize> buf {};
    int pos = 0;
};

} // namespace sousa::dsp

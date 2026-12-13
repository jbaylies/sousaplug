// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Asymmetric tanh "Color" waveshaper with 1st-order antiderivative anti-aliasing (ADAA), 0 latency.
//
// Shape (amount c in [0, 1]):
//     W(x) = [ tanh(d x + beta) - t ] / S,   t = tanh(beta) = 0.2 c       (asymmetry -> even harmonics)
//     d    = 1 + 5 c                                                        (drive, up to +15.6 dB)
//     S    = [ tanh(d + beta) - tanh(beta - d) ] / 2                         (unit mean peak at |x| = 1)
//     y    = x + c * HPF( ADAA[ W - id ](x) )
//
// Why ADAA on the *residual* H = W - id rather than on W itself:
//   * 1st-order ADAA of the identity is the 2-tap average (x[n] + x[n-1]) / 2: a half-sample delay and
//     -3 dB at fs/4. IGNITION voices reach 16 kHz, so that droop would be audible and would not
//     null against the dry path. Splitting off the identity keeps the linear path exact.
//   * All generated harmonics live in H, so H is where aliasing comes from; ADAA on H suppresses it
//     exactly as well as ADAA on W would.
//   * c = 0 is a bit-exact bypass.
//   * The asymmetric shape produces DC on any non-zero-mean-square signal; the residual path gets a
//     10 Hz one-pole DC blocker (the dry/linear path is untouched).
//
// Antiderivative (overflow-safe):  int W = [ lncosh(d x + beta) / d - t x ] / S,
//                                  lncosh(z) = |z| + log1p(exp(-2|z|)) - ln 2.
// Shape parameters (d, beta, S) only change at control-rate boundaries (updateShape), where the
// stored antiderivative of the previous input is recomputed so the difference quotient never mixes
// two different shapes (that would produce a spike on every automation step). The linear amount c is
// applied *outside* ADAA and may ramp per sample.

#pragma once

#include <cmath>

namespace sousa::dsp
{

class AsymTanhADAA
{
public:
    void prepare (double sampleRate) noexcept
    {
        dcR = 1.0 - 2.0 * 3.14159265358979323846 * 10.0 / sampleRate;
        reset();
    }

    void reset() noexcept
    {
        xPrev = 0.0;
        aPrev = antiderivative (0.0);
        hpX1 = hpY1 = 0.0;
    }

    /// Control-rate shape update for amount c in [0, 1]. Call at sub-block boundaries.
    void updateShape (double amount) noexcept
    {
        amount = amount < 0.0 ? 0.0 : (amount > 1.0 ? 1.0 : amount);
        if (amount == shapeAmount)
            return;
        shapeAmount = amount;
        d = 1.0 + 5.0 * amount;
        t = 0.2 * amount;
        beta = std::atanh (t);
        invS = 2.0 / (std::tanh (d + beta) - std::tanh (beta - d));
        invD = 1.0 / d;
        aPrev = antiderivative (xPrev); // keep the difference quotient consistent across the change
    }

    /// One sample. `mix` = c (may ramp per sample; 0 => exact identity, state still tracked).
    double process (double x, double mix) noexcept
    {
        double h;
        const double dx = x - xPrev;
        const double a = antiderivative (x);
        if (std::abs (dx) > kIllConditioned)
            h = (a - aPrev) / dx - 0.5 * (x + xPrev); // ADAA of W, minus exact ADAA of identity
        else
        {
            const double xm = 0.5 * (x + xPrev);
            h = shape (xm) - xm;
        }
        xPrev = x;
        aPrev = a;

        // DC blocker on the residual only.
        const double hp = h - hpX1 + dcR * hpY1;
        hpX1 = h;
        hpY1 = hp;
        return x + mix * hp;
    }

    /// Naive (non-ADAA) reference of the same transfer, for alias comparisons in tests.
    double processNaive (double x, double mix) noexcept
    {
        const double h = shape (x) - x;
        const double hp = h - hpX1 + dcR * hpY1;
        hpX1 = h;
        hpY1 = hp;
        return x + mix * hp;
    }

    double shape (double x) const noexcept { return (std::tanh (d * x + beta) - t) * invS; }

private:
    static double lncosh (double z) noexcept
    {
        const double az = std::abs (z);
        return az + std::log1p (std::exp (-2.0 * az)) - 0.69314718055994530942;
    }

    double antiderivative (double x) const noexcept { return (lncosh (d * x + beta) * invD - t * x) * invS; }

    static constexpr double kIllConditioned = 1.0e-5;

    double shapeAmount = -1.0;
    double d = 1.0, t = 0.0, beta = 0.0, invS = 1.0, invD = 1.0;
    double xPrev = 0.0, aPrev = 0.0;
    double dcR = 0.999, hpX1 = 0.0, hpY1 = 0.0;
};

} // namespace sousa::dsp

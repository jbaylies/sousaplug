// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX energy-flow model (T-015): predicts the impulse-response envelope of the tank from three numbers, and
// inverts it so that the Swell parameter is a crest TIME.
//
// Each swell stage hands its energy forward losslessly at the rate a = 2 ln(1000) / Ts (Ts = swell RT60); the core
// loses energy at c = 2 ln(1000) / T60. With unit energy injected into S0 at t = 0:
//     E_S0 = e^{-a t},   E_S1 = a t e^{-a t},   E_core' = a E_S1 - c E_core
//     E_core(t) = a^2 (e^{-c t} - e^{-a t} (1 + b t)) / b^2,   b = a - c       (a^2 t^2 e^{-a t} / 2 when b = 0)
// The output reads the core, so its power follows E_core, delayed by the swell transport time t0 (two swell passes).
// With Bloom = beta, the direct path adds (1 - beta) e^{-c t}:
//     E_out(t) = (1 - beta) e^{-c t} + beta E_core(t - t0)
// The crest of E_core solves a^2 t e^{-a t} = c E_core(t) (one sign change; bisection). B5 checks the prediction
// against the real engine.
//
// Allocation-free; the tables are built in the constructor (message thread, ~1 ms).

#pragma once

#include "bloom_topology.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace sousa::bloom
{

class BloomModel
{
public:
    static constexpr int kTsPoints = 48;   ///< swell RT60 grid, log 0.03 .. 20 s
    static constexpr int kT60Points = 33;  ///< decay grid, log 0.3 .. 20 s
    static constexpr double kTsMin = 0.03, kTsMax = 20.0, kT60Min = 0.3, kT60Max = 20.0;
    static constexpr int kCurvePoints = 48;
    static constexpr double kCurveSeconds = 1.2;
    static constexpr double kCurveFloorDb = -48.0;

    BloomModel() noexcept : t0 (2.0 * meanSwellSeconds())
    {
        for (int i = 0; i < kTsPoints; ++i)
            for (int j = 0; j < kT60Points; ++j)
                crestTable[std::size_t (i)][std::size_t (j)] = t0 + crestOfCore (rate (tsAt (i)), rate (t60At (j)));
    }

    static double rate (double rt60) noexcept { return 2.0 * kLn1000 / rt60; }
    static double tsAt (int i) noexcept { return kTsMin * std::pow (kTsMax / kTsMin, double (i) / (kTsPoints - 1)); }
    static double t60At (int j) noexcept { return kT60Min * std::pow (kT60Max / kT60Min, double (j) / (kT60Points - 1)); }

    double transportSeconds() const noexcept { return t0; }

    /// Core energy after unit injection into S0 (no transport delay).
    static double coreEnergy (double a, double c, double t) noexcept
    {
        if (t <= 0.0)
            return 0.0;
        const double b = a - c, x = b * t;
        if (std::abs (x) < 1.0e-4)
            return a * a * t * t * std::exp (-a * t) * 0.5 * (1.0 + x / 3.0);
        return a * a * (std::exp (-c * t) - std::exp (-a * t) * (1.0 + x)) / (b * b);
    }

    /// Time of the core-energy crest for rates a (swell) and c (core).
    static double crestOfCore (double a, double c) noexcept
    {
        auto slope = [a, c] (double t) { return a * a * t * std::exp (-a * t) - c * coreEnergy (a, c, t); };
        double lo = 1.0e-6, hi = 1.0e-3;
        while (slope (hi) > 0.0 && hi < 100.0)
            hi *= 2.0;
        for (int it = 0; it < 60; ++it)
        {
            const double mid = 0.5 * (lo + hi);
            (slope (mid) > 0.0 ? lo : hi) = mid;
        }
        return 0.5 * (lo + hi);
    }

    /// Swell-path crest time (transport included) for swell RT60 `ts` and decay `t60`, from the table.
    double crestSeconds (double ts, double t60) const noexcept
    {
        const double u = gridPos (ts, kTsMin, kTsMax, kTsPoints), v = gridPos (t60, kT60Min, kT60Max, kT60Points);
        const int i = std::min (int (u), kTsPoints - 2), j = std::min (int (v), kT60Points - 2);
        const double fu = u - i, fv = v - j;
        auto at = [this] (int a, int b) { return crestTable[std::size_t (a)][std::size_t (b)]; };
        return (1 - fu) * ((1 - fv) * at (i, j) + fv * at (i, j + 1)) + fu * ((1 - fv) * at (i + 1, j) + fv * at (i + 1, j + 1));
    }

    /// Swell RT60 whose swell-path crest lands at `crestTarget` seconds for decay `t60`. Clamped to [kTsMin, t60]:
    /// a swell slower than the tail would lengthen the tail beyond Decay, so long swells need long decays.
    double swellRtFor (double crestTarget, double t60) const noexcept
    {
        t60 = std::clamp (t60, kT60Min, kT60Max);
        const double tsMax = std::min (t60, kTsMax);
        double lo = kTsMin, hi = tsMax;
        if (crestSeconds (hi, t60) <= crestTarget)
            return hi;
        if (crestSeconds (lo, t60) >= crestTarget)
            return lo;
        for (int it = 0; it < 24; ++it) // log-domain bisection; crest(Ts) is increasing (B5)
        {
            const double mid = std::sqrt (lo * hi);
            (crestSeconds (mid, t60) < crestTarget ? lo : hi) = mid;
        }
        return std::sqrt (lo * hi);
    }

    struct Prediction
    {
        double crestSeconds = 0.0; ///< argmax of E_out
        double depthDb = 0.0;      ///< E_out at the crest over E_out 20 ms after the first sound, dB (power)
        std::array<float, kCurvePoints> curve {}; ///< E_out over 0 .. kCurveSeconds, dB re max mapped -48..0 -> 0..1
    };

    /// Full output-envelope prediction for Bloom `beta` (0..1).
    Prediction predict (double beta, double ts, double t60) const noexcept
    {
        Prediction p;
        const double a = rate (ts), c = rate (t60);
        auto eout = [=, this] (double t) { return (1.0 - beta) * std::exp (-c * t) + beta * coreEnergy (a, c, t - t0); };

        // crest: the swell-path crest competes with t = 0 (direct path); E_out is unimodal on [t0, inf)
        const double tSwell = t0 + crestOfCore (a, c);
        p.crestSeconds = (beta > 0.0 && eout (tSwell) > eout (0.0)) ? tSwell : 0.0;
        const double first = beta >= 1.0 ? t0 : 0.0;
        const double early = std::max (eout (first + 0.02), 1.0e-30);
        p.depthDb = 10.0 * std::log10 (std::max (eout (p.crestSeconds), 1.0e-30) / early);

        double peak = 1.0e-30;
        std::array<double, kCurvePoints> e {};
        for (int k = 0; k < kCurvePoints; ++k)
        {
            e[std::size_t (k)] = eout (kCurveSeconds * k / (kCurvePoints - 1));
            peak = std::max (peak, e[std::size_t (k)]);
        }
        peak = std::max (peak, eout (p.crestSeconds));
        for (int k = 0; k < kCurvePoints; ++k)
        {
            const double db = 10.0 * std::log10 (std::max (e[std::size_t (k)] / peak, 1.0e-12));
            p.curve[std::size_t (k)] = float (std::clamp ((db - kCurveFloorDb) / -kCurveFloorDb, 0.0, 1.0));
        }
        return p;
    }

private:
    static double gridPos (double v, double lo, double hi, int n) noexcept
    {
        v = std::clamp (v, lo, hi);
        return std::log (v / lo) / std::log (hi / lo) * (n - 1);
    }

    double t0;
    std::array<std::array<double, kT60Points>, kTsPoints> crestTable {};
};

} // namespace sousa::bloom

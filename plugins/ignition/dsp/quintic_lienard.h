// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION core: subcritical quintic Lienard resonator, ZDF trapezoidal discretisation.
// Header-only, C++20, no allocation, no locks, no I/O. Prototype for T-001 (see
// coordination/handoffs/T-001-ignition-dsp-report.md for derivations).
//
// Continuous model, in normalised time tau = w0 * t:
//     dx/dtau = y - f(x) + g * u,      dy/dtau = -x
//     f(x)    = a1 x - a3 x^3 + a5 x^5           (epsilon is folded into a1, a3, a5)
//
// Design (first-order averaging, exact to O(mu^2) in amplitude):
//     a5 = (8/5) mu,  a3 = (4/3) mu (r1^2 + r2^2),  a1 = mu (r1^2 r2^2 + kappa)
//     => averaged amplitude flow  ds/dtau = -(mu/2) s [ (s^2 - r1^2)(s^2 - r2^2) + kappa ]
//     kappa = 0      : repelling cycle at r1, attracting cycle at r2 (paper: r1=1, r2=2, mu=eps)
//     kappa > Delta  : (Delta = ((r2^2 - r1^2)/2)^2) both cycles annihilated (saddle-node "Quench")
//
// Input is scaled by w0 (it enters in tau-time), so the steady-tone ignition threshold
// is independent of pitch.

#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <limits>
#include <numbers>

namespace sousa::ignition
{

/// Damping polynomial f(x) = a1 x - a3 x^3 + a5 x^5 (epsilon folded in).
struct LienardCoeffs
{
    double a1 = 0.0;
    double a3 = 0.0;
    double a5 = 0.0;

    constexpr double f (double x) const noexcept
    {
        const double x2 = x * x;
        return x * (a1 + x2 * (a5 * x2 - a3));
    }

    constexpr double df (double x) const noexcept
    {
        const double x2 = x * x;
        return a1 + x2 * (5.0 * a5 * x2 - 3.0 * a3);
    }

    /// Global minimum of f'(x) over the reals (attained at x^2 = 3 a3 / (10 a5)).
    constexpr double minSlope() const noexcept
    {
        return a5 > 0.0 ? a1 - 9.0 * a3 * a3 / (20.0 * a5) : a1;
    }
};

/// Closed-form coefficient design. mu = epsilon * c is the per-radian nonlinear rate.
constexpr LienardCoeffs designCoefficients (double r1, double r2, double mu, double kappa = 0.0) noexcept
{
    const double s1 = r1 * r1;
    const double s2 = r2 * r2;
    return { mu * (s1 * s2 + kappa), mu * (4.0 / 3.0) * (s1 + s2), mu * 1.6 };
}

/// Averaged first-order amplitude velocity ds/dtau (continuous model, no input).
constexpr double averagedAmplitudeRate (const LienardCoeffs& c, double s) noexcept
{
    const double S = s * s;
    return -0.5 * s * (c.a1 - 0.75 * c.a3 * S + 0.625 * c.a5 * S * S);
}

/// Saddle-node quench point: kappa at which r1 and r2 merge (for given r1, r2).
constexpr double saddleNodeKappa (double r1, double r2) noexcept
{
    const double h = 0.5 * (r2 * r2 - r1 * r1);
    return h * h;
}

/// Minimum steady sine amplitude U (at exactly f0) that ignites the resonator from rest,
/// first-order averaging, r2 = 1 normalisation:
///   U_th = (mu / g) * max_{0<s<s_inner} s * [ (rho^2 - s^2)(1 - s^2) - kappa ]
/// Returns +inf if no ignition is possible (fully quenched).
inline double steadyToneIgnitionThreshold (double rho, double mu, double kappa, double g) noexcept
{
    const double p = rho * rho;
    const double disc = 9.0 * (1.0 + p) * (1.0 + p) - 20.0 * (p + kappa);
    if (disc < 0.0 || kappa >= saddleNodeKappa (rho, 1.0))
        return std::numeric_limits<double>::infinity();
    const double S = (3.0 * (1.0 + p) - std::sqrt (disc)) / 10.0;
    const double h = (S - p) * (S - 1.0) + kappa;
    return mu * std::sqrt (S) * h / g;
}

/// Voice design parameters (precision-independent).
struct LienardDesign
{
    double r1 = 0.5;            ///< ignition (repelling) radius
    double r2 = 1.0;            ///< singing (attracting) radius
    double mu = 0.05;           ///< nonlinear rate per radian (bloom speed)
    double kappa = 0.0;         ///< quench: extra linear damping in units of mu
    double inputGain = 1.0;     ///< g (input enters in tau-time)
    bool compensateWarp = true; ///< restore continuous per-radian rates near Nyquist
};

/// Single ZDF-trapezoidal quintic Lienard voice.
/// Per sample: one scalar monotone quintic solve, safeguarded Newton (bracketed, bisection fallback).
template <std::floating_point T>
class QuinticLienardCore
{
public:
    static constexpr int kMaxIterations = 16;
    using Design = LienardDesign;

    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        reset();
        update();
    }

    void reset() noexcept { x = y = uPrev = T (0); }

    void setState (T newX, T newY) noexcept { x = newX; y = newY; }

    void setFrequency (double hz) noexcept
    {
        f0 = std::clamp (hz, 1.0, 0.45 * fs);
        update();
    }

    void setDesign (const Design& d) noexcept
    {
        design = d;
        update();
    }

    T process (T u) noexcept
    {
        if (! std::isfinite (u))
            u = T (0);

        const T x0 = x;
        const T fx0 = fEval (x0);
        const T dfx0 = dfEval (x0);
        const T b = (T (1) - kk) * x0 + T (2) * k * y - k * fx0 + kg * (u + uPrev);
        uPrev = u;

        // Predictor: f linearised about x0. Denominator >= margin > 0 because f'(x0) >= minSlope.
        T xn = (b - k * (fx0 - dfx0 * x0)) / (A + k * dfx0);
        T r = residual (xn, b);

        // R'(x) >= margin  =>  root lies within |R(xn)|/margin of xn.
        T lo = xn - std::abs (r) / margin;
        T hi = xn + std::abs (r) / margin;

        int it = 0;
        bool bisected = false;
        while (std::abs (r) > tol * (std::abs (b) + A * std::abs (xn)) + std::numeric_limits<T>::min()
               && it < kMaxIterations)
        {
            if (r > T (0))
                hi = xn;
            else
                lo = xn;

            T xNext = xn - r / (A + k * dfEval (xn));
            if (! (xNext > lo && xNext < hi))
            {
                xNext = T (0.5) * (lo + hi);
                bisected = true;
            }
            xn = xNext;
            r = residual (xn, b);
            ++it;
        }

        const T x1 = xn;
        y -= k * (x0 + x1);
        x = x1;

        lastIterations = it;
        lastBisected = bisected;
        lastResidual = r;

        if (! (std::isfinite (x) && std::isfinite (y)))
            reset();
        else if (std::abs (x) < kTiny && std::abs (y) < kTiny)
            x = y = T (0);

        return x;
    }

    T getX() const noexcept { return x; }
    T getY() const noexcept { return y; }
    T radius() const noexcept { return std::sqrt (x * x + y * y); }
    int getLastIterations() const noexcept { return lastIterations; }
    bool getLastBisected() const noexcept { return lastBisected; }
    T getLastResidual() const noexcept { return lastResidual; }
    double getMargin() const noexcept { return double (margin); }
    bool wasMuClamped() const noexcept { return muClamped; }
    double getTheta() const noexcept { return theta; }
    double getWarpRateScale() const noexcept { return warpRateScale; }
    LienardCoeffs getEffectiveCoeffs() const noexcept { return eff; }

private:
    T fEval (T v) const noexcept
    {
        const T v2 = v * v;
        return v * (c1 + v2 * (c5 * v2 - c3));
    }

    T dfEval (T v) const noexcept
    {
        const T v2 = v * v;
        return c1 + v2 * (T (5) * c5 * v2 - T (3) * c3);
    }

    T residual (T v, T b) const noexcept { return A * v + k * fEval (v) - b; }

    void update() noexcept
    {
        theta = 2.0 * std::numbers::pi * f0 / fs;
        const double kd = std::tan (0.5 * theta);
        warpRateScale = design.compensateWarp ? theta / std::sin (theta) : 1.0;

        double mu = design.mu * warpRateScale;
        const double Ad = 1.0 + kd * kd;

        // Uniqueness guard: require R'(x) >= 0.1 * (1 + k^2) for every x.
        // minSlope is linear in mu, so the clamp is closed-form.
        const double unitMin = designCoefficients (design.r1, design.r2, 1.0, design.kappa).minSlope();
        muClamped = false;
        if (unitMin < 0.0)
        {
            const double muMax = 0.9 * Ad / (kd * -unitMin);
            if (mu > muMax)
            {
                mu = muMax;
                muClamped = true;
            }
        }

        eff = designCoefficients (design.r1, design.r2, mu, design.kappa);
        c1 = T (eff.a1);
        c3 = T (eff.a3);
        c5 = T (eff.a5);
        k = T (kd);
        kk = T (kd * kd);
        A = T (Ad);
        kg = T (kd * design.inputGain * warpRateScale);
        margin = T (Ad + kd * std::min (0.0, eff.minSlope()));
    }

    static constexpr T kTiny = T (1.0e-15);
    static constexpr T tol = T (32) * std::numeric_limits<T>::epsilon();

    double fs = 48000.0;
    double f0 = 440.0;
    double theta = 0.0;
    double warpRateScale = 1.0;
    bool muClamped = false;
    Design design {};
    LienardCoeffs eff {};

    T c1 {}, c3 {}, c5 {};
    T k {}, kk {}, A { T (1) }, kg {}, margin { T (1) };
    T x {}, y {}, uPrev {};

    int lastIterations = 0;
    bool lastBisected = false;
    T lastResidual {};
};

} // namespace sousa::ignition

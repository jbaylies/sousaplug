// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION core: subcritical quintic Lienard resonator, ZDF trapezoidal discretisation.
// Header-only, C++20, no allocation, no locks, no I/O. Derivations:
//   coordination/handoffs/T-001-ignition-dsp-report.md  (model, design, uniqueness)
//   coordination/handoffs/T-002-ignition-simd-report.md (solver robustness, grid locking)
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
//
// Layout: the per-sample implicit solve lives in free functions (ImplicitCoeffs, computeImplicitCoeffs,
// solveImplicit) so the scalar reference voice below and the SIMD bank (ignition_voice_bank.h) share
// one implementation of the robust path.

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

// =============================================================================================
// Implicit trapezoidal step
//
//   R(x1) = A x1 + k f(x1) - b = 0,   b = (1 - k^2) x0 + 2 k y0 - k f(x0) + k g (u0 + u1)
//   y1    = y0 - k (x0 + x1)
//
// R' >= margin > 0 everywhere (uniqueness clamp), so the root is unique and R is increasing.
// =============================================================================================

/// Per-voice coefficients of the implicit step (computed at control rate).
template <std::floating_point T>
struct ImplicitCoeffs
{
    T c1 {}, c3 {}, c5 {};        ///< effective f coefficients (mu * warp folded in)
    T k {}, kk {}, A { T (1) };   ///< k = tan(theta / 2), A = 1 + k^2
    T kg {};                      ///< k * g * warp
    T margin { T (1) };           ///< min over x of R'(x)  (> 0)
    T invMargin { T (1) };
    T invPhiMin { T (1) };        ///< far-field bound terms, see rootMagnitudeBound()
    T farXa { std::numeric_limits<T>::infinity() };
    T farQuinticScale { std::numeric_limits<T>::infinity() };

    T f (T v) const noexcept
    {
        const T v2 = v * v;
        return v * (c1 + v2 * (c5 * v2 - c3));
    }

    T df (T v) const noexcept
    {
        const T v2 = v * v;
        return c1 + v2 * (T (5) * c5 * v2 - T (3) * c3);
    }

    /// |root| <= min( |b| / phi_min,  max( sqrt(2 a3/a5), (2|b| / (k a5))^(1/5) ) )   (T-002 report §1.2)
    /// where phi(x) = (R(x) + b) / x = A + k (a1 - a3 x^2 + a5 x^4) >= phi_min > 0, and for
    /// x^2 >= 2 a3/a5, phi >= k a5 x^4 / 2. Inflated by 1e-3 so rounding can never exclude the root.
    T rootMagnitudeBound (T absB) const noexcept
    {
        const T linear = absB * invPhiMin;
        const T quintic = std::max (farXa, T (std::pow (double (absB * farQuinticScale), 0.2)));
        return std::min (linear, quintic) * T (1.001) + std::numeric_limits<T>::min();
    }

    template <std::floating_point U>
    ImplicitCoeffs<U> as() const noexcept
    {
        return { U (c1), U (c3), U (c5), U (k), U (kk), U (A), U (kg), U (margin), U (invMargin), U (invPhiMin),
                 U (farXa), U (farQuinticScale) };
    }
};

/// Diagnostics of computeImplicitCoeffs (for tests and the GUI read-outs).
struct ImplicitDesignInfo
{
    double theta = 0.0;          ///< w0 T
    double warpRateScale = 1.0;  ///< theta / sin(theta) when warp-compensated
    bool muClamped = false;      ///< uniqueness clamp engaged
    LienardCoeffs eff {};        ///< effective f coefficients
};

/// Design -> implicit-step coefficients at pitch f0 (Hz, must already be clamped to (0, 0.5 fs)).
inline ImplicitDesignInfo computeImplicitCoeffs (const LienardDesign& design, double f0, double fs,
                                                 ImplicitCoeffs<double>& out) noexcept
{
    ImplicitDesignInfo info;
    info.theta = 2.0 * std::numbers::pi * f0 / fs;
    const double kd = std::tan (0.5 * info.theta);
    info.warpRateScale = design.compensateWarp ? info.theta / std::sin (info.theta) : 1.0;

    double mu = design.mu * info.warpRateScale;
    const double Ad = 1.0 + kd * kd;

    // Uniqueness guard: require R'(x) >= 0.1 * (1 + k^2) for every x.
    // minSlope is linear in mu, so the clamp is closed-form.
    const double unitMin = designCoefficients (design.r1, design.r2, 1.0, design.kappa).minSlope();
    if (unitMin < 0.0 && kd > 0.0)
    {
        const double muMax = 0.9 * Ad / (kd * -unitMin);
        if (mu > muMax)
        {
            mu = muMax;
            info.muClamped = true;
        }
    }

    const auto e = designCoefficients (design.r1, design.r2, mu, design.kappa);
    info.eff = e;
    out.c1 = e.a1;
    out.c3 = e.a3;
    out.c5 = e.a5;
    out.k = kd;
    out.kk = kd * kd;
    out.A = Ad;
    out.kg = kd * design.inputGain * info.warpRateScale;
    out.margin = Ad + kd * std::min (0.0, e.minSlope());
    out.invMargin = 1.0 / out.margin;
    if (e.a5 > 0.0 && kd > 0.0)
    {
        out.invPhiMin = 1.0 / (Ad + kd * std::min (0.0, e.a1 - e.a3 * e.a3 / (4.0 * e.a5)));
        out.farXa = std::sqrt (2.0 * e.a3 / e.a5);
        out.farQuinticScale = 2.0 / (kd * e.a5);
    }
    else
    {
        out.invPhiMin = 1.0 / Ad;
        out.farXa = out.farQuinticScale = std::numeric_limits<double>::infinity();
    }
    return info;
}

template <std::floating_point T>
struct SolveStats
{
    int iterations = 0;     ///< Newton/bisection corrections after the starting point
    bool bisected = false;  ///< at least one bisection fallback
    bool converged = true;
    T residual {};
};

/// Solver tuning shared by the scalar and SIMD paths.
template <std::floating_point T>
struct SolverLimits
{
    static constexpr int kMaxIterations = 16;
    static constexpr int kFarFieldAfter = 2;            ///< late far-field bound / slow-progress rule
    static constexpr T kFarFieldWidth = T (0.25);       ///< predictor bracket wider than this => far field
    static constexpr T tol = T (32) * std::numeric_limits<T>::epsilon();
};

/// Residual convergence test, relative to the magnitudes actually summed in R (A x, k f(x), b): the
/// rounding floor of R grows with k |f(x)|, which dominates for large states (T4 stress).
template <std::floating_point T>
inline bool residualConverged (const ImplicitCoeffs<T>& c, T x, T fx, T r, T b) noexcept
{
    return std::abs (r) <= SolverLimits<T>::tol * (c.A * std::abs (x) + c.k * std::abs (fx) + std::abs (b));
}

/// Robust scalar solve of R(x) = A x + k f(x) - b = 0 starting from any finite xStart.
/// Safeguarded Newton with three brackets (see comments). Never diverges; cannot produce NaN for finite
/// inputs. Typical audio-rate cost: 1-3 corrections (T3); stress worst case <= 7 (T4).
template <std::floating_point T>
inline T solveImplicit (const ImplicitCoeffs<T>& c, T b, T xStart, SolveStats<T>& st) noexcept
{
    using L = SolverLimits<T>;
    T xn = xStart;
    T fxn = c.f (xn);
    T r = c.A * xn + c.k * fxn - b;

    // Bracket 1 (a priori): R' >= margin  =>  root within |R(xn)|/margin of xn. That bound is *tight*
    // where f' is minimal (x^2 = 3 a3 / (10 a5), an inflection of f, so R'' = 0 too): there the exact
    // Newton step lands on the bracket edge. T-001 used an open bracket built from the exact bound, so
    // rounding rejected perfect Newton steps and the solver degraded to 16 bisections (T-002 diagnosis
    // of the T3 low-f0 rows). Widen 2x; edges are inclusive.
    const T w = T (2) * std::abs (r) * c.invMargin + std::numeric_limits<T>::min();
    T lo = xn - w;
    T hi = xn + w;
    // "Tried" = the edge is an evaluated iterate (or we already stepped onto it once).
    bool loTried = false, hiTried = false;

    // Bracket 2 (free): R(0) = -b and R is increasing, so the root has the sign of b.
    if (b > T (0) && lo < T (0))
        lo = T (0);
    else if (b < T (0) && hi > T (0))
        hi = T (0);

    // Bracket 3 (far field, rare): the predictor is poor only for huge states / kicks, typically Nyquist
    // chatter (x1 ~ -x0, k f'(x0) >> 1). There Newton from near 0 overshoots ~100x and then contracts by
    // only 4/5 per step on the x^5 branch. Clamp with the closed-form magnitude bound B (one pow, only
    // on this path) and restart from +-B: R is convex beyond sqrt(0.3 a3/a5) < B, so Newton descends
    // monotonically from the outside (Fourier condition).
    bool farApplied = false;
    auto applyFarField = [&] (bool restart) noexcept {
        farApplied = true;
        const T bound = c.rootMagnitudeBound (std::abs (b));
        if (b >= T (0) && bound < hi)
        {
            hi = bound;
            hiTried = false;
        }
        else if (b < T (0) && -bound > lo)
        {
            lo = -bound;
            loTried = false;
        }
        if (restart)
            xn = (b >= T (0)) ? hi : lo;
    };
    const bool farField = w > L::kFarFieldWidth * (T (1) + std::abs (xn));
    if (farField)
        applyFarField (true);
    if (farField || ! (xn >= lo && xn <= hi))
    {
        xn = std::clamp (xn, lo, hi);
        fxn = c.f (xn);
        r = c.A * xn + c.k * fxn - b;
    }

    int it = 0;
    bool bisected = false;
    bool converged = false;
    T prevStep = std::numeric_limits<T>::infinity();
    for (;;)
    {
        if (residualConverged (c, xn, fxn, r, b))
        {
            converged = true;
            break;
        }
        if (it >= L::kMaxIterations)
            break;

        if (r > T (0))
        {
            if (xn <= hi)
            {
                hi = xn;
                hiTried = true;
            }
        }
        else if (xn >= lo)
        {
            lo = xn;
            loTried = true;
        }

        // Sign-change bracket already at rounding width: the root is pinned.
        if (hi - lo <= L::tol * std::max (std::abs (lo), std::abs (hi)))
        {
            converged = true;
            break;
        }

        // Late far-field detection (normally unreachable once the entry test fired).
        if (it == L::kFarFieldAfter && ! farApplied)
            applyFarField (false);

        const T step = r / (c.A + c.k * c.df (xn));
        T xNext = xn - step;
        if (xNext < lo || xNext > hi)
        {
            // Newton left the bracket. If it left through an edge we have never evaluated, step onto that
            // edge (one evaluation; e.g. the free edge x = 0 when the root sits at ~1e-14 on a locked
            // fs/4 orbit, where Newton overshoots it by a hair every time). Otherwise bisect.
            if (xNext < lo && ! loTried)
            {
                xNext = lo;
                loTried = true;
            }
            else if (xNext > hi && ! hiTried)
            {
                xNext = hi;
                hiTried = true;
            }
            else
            {
                xNext = T (0.5) * (lo + hi);
                bisected = true;
            }
        }
        else if (it > L::kFarFieldAfter && std::abs (step) > T (0.5) * std::abs (prevStep))
        {
            // rtsafe-style slow-progress rule (late only, so pre-quadratic steps at large k are fine).
            xNext = T (0.5) * (lo + hi);
            bisected = true;
        }

        const T taken = xNext - xn;
        const bool tinyStep = std::abs (taken) <= L::tol * std::abs (xNext);
        prevStep = taken;
        xn = xNext;
        fxn = c.f (xn);
        r = c.A * xn + c.k * fxn - b;
        ++it;
        // Newton: quadratic convergence, so a rounding-level correction means the next one is ~0.
        if (tinyStep)
        {
            converged = true;
            break;
        }
    }

    st.iterations = it;
    st.bisected = bisected;
    st.converged = converged;
    st.residual = r;
    return xn;
}

/// b of the implicit step.
template <std::floating_point T>
inline T implicitRhs (const ImplicitCoeffs<T>& c, T x0, T y0, T fx0, T uSum) noexcept
{
    return (T (1) - c.kk) * x0 + T (2) * c.k * y0 - c.k * fx0 + c.kg * uSum;
}

/// Predictor: f linearised about x0. Denominator >= margin > 0 because f'(x0) >= minSlope.
template <std::floating_point T>
inline T implicitPredictor (const ImplicitCoeffs<T>& c, T x0, T fx0, T dfx0, T b) noexcept
{
    return (b - c.k * (fx0 - dfx0 * x0)) / (c.A + c.k * dfx0);
}

// =============================================================================================
// Scalar reference voice (also the unit-test oracle for the SIMD bank)
// =============================================================================================

/// Single ZDF-trapezoidal quintic Lienard voice.
template <std::floating_point T>
class QuinticLienardCore
{
public:
    static constexpr int kMaxIterations = SolverLimits<T>::kMaxIterations;
    using Design = LienardDesign;

    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        reset();
        update();
    }

    void reset() noexcept { x = y = uPrev = T (0); }

    void setState (T newX, T newY) noexcept
    {
        x = newX;
        y = newY;
    }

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
        const T fx0 = c.f (x0);
        const T b = implicitRhs (c, x0, y, fx0, u + uPrev);
        uPrev = u;

        SolveStats<T> st;
        const T x1 = solveImplicit (c, b, implicitPredictor (c, x0, fx0, c.df (x0), b), st);
        y -= c.k * (x0 + x1);
        x = x1;

        lastStats = st;

        if (! (std::isfinite (x) && std::isfinite (y)))
            reset();
        else if (std::abs (x) < kTiny && std::abs (y) < kTiny)
            x = y = T (0);

        return x;
    }

    T getX() const noexcept { return x; }
    T getY() const noexcept { return y; }
    T radius() const noexcept { return std::sqrt (x * x + y * y); }
    int getLastIterations() const noexcept { return lastStats.iterations; }
    bool getLastBisected() const noexcept { return lastStats.bisected; }
    bool getLastConverged() const noexcept { return lastStats.converged; }
    T getLastResidual() const noexcept { return lastStats.residual; }
    double getMargin() const noexcept { return double (c.margin); }
    bool wasMuClamped() const noexcept { return info.muClamped; }
    double getTheta() const noexcept { return info.theta; }
    double getWarpRateScale() const noexcept { return info.warpRateScale; }
    LienardCoeffs getEffectiveCoeffs() const noexcept { return info.eff; }
    const ImplicitCoeffs<T>& getCoeffs() const noexcept { return c; }

private:
    void update() noexcept
    {
        ImplicitCoeffs<double> cd;
        info = computeImplicitCoeffs (design, f0, fs, cd);
        c = cd.template as<T>();
    }

    static constexpr T kTiny = T (1.0e-15);

    double fs = 48000.0;
    double f0 = 440.0;
    Design design {};
    ImplicitDesignInfo info {};
    ImplicitCoeffs<T> c {};
    T x {}, y {}, uPrev {};
    SolveStats<T> lastStats {};
};

} // namespace sousa::ignition

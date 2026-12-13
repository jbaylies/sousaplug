// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VELVET TORUS: the T^3 twist-and-jitter modulator (T-019, Family 144 building blocks).
//
// Family 144 ("A smooth three-torus diffeomorphism with simple Lebesgue spectrum") proves that a C^infinity
// volume-preserving T: T^3 -> T^3 exists whose Koopman operator has simple Lebesgue spectrum on all of L^2_0 (and zero
// Lyapunov exponents). That T is the limit of infinitely many explicit passages between integrable twists
// S(theta, u, a) = (theta + phi(u), u, a); it is an existence theorem, not an algorithm, and cannot be run. What runs
// here is a finite map built from the same pieces -- a twist in theta driven by u, a twist in u driven by theta, and
// the spare "jitter" coordinate a varying the speed:
//
//     theta' = theta + w1 + (K / 2 pi) sin(2 pi u) + eps sin(2 pi a)      (mod 1)
//     u'     = u     + w2 + (K / 2 pi) sin(2 pi theta')                    (mod 1)
//     a'     = a     + alpha                                               (mod 1), alpha = golden-ratio fraction
//
// Each line is a shear (one coordinate moves by a function of the others), so the map is volume preserving and
// invertible. It is iterated in 32-bit fixed point (the circle is Z / 2^32), with an integer sine table built at
// compile time: every shear is then an exact bijection of the 2^96-point lattice -- volume preservation holds exactly,
// not to rounding -- and the trajectory is bit-identical on every compiler and CPU (no libm in the loop).
//
// What we claim, and the harness measures (W2): bounded by construction; mean-zero observables f(T^n x) with a flat,
// spike-free spectrum (no LFO line) at the chosen K. Measured tradeoff (velvet_explore A): K <= 0.5 has Lyapunov
// exponent 0 but a quasi-periodic, LFO-like line spectrum (peak / median > 10^6); the spectrum only turns flat once the
// map is chaotic (K = 2: flatness 0.97, lambda 0.50 nats / step). So the zero-exponent property of the Family 144 limit
// is NOT inherited by any finite map we can run, and we do not claim it. Chaos on a compact torus cannot "explode";
// fixed point makes it reproducible. Smoothness in time comes from the cubic B-spline the engine runs through the
// iterates (C^2), not from the map.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>

namespace sousa::velvet
{

namespace torus_detail
{
    /// constexpr sin(2 pi x) for x in [0, 1): range-reduced Taylor series (exact IEEE ops, no libm: identical tables
    /// on every compiler).
    constexpr double sin2pi (double x) noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        // reduce to [-0.25, 0.25] turns: sin(2 pi x) with symmetry
        double t = x - double (static_cast<long long> (x)); // [0, 1)
        if (t > 0.5)
            t -= 1.0;                    // (-0.5, 0.5]
        if (t > 0.25)
            t = 0.5 - t;                 // sin(pi - y) = sin y
        else if (t < -0.25)
            t = -0.5 - t;
        const double y = 2.0 * pi * t;   // |y| <= pi / 2
        const double y2 = y * y;
        double term = y, sum = y;
        for (int k = 1; k < 14; ++k)
        {
            term *= -y2 / double ((2 * k) * (2 * k + 1));
            sum += term;
        }
        return sum;
    }

    inline constexpr int kTableBits = 10;
    inline constexpr int kTableSize = 1 << kTableBits;

    /// sin(2 pi k / 1024) * 2^30, k = 0..1024 (one guard entry for interpolation).
    constexpr std::array<std::int32_t, kTableSize + 1> makeSineTable() noexcept
    {
        std::array<std::int32_t, kTableSize + 1> t {};
        for (int k = 0; k <= kTableSize; ++k)
        {
            const double v = sin2pi (double (k) / double (kTableSize)) * 1073741824.0;
            t[std::size_t (k)] = static_cast<std::int32_t> (v >= 0.0 ? v + 0.5 : v - 0.5);
        }
        return t;
    }

    inline constexpr auto kSine = makeSineTable();
} // namespace torus_detail

/// sin(2 pi x / 2^32) * 2^30, linear interpolation in a 1024-entry table (max error 2e-5 of full scale). Pure integer.
constexpr std::int32_t sineQ30 (std::uint32_t x) noexcept
{
    const std::uint32_t i = x >> (32 - torus_detail::kTableBits);
    const std::int64_t frac = std::int64_t ((x >> (32 - torus_detail::kTableBits - 16)) & 0xFFFFu); // 16 bits
    const std::int64_t a = torus_detail::kSine[i], b = torus_detail::kSine[i + 1];
    return std::int32_t (a + (((b - a) * frac) >> 16));
}

struct TorusPoint
{
    std::uint32_t theta = 0, u = 0, a = 0;

    static double toUnit (std::uint32_t q) noexcept { return double (q) * (1.0 / 4294967296.0); }
    static std::uint32_t fromUnit (double x) noexcept
    {
        x -= std::floor (x);
        return std::uint32_t (std::uint64_t (x * 4294967296.0) & 0xFFFFFFFFu);
    }
};

/// Fixed-point twist-and-jitter map on Z_{2^32}^3 (see header comment).
struct TorusMap
{
    // Shipped constants (chosen by measurement, T-019 report section 2; W2 re-measures them).
    static constexpr double kK = 2.0;        ///< twist strength: flatness 0.97, lambda 0.50 nats / step (report s.2)
    static constexpr double kEps = 0.11;     ///< jitter amplitude (turns)
    static constexpr double kW1 = 0.1309;    ///< twist offsets (turns)
    static constexpr double kW2 = 0.3881;
    static constexpr double kAlpha = 0.6180339887498949; ///< jitter rotation: golden-ratio fraction

    std::int64_t kq;           ///< (K / 2 pi) * 4 * 2^16: delta = (kq * sineQ30) >> 16 turns * 2^32
    std::int64_t eq;           ///< eps * 4 * 2^16
    std::uint32_t w1, w2, alpha;

    constexpr explicit TorusMap (double K = kK, double eps = kEps) noexcept
        : kq (std::int64_t (K / (2.0 * 3.14159265358979323846) * 4.0 * 65536.0 + 0.5)),
          eq (std::int64_t (eps * 4.0 * 65536.0 + 0.5)),
          w1 (std::uint32_t (kW1 * 4294967296.0)),
          w2 (std::uint32_t (kW2 * 4294967296.0)),
          alpha (std::uint32_t (kAlpha * 4294967296.0))
    {
    }

    /// One step. Shears in fixed point: exact bijection of the lattice. sineQ30 * kq < 2^30 * 2^17: fits int64.
    constexpr void step (TorusPoint& p) const noexcept
    {
        const std::int64_t dTheta = (kq * std::int64_t (sineQ30 (p.u)) + eq * std::int64_t (sineQ30 (p.a))) >> 16;
        p.theta = p.theta + w1 + std::uint32_t (dTheta);   // modular (two's complement wrap is well defined)
        const std::int64_t dU = (kq * std::int64_t (sineQ30 (p.theta))) >> 16;
        p.u = p.u + w2 + std::uint32_t (dU);
        p.a = p.a + alpha;
    }

    /// Exact inverse of step() (W2 proves bijectivity with it).
    constexpr void inverse (TorusPoint& p) const noexcept
    {
        p.a = p.a - alpha;
        const std::int64_t dU = (kq * std::int64_t (sineQ30 (p.theta))) >> 16;
        p.u = p.u - w2 - std::uint32_t (dU);
        const std::int64_t dTheta = (kq * std::int64_t (sineQ30 (p.u)) + eq * std::int64_t (sineQ30 (p.a))) >> 16;
        p.theta = p.theta - w1 - std::uint32_t (dTheta);
    }
};

/// Number of trajectories (one per butterfly pair index) and of observables (one per hypercube stage).
inline constexpr int kTrajectories = 16;
inline constexpr int kObservables = 5;

/// Mean-zero observables f_s(theta, u, a) = sin(2 pi (p theta + q u + r a) + phase_s), all with (p, q) != (0, 0):
/// none is a function of the jitter rotation alone (that would be a pure periodic line at alpha).
struct Observable
{
    std::int32_t p, q, r;
    std::uint32_t phase;
};

inline constexpr std::array<Observable, kObservables> kObservablesTable { {
    { 1, 0, 0, 0x00000000u },
    { 0, 1, 0, 0x33333333u },
    { 1, 1, 0, 0x66666666u },
    { 1, -1, 1, 0x99999999u },
    { 2, 1, 0, 0xCCCCCCCCu },
} };

/// f_s(p) in [-1, 1].
inline float observe (const TorusPoint& p, int s) noexcept
{
    const auto& o = kObservablesTable[std::size_t (s)];
    const std::uint32_t arg = std::uint32_t (o.p) * p.theta + std::uint32_t (o.q) * p.u + std::uint32_t (o.r) * p.a + o.phase;
    return float (sineQ30 (arg)) * (1.0f / 1073741824.0f);
}

/// Deterministic, staggered start points for the 16 trajectories (an R3 low-discrepancy sequence).
inline TorusPoint startPoint (int m) noexcept
{
    // Plastic-number Kronecker sequence (well spread in T^3).
    const double g = 1.32471795724474602596;
    const double x = 0.5 + double (m + 1) / g;
    const double y = 0.5 + double (m + 1) / (g * g);
    const double z = 0.5 + double (m + 1) / (g * g * g);
    return { TorusPoint::fromUnit (x), TorusPoint::fromUnit (y), TorusPoint::fromUnit (z) };
}

/// Double-precision mirror of TorusMap with its tangent map, for the Lyapunov exponent (W2 and the report only).
struct TorusMapReal
{
    double K = TorusMap::kK, eps = TorusMap::kEps;

    void step (double& th, double& u, double& a, double* v = nullptr) const noexcept
    {
        constexpr double tp = 2.0 * 3.14159265358979323846;
        const double dthdu = K * std::cos (tp * u), dthda = eps * tp * std::cos (tp * a);
        th += TorusMap::kW1 + K / tp * std::sin (tp * u) + eps * std::sin (tp * a);
        th -= std::floor (th);
        const double dudth = K * std::cos (tp * th);
        u += TorusMap::kW2 + K / tp * std::sin (tp * th);
        u -= std::floor (u);
        a += TorusMap::kAlpha;
        a -= std::floor (a);
        if (v != nullptr)
        {
            const double t1 = v[0] + dthdu * v[1] + dthda * v[2];
            const double u1 = v[1] + dudth * t1;
            v[0] = t1;
            v[1] = u1;
        }
    }

    /// Largest Lyapunov exponent (nats per step) from `steps` iterations after `burn`.
    double lyapunov (double th, double u, double a, int steps, int burn = 1000) const noexcept
    {
        double v[3] = { 1.0, 0.3, 0.1 };
        for (int i = 0; i < burn; ++i)
            step (th, u, a);
        double acc = 0.0;
        for (int i = 0; i < steps; ++i)
        {
            step (th, u, a, v);
            const double n = std::sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            acc += std::log (n);
            v[0] /= n;
            v[1] /= n;
            v[2] /= n;
        }
        return acc / double (steps);
    }
};

} // namespace sousa::velvet

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VORTEX SHEET: the live 10 x 10 planar XY rotor sheet (T-021, Family 216).
//
// Model. The square-lattice XY model of the Family 216 preprints, with FREE boundary (no exterior edges):
//     H(theta) = -J sum_{x ~ y} cos(theta_x - theta_y),   law  exp(-H / T) prod d theta_x,   b = J / T.
// Dynamics: underdamped Langevin (unit moment of inertia, friction gamma), whose stationary law is exactly the XY Gibbs
// measure at temperature T for the angles (and Maxwell for the velocities):
//     d theta_x = w_x dt
//     d w_x     = [ J sum_{y ~ x} sin(theta_y - theta_x) + tau_x - gamma w_x ] dt + sqrt(2 gamma T) dW_x
// tau_x is the Spin drive: a torque on the top row (y = 0) only. It must be carried through the bonds, so it measures
// the sheet's phase stiffness: a stiff (cold) sheet turns as one body, a soft (hot, vortex-rich) sheet slips.
//
// (The findings doc writes the overdamped form with noise sqrt(2K / b); that SDE samples exp(b^2 sum cos), i.e. the
// wrong temperature. Its correct form is d theta = K b sum sin dt + sqrt(2K) dW. vortex_validation X2 shows both.)
//
// Integration: semi-implicit (symplectic) Euler, one step per lattice tick, entirely in fixed point:
//   * an angle is a uint32 with 2^32 == 2 pi, so the circle wraps for free and a wrapped difference
//     wrap(theta_y - theta_x) in (-pi, pi] is just int32(theta_y - theta_x);
//   * velocities are int32 angle increments per tick; forces use an integer sine table built at compile time;
//   * the thermal noise is PCG32 + an Irwin-Hall(4) sum (unit variance, bounded): integer only.
// So the sheet's trajectory is bit-identical on every compiler / CPU for a given coefficient sequence (no libm and no
// float in the loop). The coefficients are integers derived from the parameters once per tick.
//
// Topology. The winding number of plaquette p (corners a b c d counter-clockwise) is
//     q_p = [int32(b - a) + int32(c - b) + int32(d - c) + int32(a - d)] / 2^32      in {-1, 0, +1}
// exactly, in integer arithmetic (the sum of four wrapped differences is a multiple of 2 pi with no rounding at all).

#pragma once

#include <array>
#include <cmath>
#include <cstdint>

/// Inside a function body: forbid fused multiply-add contraction of the double arithmetic that derives the integer
/// lattice coefficients (clang contracts a * b + c across a statement by default on arm64; MSVC /fp:precise and GCC in
/// ISO mode do not). With it, every compiler rounds the same IEEE operations and gets the same integers.
#if defined(__clang__)
 #define SOUSA_VORTEX_NO_FP_CONTRACT _Pragma ("clang fp contract(off)")
#else
 #define SOUSA_VORTEX_NO_FP_CONTRACT
#endif

namespace sousa::vortex
{

inline constexpr int kSide = 10;
inline constexpr int kSites = kSide * kSide;
inline constexpr int kPlaqSide = kSide - 1;
inline constexpr int kPlaquettes = kPlaqSide * kPlaqSide;
inline constexpr int kBonds = 2 * kSide * (kSide - 1);

inline constexpr double kTwoPi = 6.283185307179586476925;
inline constexpr double kUnitsPerRad = 4294967296.0 / kTwoPi; ///< angle units (2^32 per turn) per radian

/// Thermodynamic critical temperature of the square-lattice cosine XY model in J units (b_c = 1.1199: Hasenbusch 2005,
/// Komura & Okabe 2012). Family 216 proves the singularity's form at b_c; the numerical value is from Monte Carlo.
inline constexpr double kCriticalT = 0.8929;

inline constexpr int site (int x, int y) noexcept { return y * kSide + x; }

namespace lattice_detail
{
    /// constexpr sin(2 pi x): range-reduced Taylor series (exact IEEE ops at compile time, identical on every compiler).
    constexpr double sin2pi (double x) noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        double t = x - double (static_cast<long long> (x));
        if (t > 0.5)
            t -= 1.0;
        if (t > 0.25)
            t = 0.5 - t;
        else if (t < -0.25)
            t = -0.5 - t;
        const double y = 2.0 * pi * t;
        const double y2 = y * y;
        double term = y, sum = y;
        for (int k = 1; k < 14; ++k)
        {
            term *= -y2 / double ((2 * k) * (2 * k + 1));
            sum += term;
        }
        return sum;
    }

    inline constexpr int kTableBits = 12;
    inline constexpr int kTableSize = 1 << kTableBits;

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
} // namespace lattice_detail

/// sin(2 pi x / 2^32) * 2^30 by linear interpolation in a 4096-entry table (max error 1.2e-6 of full scale).
constexpr std::int32_t sinQ30 (std::uint32_t x) noexcept
{
    constexpr int bits = lattice_detail::kTableBits;
    const std::uint32_t i = x >> (32 - bits);
    const std::int64_t frac = std::int64_t ((x >> (32 - bits - 16)) & 0xFFFFu);
    const std::int64_t a = lattice_detail::kSine[i], b = lattice_detail::kSine[i + 1];
    return std::int32_t (a + (((b - a) * frac) >> 16));
}

constexpr std::int32_t cosQ30 (std::uint32_t x) noexcept { return sinQ30 (x + 0x40000000u); }

inline double toRadians (std::uint32_t a) noexcept { return double (std::int32_t (a)) / kUnitsPerRad; }

/// PCG32 (O'Neill): 64-bit LCG state, xorshift-rotate output. Integer only: identical on every platform.
struct Pcg32
{
    std::uint64_t state = 0x853c49e6748fea9bull;
    std::uint64_t inc = 0xda3e39cb94b95bdbull;

    void seed (std::uint64_t s, std::uint64_t stream) noexcept
    {
        state = 0;
        inc = (stream << 1u) | 1u;
        next();
        state += s;
        next();
    }

    std::uint32_t next() noexcept
    {
        const std::uint64_t old = state;
        state = old * 6364136223846793005ull + inc;
        const std::uint32_t xs = std::uint32_t (((old >> 18u) ^ old) >> 27u);
        const std::uint32_t rot = std::uint32_t (old >> 59u);
        return (xs >> rot) | (xs << ((32u - rot) & 31u));
    }
};

/// Irwin-Hall(4) noise: sum of four 16-bit uniforms, centred. Variance 4 (2^32 - 1) / 12, i.e. sd 37837.2 counts;
/// bounded (|n| <= 131070): a rare large draw can never inject an unbounded kick.
inline constexpr double kIrwinHallSd = 37837.22692;

/// Per-tick integer coefficients (built by LatticeParams::coefficients()).
struct LatticeCoeffs
{
    std::int64_t keep = 1 << 30;  ///< velocity retention (1 - gamma h), Q30
    std::int64_t force = 0;       ///< h^2 J in angle units: du = (force * sum sinQ30) >> 30
    std::int64_t drive = 0;       ///< h^2 tau in angle units (added to every top-row site)
    std::int64_t noise = 0;       ///< sqrt(2 gamma T) h^1.5 in angle units per Irwin-Hall sd, Q16
};

/// Physical (double) description of one tick; coefficients() rounds it to integers.
struct LatticeParams
{
    double h = 0.05;          ///< lattice time per tick
    double J = 1.0;
    double T = 0.5;           ///< temperature (J units)
    double gamma = 0.3;       ///< friction
    double tau = 0.0;         ///< top-row torque

    LatticeCoeffs coefficients() const noexcept
    {
        SOUSA_VORTEX_NO_FP_CONTRACT
        LatticeCoeffs c;
        c.keep = std::int64_t ((1.0 - gamma * h) * 1073741824.0 + 0.5);
        c.force = std::int64_t (h * h * J * kUnitsPerRad + 0.5);
        const double drive = h * h * tau * kUnitsPerRad;
        c.drive = std::int64_t (drive >= 0.0 ? drive + 0.5 : drive - 0.5);
        const double sd = std::sqrt (2.0 * gamma * (T > 0.0 ? T : 0.0)) * h * std::sqrt (h) * kUnitsPerRad;
        c.noise = std::int64_t (sd / kIrwinHallSd * 65536.0 + 0.5);
        return c;
    }
};

/// The rotor sheet. Plain data + integer step: trivially copyable, no allocation.
struct XYLattice
{
    static constexpr std::int32_t kMaxVelocity = 1 << 29; ///< pi / 4 per tick: a hard speed limit (never reached in use)

    std::array<std::uint32_t, kSites> theta {};
    std::array<std::int32_t, kSites> vel {};
    Pcg32 rng {};
    std::uint64_t steps = 0;

    /// Deterministic start: an ordered sheet (all angles equal) at rest, seeded noise stream.
    void reset (std::uint64_t seed = 0x5eed0f5ee7ull) noexcept
    {
        theta.fill (0u);
        vel.fill (0);
        rng.seed (seed, 0x7ec7ull);
        steps = 0;
    }

    /// Sum over the neighbours of x of sinQ30(theta_y - theta_x) (int64: up to 4 x 2^30).
    std::int64_t torque (int x, int y) const noexcept
    {
        const std::uint32_t t = theta[std::size_t (site (x, y))];
        std::int64_t s = 0;
        if (x > 0)
            s += sinQ30 (theta[std::size_t (site (x - 1, y))] - t);
        if (x < kSide - 1)
            s += sinQ30 (theta[std::size_t (site (x + 1, y))] - t);
        if (y > 0)
            s += sinQ30 (theta[std::size_t (site (x, y - 1))] - t);
        if (y < kSide - 1)
            s += sinQ30 (theta[std::size_t (site (x, y + 1))] - t);
        return s;
    }

    /// One symplectic-Euler tick: forces from the current angles (all sites), then velocities, then angles.
    void step (const LatticeCoeffs& c) noexcept
    {
        std::array<std::int64_t, kSites> f {};
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x)
                f[std::size_t (site (x, y))] = torque (x, y);

        for (int i = 0; i < kSites; ++i)
        {
            std::int64_t v = vel[std::size_t (i)];
            v = (v * c.keep) >> 30;
            v += (c.force * f[std::size_t (i)]) >> 30;
            if (i < kSide)
                v += c.drive;
            if (c.noise != 0)
            {
                const std::uint32_t r0 = rng.next(), r1 = rng.next();
                const std::int64_t n = std::int64_t (r0 & 0xFFFFu) + std::int64_t (r0 >> 16) + std::int64_t (r1 & 0xFFFFu)
                                       + std::int64_t (r1 >> 16) - 131070;
                v += (n * c.noise) >> 16;
            }
            if (v > kMaxVelocity)
                v = kMaxVelocity;
            else if (v < -kMaxVelocity)
                v = -kMaxVelocity;
            vel[std::size_t (i)] = std::int32_t (v);
            theta[std::size_t (i)] += std::uint32_t (std::int32_t (v));
        }
        ++steps;
    }

    /// Velocities are angle increments PER TICK, so when the lattice time per tick changes from hOld to hNew they must be
    /// rescaled by hNew / hOld (otherwise the angular velocity jumps and the kinetic temperature with it). Integer.
    void rescaleVelocities (double hOld, double hNew) noexcept
    {
        SOUSA_VORTEX_NO_FP_CONTRACT
        if (! (hOld > 0.0) || hNew == hOld)
            return;
        const std::int64_t r = std::int64_t (hNew / hOld * 1073741824.0 + 0.5);
        for (auto& v : vel)
        {
            std::int64_t x = (std::int64_t (v) * r) >> 30;
            x = x > kMaxVelocity ? kMaxVelocity : (x < -kMaxVelocity ? -kMaxVelocity : x);
            v = std::int32_t (x);
        }
    }

    /// Winding number of plaquette (px, py), corners (px, py) (px+1, py) (px+1, py+1) (px, py+1). Exact.
    int winding (int px, int py) const noexcept
    {
        const std::uint32_t a = theta[std::size_t (site (px, py))], b = theta[std::size_t (site (px + 1, py))];
        const std::uint32_t c = theta[std::size_t (site (px + 1, py + 1))], d = theta[std::size_t (site (px, py + 1))];
        const std::int64_t s = std::int64_t (std::int32_t (b - a)) + std::int64_t (std::int32_t (c - b)) + std::int64_t (std::int32_t (d - c))
                               + std::int64_t (std::int32_t (a - d));
        return int (s / 4294967296ll); // exact multiple of 2^32
    }

    /// Mean bond energy <cos(theta_x - theta_y)> over the 180 bonds (double; analysis only).
    double meanBondCos() const noexcept
    {
        double s = 0.0;
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x)
            {
                const std::uint32_t t = theta[std::size_t (site (x, y))];
                if (x < kSide - 1)
                    s += cosQ30 (theta[std::size_t (site (x + 1, y))] - t);
                if (y < kSide - 1)
                    s += cosQ30 (theta[std::size_t (site (x, y + 1))] - t);
            }
        return s / (1073741824.0 * kBonds);
    }
};

} // namespace sousa::vortex

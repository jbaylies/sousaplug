// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX tank topology (T-015): the fixed structure of the 48-line feedback delay network.
//
//   swell stage S0 (8 lines) ──shear──► swell stage S1 (8 lines) ──shear──► Ramanujan core (32 lines) ──► out
//        ▲ input (Bloom)                                                       ▲ input (1 - Bloom)
//
// The per-pass loop matrix is BLOCK LOWER-TRIANGULAR (the non-normal shear): energy only flows S0 -> S1 -> core.
//
// Ramanujan core. The circulant graph C32(1, 4) (vertices Z/32, edges i ~ i +- 1, i ~ i +- 4) is 4-regular, connected,
// nonbipartite and Ramanujan: its adjacency spectrum is lambda_k = 2 cos(2 pi k/32) + 2 cos(8 pi k/32), and
// max_{k != 0} |lambda_k| = 2 + sqrt 2 = 3.414 < 2 sqrt 3 = 3.464 (closed form, deterministic; verified in B1). It is
// 4-edge-coloured by perfect matchings: M1/M2 alternate along the Hamiltonian +-1 cycle, M3/M4 along the four +-4
// 8-cycles. The scattering matrix is the product of four Givens-rotation layers, one per matching:
//     U = G4 G3 G2 G1,  G_k rotates every matched pair by theta = pi/4 + delta  (delta: weak, fixed "GOE" disorder)
// U is exactly orthogonal for any angles (B2), so the core loop is lossless before the decay gains. Cost: 4 layers x
// 16 pairs x 4 multiplies = 8 multiplies per channel. (A single-layer 4-sparse orthogonal matrix cannot do this: a
// symmetric 0/+-1 weighing matrix W(32, 4) with zero diagonal has a rectagraph support, whose connected components
// have at most 2^4 = 16 vertices.)
//
// Swell stages: 8 lines each, Hadamard-8 mixing (orthogonal). Each line's output is split by a lossless "beam
// splitter": alpha (recirculation into its own stage) and beta = sqrt(1 - alpha^2) (forward into the next stage).
//
// Delays (nominal, scaled to the sample rate and rounded to distinct primes at prepare):
//   core:  32 lines geometric 19 .. 61 ms, interleaved (line i gets the (13 i mod 32)-th length) so graph
//          neighbours have unrelated lengths
//   swell: 16 lines geometric 5 .. 29 ms, alternating S0 / S1

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace sousa::bloom
{

inline constexpr int kCoreLines = 32;
inline constexpr int kSwellWidth = 8;
inline constexpr int kSwellStages = 2;
inline constexpr int kSwellLines = kSwellWidth * kSwellStages;
inline constexpr int kTotalLines = kCoreLines + kSwellLines;
inline constexpr int kLayers = 4;
inline constexpr int kPairsPerLayer = kCoreLines / 2;

/// Graph generators: C32(kGenA, kGenB).
inline constexpr int kGenA = 1;
inline constexpr int kGenB = 4;
/// Weak scattering disorder: every Givens angle is pi/4 + delta, |delta| <= kDetune rad (fixed, deterministic).
inline constexpr double kDetune = 0.08;

inline constexpr double kCoreMinMs = 19.0, kCoreMaxMs = 61.0;
inline constexpr double kSwellMinMs = 5.0, kSwellMaxMs = 29.0;

/// ln(1000): a gain of exp(-kLn1000 * t / T60) is -60 dB after T60 seconds.
inline constexpr double kLn1000 = 6.907755278982137;

//==============================================================================
// Graph

/// Partner of vertex i in perfect matching `layer` (0..3) of C32(1, 4).
constexpr int matchingPartner (int layer, int i) noexcept
{
    constexpr int n = kCoreLines;
    switch (layer)
    {
        case 0: return i ^ 1;                                                        // (2k, 2k+1)
        case 1: return (i & 1) ? (i + 1) % n : (i + n - 1) % n;                       // (2k+1, 2k+2)
        case 2: return ((i / 4) & 1) == 0 ? (i + 4) % n : (i + n - 4) % n;            // (i, i+4), block i/4 even
        default: return ((i / 4) & 1) == 1 ? (i + 4) % n : (i + n - 4) % n;           // (i, i+4), block i/4 odd
    }
}

/// Closed-form adjacency eigenvalue lambda_k of C32(a, b).
inline double circulantEigenvalue (int k) noexcept
{
    const double t = 2.0 * std::numbers::pi * double (k) / kCoreLines;
    return 2.0 * std::cos (kGenA * t) + 2.0 * std::cos (kGenB * t);
}

//==============================================================================
// Scattering (Givens layers)

struct GivensPair
{
    std::uint8_t i, j;
    float c, s; ///< [x_i; x_j] <- [c -s; s c] [x_i; x_j];  c^2 + s^2 <= 1 in float
};

using GivensLayers = std::array<std::array<GivensPair, kPairsPerLayer>, kLayers>;

/// Deterministic angles (64-bit LCG): same on every platform and build.
inline GivensLayers makeScattering (double detune = kDetune) noexcept
{
    GivensLayers layers {};
    std::uint64_t state = 0x5eed'b100'0d15'c0deull;
    auto uniform = [&state]() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return double (state >> 11) * (1.0 / 9007199254740992.0) * 2.0 - 1.0; // [-1, 1)
    };
    for (int L = 0; L < kLayers; ++L)
    {
        int p = 0;
        for (int i = 0; i < kCoreLines; ++i)
        {
            const int j = matchingPartner (L, i);
            if (j < i)
                continue;
            const double th = 0.25 * std::numbers::pi + detune * uniform();
            float c = float (std::cos (th)), s = float (std::sin (th));
            // Keep each rotation a contraction in float arithmetic (c^2 + s^2 <= 1 exactly as stored).
            while (double (c) * c + double (s) * s > 1.0)
            {
                c = std::nextafter (c, 0.0f);
                s = std::nextafter (s, 0.0f);
            }
            layers[std::size_t (L)][std::size_t (p++)] = { std::uint8_t (i), std::uint8_t (j), c, s };
        }
    }
    return layers;
}

/// In-place x <- U x.
inline void scatter (const GivensLayers& layers, float* x) noexcept
{
    for (const auto& layer : layers)
        for (const auto& g : layer)
        {
            const float a = x[g.i], b = x[g.j];
            x[g.i] = g.c * a - g.s * b;
            x[g.j] = g.s * a + g.c * b;
        }
}

/// 1/sqrt(8), rounded so that 8 * scale^2 <= 1 (the Hadamard step stays a contraction in float).
inline float hadamard8Scale() noexcept
{
    float s = float (1.0 / std::sqrt (8.0));
    while (8.0 * double (s) * s > 1.0)
        s = std::nextafter (s, 0.0f);
    return s;
}

/// In-place orthonormal Walsh-Hadamard transform of 8 values (3 butterfly layers).
inline void hadamard8 (float* x, float scale) noexcept
{
    for (int h = 1; h < 8; h <<= 1)
        for (int i = 0; i < 8; i += 2 * h)
            for (int j = i; j < i + h; ++j)
            {
                const float a = x[j], b = x[j + h];
                x[j] = a + b;
                x[j + h] = a - b;
            }
    for (int i = 0; i < 8; ++i)
        x[i] *= scale;
}

/// Sylvester-Hadamard sign (-1)^popcount(r & c).
constexpr float walsh (int r, int c) noexcept
{
    int v = r & c, p = 0;
    while (v != 0)
    {
        p ^= v & 1;
        v >>= 1;
    }
    return p ? -1.0f : 1.0f;
}

/// Shear S1 -> core: S1 line j feeds core lines j, j+8, j+16, j+24 with signs walsh(j % 4 + 1, q) / 2. The 32 x 8 map
/// has orthonormal columns with disjoint supports (an isometry).
constexpr float shearCoreSign (int coreLine) noexcept
{
    const int j = coreLine & 7, q = coreLine >> 3;
    return walsh (1 + (j & 3), q);
}

/// Shear S0 -> S1: S0 line j feeds S1 line (j + 3) mod 8 (a permutation, an isometry).
constexpr int shearSwellTarget (int s0Line) noexcept { return (s0Line + 3) & 7; }

//==============================================================================
// Delays

inline bool isPrime (int v) noexcept
{
    if (v < 2)
        return false;
    for (int d = 2; d * d <= v; ++d)
        if (v % d == 0)
            return false;
    return true;
}

struct DelaySet
{
    std::array<int, kCoreLines> core {};
    std::array<int, kSwellWidth> s0 {}, s1 {};

    int maxCore() const noexcept { return *std::max_element (core.begin(), core.end()); }
    int minS1() const noexcept { return *std::min_element (s1.begin(), s1.end()); }
    int maxSwell() const noexcept { return std::max (*std::max_element (s0.begin(), s0.end()), *std::max_element (s1.begin(), s1.end())); }
    long total() const noexcept
    {
        long t = 0;
        for (int m : core)
            t += m;
        for (int m : s0)
            t += m;
        for (int m : s1)
            t += m;
        return t;
    }
};

/// Nominal lengths (seconds) rounded to 48 distinct primes at `fs`. Allocation-free.
inline DelaySet designDelays (double fs) noexcept
{
    DelaySet d;
    std::array<int, kTotalLines> used {};
    int nUsed = 0;
    auto take = [&] (double seconds) {
        const long centre = std::max (2L, std::lround (seconds * fs));
        for (long off = 0;; ++off)
            for (long sign : { 1L, -1L })
            {
                const long c = centre + sign * off;
                if (c < 2 || ! isPrime (int (c)))
                    continue;
                if (std::find (used.begin(), used.begin() + nUsed, int (c)) != used.begin() + nUsed)
                    continue;
                used[std::size_t (nUsed++)] = int (c);
                return int (c);
            }
    };
    for (int i = 0; i < kCoreLines; ++i)
    {
        const double sec = 1.0e-3 * kCoreMinMs * std::pow (kCoreMaxMs / kCoreMinMs, double (i) / (kCoreLines - 1));
        d.core[std::size_t ((i * 13) % kCoreLines)] = take (sec);
    }
    for (int k = 0; k < kSwellLines; ++k)
    {
        const double sec = 1.0e-3 * kSwellMinMs * std::pow (kSwellMaxMs / kSwellMinMs, double (k) / (kSwellLines - 1));
        (k % 2 == 0 ? d.s0 : d.s1)[std::size_t (k / 2)] = take (sec);
    }
    return d;
}

/// Mean nominal swell-line delay in seconds (the swell's transport time per stage).
inline double meanSwellSeconds() noexcept
{
    double s = 0.0;
    for (int k = 0; k < kSwellLines; ++k)
        s += 1.0e-3 * kSwellMinMs * std::pow (kSwellMaxMs / kSwellMinMs, double (k) / (kSwellLines - 1));
    return s / kSwellLines;
}

//==============================================================================
// Stability certificate (see bloom_tank.h, "Guarantee"). For gains bounded by g (core) and a (S1 recirculation):
//   V = p0 E_S0 + p1 E_S1 + E_core + mu |s|^2,   mu = 1/g^2,  p1 = 2/(1 - g^2),  p0 = 1.01 p1 (1 + a^2)/(1 - a^2)
// is non-increasing whenever the input is zero, under ANY time variation of every gain / filter coefficient within
// the bounds, for any delay lengths. The core state can therefore never exceed p0 times the injected energy.

struct Certificate
{
    double gMax = 0.0, aMax = 0.0, mu = 1.0, p1 = 1.0, p0 = 1.0;
    double boundDb() const noexcept { return 10.0 * std::log10 (p0); } ///< worst-case amplitude gain of the core state
};

inline Certificate makeCertificate (double gMax, double aMax) noexcept
{
    Certificate c;
    c.gMax = gMax;
    c.aMax = aMax;
    c.mu = 1.0 / (gMax * gMax);
    c.p1 = 2.0 / (1.0 - gMax * gMax);
    c.p0 = 1.01 * c.p1 * (1.0 + aMax * aMax) / (1.0 - aMax * aMax);
    return c;
}

} // namespace sousa::bloom

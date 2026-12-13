// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VELVET TORUS: the continuous Thorp hypercube butterfly (T-019, Family 238).
//
// N = 32 = 2^5 lines, d = 5 stages, 16 Givens rotations per stage = 80 rotations per sample. Stage s pairs line i with
// its hypercube neighbour i ^ 2^s:
//
//     [v'_i ]   [  c   s ] [v_i ]      c = kappa cos psi, s = kappa sin psi
//     [v'_j ] = [ -s   c ] [v_j ],     j = i | 2^s (bit s of i clear)
//
// At psi in {0, pi/2} a stage is exactly one switch layer of the Thorp shuffle written in the paper's cyclic-coordinate
// frame (Optimal-order mixing of the Thorp shuffle, section 2: after undoing the rotation R, the shuffles become
// switches along successive coordinate directions); a full sweep of the 5 directions is d physical shuffles. Continuous
// psi(t) interpolates "keep" and "swap" unitarily: no click, no energy change.
//
// Passivity in float, not just in exact arithmetic:
//  * kappa = 1 - 2^-16 is folded into every (c, s) (-0.0007 dB over the 5 stages): the rounding error of one rotation
//    in float (a few 2^-24 relative) plus the drift of the 32-step linear ramp (<= 2^-19) stay below the 2^-16 margin,
//    so ||B v||_2 <= ||v||_2 holds for the computed result (W1 checks 10^6 draws).
//  * Between control points (c, s) is interpolated LINEARLY. A chord of the circle lies inside it, so the interpolated
//    2x2 block is r x (rotation) with r <= 1: still a contraction for any angle trajectory. The dip is
//    r = cos(dpsi / 2) for an angle step dpsi per control period (< 1e-5 at the shipped rates: no audible AM).

#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace sousa::velvet
{

inline constexpr int kLines = 32;
inline constexpr int kStages = 5;
inline constexpr int kPairsPerStage = kLines / 2;
inline constexpr int kRotations = kStages * kPairsPerStage; // 80
inline constexpr float kRotationKappa = 1.0f - 1.0f / 65536.0f;

/// Index of the low line of pair `p` in stage `s` (bit s clear): insert a 0 bit at position s.
constexpr int pairLow (int s, int p) noexcept
{
    const int lowMask = (1 << s) - 1;
    return ((p & ~lowMask) << 1) | (p & lowMask);
}

struct Butterfly
{
    // Current (c, s) and their per-sample increments, [stage * 16 + pair].
    alignas (32) std::array<float, kRotations> c {}, s {}, dc {}, ds {};

    void setIdentity() noexcept
    {
        c.fill (kRotationKappa);
        s.fill (0.0f);
        dc.fill (0.0f);
        ds.fill (0.0f);
    }

    /// Start a linear ramp from the current (c, s) to kappa (cos psi, sin psi) over `samples` samples.
    void rampTo (const float* psi, int samples) noexcept
    {
        const float inv = 1.0f / float (samples);
        for (int k = 0; k < kRotations; ++k)
        {
            const float tc = kRotationKappa * std::cos (psi[k]);
            const float ts = kRotationKappa * std::sin (psi[k]);
            dc[std::size_t (k)] = (tc - c[std::size_t (k)]) * inv;
            ds[std::size_t (k)] = (ts - s[std::size_t (k)]) * inv;
        }
    }

    /// Jump (no ramp), e.g. on reset.
    void jumpTo (const float* psi) noexcept
    {
        for (int k = 0; k < kRotations; ++k)
        {
            c[std::size_t (k)] = kRotationKappa * std::cos (psi[k]);
            s[std::size_t (k)] = kRotationKappa * std::sin (psi[k]);
            dc[std::size_t (k)] = ds[std::size_t (k)] = 0.0f;
        }
    }

    /// Applies the 5 stages in place to v[32] with the current coefficients.
    void apply (float* v) const noexcept
    {
        for (int st = 0; st < kStages; ++st)
        {
            const int bit = 1 << st;
            const float* cs = c.data() + st * kPairsPerStage;
            const float* sn = s.data() + st * kPairsPerStage;
            for (int p = 0; p < kPairsPerStage; ++p)
            {
                const int i = pairLow (st, p), j = i | bit;
                const float a = v[i], b = v[j];
                v[i] = cs[p] * a + sn[p] * b;
                v[j] = cs[p] * b - sn[p] * a;
            }
        }
    }

    /// Advances the linear ramp by one sample (call after apply()).
    void advance() noexcept
    {
        for (int k = 0; k < kRotations; ++k)
        {
            c[std::size_t (k)] += dc[std::size_t (k)];
            s[std::size_t (k)] += ds[std::size_t (k)];
        }
    }

    /// The transposed sweep (B^T): used to compute the tap-weight vectors w = B^T c_out for telemetry.
    void applyTransposed (float* v) const noexcept
    {
        for (int st = kStages - 1; st >= 0; --st)
        {
            const int bit = 1 << st;
            const float* cs = c.data() + st * kPairsPerStage;
            const float* sn = s.data() + st * kPairsPerStage;
            for (int p = 0; p < kPairsPerStage; ++p)
            {
                const int i = pairLow (st, p), j = i | bit;
                const float a = v[i], b = v[j];
                v[i] = cs[p] * a - sn[p] * b;
                v[j] = sn[p] * a + cs[p] * b;
            }
        }
    }
};

} // namespace sousa::velvet

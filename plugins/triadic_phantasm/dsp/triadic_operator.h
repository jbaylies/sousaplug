// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// TRIADIC PHANTASM core (T-013): the causal, windowed, discrete trilinear Hilbert operator (Family 086)
//
//     D[c] = sum_k c_k ( u[c - r1 k Δ] v[c - r2 k Δ] w[c - k Δ]  -  u[c + r1 k Δ] v[c + r2 k Δ] w[c + k Δ] )
//     S[c] = sum_k c_k ( u[c - r1 k Δ] v[c - r2 k Δ] w[c - k Δ]  +  u[c + r1 k Δ] v[c + r2 k Δ] w[c + k Δ] )
//
// evaluated at the operator rate (2x the host rate below 64 kHz), with the centre c = n - L delayed by the
// look-ahead L = (2K - 1) Δ so the whole two-sided window is causal.
//
// Kernel. Lags are the ODD integers k = 1, 3, ..., 2K - 1 (K = 32 taps) with c_k = (2 / (pi k)) * hann(k): the
// standard discrete Hilbert transformer. Its symbol is exactly what the continuous p.v. integral promises:
//     D:  e^{i(w1+w2+w3)c} * (-i) m(theta),   m(theta) = 2 sum c_k sin(k theta)  ~  sgn(theta)  on (-pi, pi)
//     S:  e^{i(w1+w2+w3)c} *      s(theta),   s(theta) = 2 sum c_k cos(k theta)  ~  -(2/pi) ln|tan(theta/2)|
// with theta = Δ (r1 w1 + r2 w2 + w3) (rad per operator sample). The literal sketch in REALTIME_DSP_FINDINGS.md
// (every integer k, weight 1/(pi k)) has the sawtooth symbol 1 - theta/pi instead of sgn: its quadrature gain
// falls linearly to 0 at theta = pi. The odd-lag kernel is the correct discretisation and costs half the taps.
//
// D is the trilinear Hilbert transform proper: every triad (w1, w2, w3) is passed with |m| = 1 and a +-90 degree
// phase set by sgn(r . w); exactly aligned triads (r . w = 0, the "arithmetic progression" lines) are NULLED.
// S is its even companion (the symmetric 1/|t| kernel): the same triads with the log-resonance s(theta), which
// peaks on the aligned lines. By Parseval both have the same mean-square symbol (2 sum c_k^2 = 1), so for white
// input E[D^2] = E[S^2] and an equal-power blend keeps the level.
//
// Slopes: the largest slope is normalised to 1 (r3 = 1), so w is read at integer lags k Δ and the look-ahead is
// independent of the slope ratios (latency never changes when Morph moves). u and v are read at fractional lags
// r1 k Δ, r2 k Δ (r <= 0.95) with 4-point Lagrange interpolation; the per-tap integer offsets and weights are
// recomputed only when the slopes change (once per operator block while Morph is moving).
//
// Real time: fixed-size tables, no allocation, no branches in the inner loops (vectorised over time).

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace sousa::triadic
{

inline constexpr int kTaps = 32;      ///< odd lags 1, 3, ..., 63 (in units of Δ)
inline constexpr int kMaxLag = 2 * kTaps - 1;
inline constexpr int kOpBlock = 16;   ///< operator-rate samples per block
inline constexpr double kGolden = 1.6180339887498948482;

/// Slope triple (alpha1 : alpha2 : alpha3) for Morph 0..1: 1:2:3 (harmonic / arithmetic) -> 1:phi:phi^2 (golden).
struct Slopes
{
    double a1 = 1.0, a2 = 2.0, a3 = 3.0;

    static Slopes forMorph (double morph) noexcept
    {
        morph = morph < 0.0 ? 0.0 : (morph > 1.0 ? 1.0 : morph);
        Slopes s;
        s.a1 = 1.0;
        s.a2 = 2.0 + morph * (kGolden - 2.0);
        s.a3 = 3.0 + morph * (kGolden * kGolden - 3.0);
        return s;
    }

    double r1() const noexcept { return a1 / a3; }
    double r2() const noexcept { return a2 / a3; }
};

/// Hann-tapered odd-lag discrete Hilbert coefficients c_k (index t <-> k = 2t + 1).
struct Kernel
{
    std::array<float, kTaps> c {};

    static Kernel make() noexcept
    {
        Kernel kern;
        for (int t = 0; t < kTaps; ++t)
        {
            const double k = 2.0 * t + 1.0;
            const double h = std::cos (0.5 * std::numbers::pi * k / double (kMaxLag + 2)); // 0 at k = 2K + 1
            kern.c[std::size_t (t)] = float (2.0 / (std::numbers::pi * k) * h * h);
        }
        return kern;
    }

    /// Antisymmetric (Hilbert) symbol m(theta) = 2 sum c_k sin(k theta).
    double m (double theta) const noexcept
    {
        double acc = 0.0;
        for (int t = 0; t < kTaps; ++t)
            acc += 2.0 * double (c[std::size_t (t)]) * std::sin ((2.0 * t + 1.0) * theta);
        return acc;
    }

    /// Symmetric (resonance) symbol s(theta) = 2 sum c_k cos(k theta).
    double s (double theta) const noexcept
    {
        double acc = 0.0;
        for (int t = 0; t < kTaps; ++t)
            acc += 2.0 * double (c[std::size_t (t)]) * std::cos ((2.0 * t + 1.0) * theta);
        return acc;
    }

    /// Mean-square symbol 2 sum c_k^2 (equal for m and s; ~1 for the ideal sgn).
    double meanSquare() const noexcept
    {
        double acc = 0.0;
        for (const float v : c)
            acc += 2.0 * double (v) * double (v);
        return acc;
    }
};

/// 4-point Lagrange weights for a read at fractional position mu in [0, 1] between points 0 and 1 of (-1, 0, 1, 2).
inline void lagrange4 (double mu, float* w) noexcept
{
    const double a = mu + 1.0, b = mu, c = mu - 1.0, d = mu - 2.0;
    w[0] = float (-b * c * d / 6.0);
    w[1] = float (a * c * d / 2.0);
    w[2] = float (-a * b * d / 2.0);
    w[3] = float (a * b * c / 6.0);
}

/// Per-tap read tables for one slope setting and lag step Δ.
struct TapTable
{
    // Offsets relative to the centre c of the FIRST point of each 4-point window (u, v), or of the sample (w).
    std::array<int, kTaps> uPast {}, uFut {}, vPast {}, vFut {}, wLag {};
    std::array<std::array<float, 4>, kTaps> wuPast {}, wuFut {}, wvPast {}, wvFut {};
    double r1 = -1.0, r2 = -1.0;
    int step = 0;

    void build (double newR1, double newR2, int lagStep) noexcept
    {
        r1 = newR1;
        r2 = newR2;
        step = lagStep;
        for (int t = 0; t < kTaps; ++t)
        {
            const int k = 2 * t + 1;
            wLag[std::size_t (t)] = k * lagStep;
            one (r1 * k * lagStep, uPast[std::size_t (t)], uFut[std::size_t (t)], wuPast[std::size_t (t)], wuFut[std::size_t (t)]);
            one (r2 * k * lagStep, vPast[std::size_t (t)], vFut[std::size_t (t)], wvPast[std::size_t (t)], wvFut[std::size_t (t)]);
        }
    }

    /// Largest |offset| touched relative to the centre (look-ahead / look-back requirement).
    int reach() const noexcept { return kMaxLag * step; }

private:
    static void one (double lag, int& past, int& fut, std::array<float, 4>& wp, std::array<float, 4>& wf) noexcept
    {
        const double ip = std::floor (lag);
        const int i = int (ip);
        const double f = lag - ip;
        // past read at c - lag = (c - i - 1) + (1 - f); 4-point window starts one before the base point
        past = -i - 2;
        lagrange4 (1.0 - f, wp.data());
        // future read at c + lag = (c + i) + f
        fut = i - 1;
        lagrange4 (f, wf.data());
    }
};

/// Evaluates kOpBlock outputs of the trilinear forms. `u`, `v`, `w` point at the CENTRE sample of the first
/// output; each must be readable over [centre - reach, centre + kOpBlock - 1 + reach]. Writes the past-product
/// sum P- (pm) and the future-product sum P+ (pp); D = pm - pp, S = pm + pp.
inline void evaluateBlock (const TapTable& tab, const Kernel& kern, const float* u, const float* v, const float* w,
                           float* pm, float* pp) noexcept
{
    constexpr int B = kOpBlock;
    float am[B] {}, ap[B] {};
    for (int t = 0; t < kTaps; ++t)
    {
        const std::size_t ts = std::size_t (t);
        const float ck = kern.c[ts];
        const float* u0 = u + tab.uPast[ts];
        const float* u1 = u + tab.uFut[ts];
        const float* v0 = v + tab.vPast[ts];
        const float* v1 = v + tab.vFut[ts];
        const float* w0 = w - tab.wLag[ts];
        const float* w1 = w + tab.wLag[ts];
        const float a0 = tab.wuPast[ts][0], a1 = tab.wuPast[ts][1], a2 = tab.wuPast[ts][2], a3 = tab.wuPast[ts][3];
        const float b0 = tab.wuFut[ts][0], b1 = tab.wuFut[ts][1], b2 = tab.wuFut[ts][2], b3 = tab.wuFut[ts][3];
        const float d0 = tab.wvPast[ts][0], d1 = tab.wvPast[ts][1], d2 = tab.wvPast[ts][2], d3 = tab.wvPast[ts][3];
        const float e0 = tab.wvFut[ts][0], e1 = tab.wvFut[ts][1], e2 = tab.wvFut[ts][2], e3 = tab.wvFut[ts][3];

        for (int i = 0; i < B; ++i)
        {
            const float up = a0 * u0[i] + a1 * u0[i + 1] + a2 * u0[i + 2] + a3 * u0[i + 3];
            const float uf = b0 * u1[i] + b1 * u1[i + 1] + b2 * u1[i + 2] + b3 * u1[i + 3];
            const float vp = d0 * v0[i] + d1 * v0[i + 1] + d2 * v0[i + 2] + d3 * v0[i + 3];
            const float vf = e0 * v1[i] + e1 * v1[i + 1] + e2 * v1[i + 2] + e3 * v1[i + 3];
            am[i] += ck * (up * vp * w0[i]);
            ap[i] += ck * (uf * vf * w1[i]);
        }
    }
    for (int i = 0; i < B; ++i)
    {
        pm[i] = am[i];
        pp[i] = ap[i];
    }
}

/// The exact discrete symbol the block evaluator implements for a single complex triad (w1, w2, w3 in rad per
/// operator sample), INCLUDING the Lagrange interpolation of u and v: returns the complex gains (gPast, gFut) such
/// that P- = gPast * e^{i(w1+w2+w3)c} and P+ = gFut * e^{i(w1+w2+w3)c}. Used by the tests as the "exact trilinear
/// response" reference.
struct ComplexGain
{
    double pr = 0.0, pi = 0.0, fr = 0.0, fi = 0.0;
};

inline ComplexGain exactTriadGain (const TapTable& tab, const Kernel& kern, double w1, double w2, double w3) noexcept
{
    auto interp = [] (int off, const std::array<float, 4>& wt, double om, double& re, double& im)
    {
        re = im = 0.0;
        for (int q = 0; q < 4; ++q)
        {
            re += double (wt[std::size_t (q)]) * std::cos (om * (off + q));
            im += double (wt[std::size_t (q)]) * std::sin (om * (off + q));
        }
    };
    auto mul = [] (double ar, double ai, double br, double bi, double& cr, double& ci)
    {
        cr = ar * br - ai * bi;
        ci = ar * bi + ai * br;
    };
    ComplexGain g;
    for (int t = 0; t < kTaps; ++t)
    {
        const std::size_t ts = std::size_t (t);
        double ur, ui, vr, vi, xr, xi, yr, yi;
        interp (tab.uPast[ts], tab.wuPast[ts], w1, ur, ui);
        interp (tab.vPast[ts], tab.wvPast[ts], w2, vr, vi);
        mul (ur, ui, vr, vi, xr, xi);
        mul (xr, xi, std::cos (-w3 * tab.wLag[ts]), std::sin (-w3 * tab.wLag[ts]), yr, yi);
        g.pr += kern.c[ts] * yr;
        g.pi += kern.c[ts] * yi;
        interp (tab.uFut[ts], tab.wuFut[ts], w1, ur, ui);
        interp (tab.vFut[ts], tab.wvFut[ts], w2, vr, vi);
        mul (ur, ui, vr, vi, xr, xi);
        mul (xr, xi, std::cos (w3 * tab.wLag[ts]), std::sin (w3 * tab.wLag[ts]), yr, yi);
        g.fr += kern.c[ts] * yr;
        g.fi += kern.c[ts] * yi;
    }
    return g;
}

} // namespace sousa::triadic

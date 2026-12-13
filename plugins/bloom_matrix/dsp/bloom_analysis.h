// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX offline analysis (T-015): double-precision linear algebra for the validation harness and the table
// generator. NEVER used on the audio thread (allocates).
//
//   * lambdaMax (symmetric): Householder tridiagonalisation + Sturm-sequence bisection (O(n^3) once, then O(n) per
//     bisection step; exact to ~1e-13 relative)
//   * numericalRadius: w(A) = max_theta lambda_max ((e^{i theta} A + e^{-i theta} A^*) / 2). For real A the Hermitian
//     part H(theta) = cos(theta) S + i sin(theta) K (S symmetric, K skew) is embedded as the real symmetric
//     [[X, -Y], [Y, X]], whose spectrum is that of H doubled; theta in [0, pi] suffices (conjugate symmetry).
//     Coarse grid + golden-section refinement (lambda_max(H(theta)) is the support function of W(A)).
//   * specNorm: sqrt (lambda_max (A^T A)).
//   * passMatrix: the tank's per-pass loop matrix at DC, built from the tank's own float coefficients.

#pragma once

#include "bloom_tank.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace sousa::bloom::analysis
{

using Mat = std::vector<double>; ///< row-major n x n

inline Mat identity (int n)
{
    Mat m (std::size_t (n * n), 0.0);
    for (int i = 0; i < n; ++i)
        m[std::size_t (i * n + i)] = 1.0;
    return m;
}

inline Mat multiply (const Mat& a, const Mat& b, int n)
{
    Mat c (std::size_t (n * n), 0.0);
    for (int i = 0; i < n; ++i)
        for (int k = 0; k < n; ++k)
        {
            const double v = a[std::size_t (i * n + k)];
            if (v == 0.0)
                continue;
            for (int j = 0; j < n; ++j)
                c[std::size_t (i * n + j)] += v * b[std::size_t (k * n + j)];
        }
    return c;
}

inline Mat transpose (const Mat& a, int n)
{
    Mat t (std::size_t (n * n));
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            t[std::size_t (j * n + i)] = a[std::size_t (i * n + j)];
    return t;
}

/// Eigenvalues of a real symmetric matrix, as a tridiagonal (d, e) via Householder reflections. `a` is destroyed.
inline void tridiagonalise (Mat& a, int n, std::vector<double>& d, std::vector<double>& e)
{
    d.assign (std::size_t (n), 0.0);
    e.assign (std::size_t (n), 0.0);
    std::vector<double> v (static_cast<std::size_t> (n)), p (static_cast<std::size_t> (n));
    auto A = [&] (int i, int j) -> double& { return a[std::size_t (i * n + j)]; };
    for (int k = 0; k + 2 < n; ++k)
    {
        double alpha = 0.0;
        for (int i = k + 1; i < n; ++i)
            alpha += A (i, k) * A (i, k);
        alpha = std::sqrt (alpha);
        if (alpha < 1e-300)
        {
            e[std::size_t (k)] = 0.0;
            continue;
        }
        if (A (k + 1, k) > 0)
            alpha = -alpha;
        for (int i = 0; i < n; ++i)
            v[std::size_t (i)] = 0.0;
        v[std::size_t (k + 1)] = A (k + 1, k) - alpha;
        for (int i = k + 2; i < n; ++i)
            v[std::size_t (i)] = A (i, k);
        double vv = 0.0;
        for (int i = k + 1; i < n; ++i)
            vv += v[std::size_t (i)] * v[std::size_t (i)];
        if (vv < 1e-300)
        {
            e[std::size_t (k)] = A (k + 1, k);
            continue;
        }
        // A <- H A H, H = I - 2 v v^T / vv
        for (int i = k; i < n; ++i)
        {
            double s = 0.0;
            for (int j = k + 1; j < n; ++j)
                s += A (i, j) * v[std::size_t (j)];
            p[std::size_t (i)] = 2.0 * s / vv;
        }
        double vp = 0.0;
        for (int i = k + 1; i < n; ++i)
            vp += v[std::size_t (i)] * p[std::size_t (i)];
        const double kk = vp / vv;
        for (int i = k; i < n; ++i)
            p[std::size_t (i)] -= kk * v[std::size_t (i)];
        for (int i = k; i < n; ++i)
            for (int j = k; j < n; ++j)
                A (i, j) -= v[std::size_t (i)] * p[std::size_t (j)] + p[std::size_t (i)] * v[std::size_t (j)];
        e[std::size_t (k)] = alpha;
    }
    for (int i = 0; i < n; ++i)
        d[std::size_t (i)] = A (i, i);
    if (n >= 2)
        e[std::size_t (n - 2)] = A (n - 1, n - 2);
}

/// Number of eigenvalues < x of the symmetric tridiagonal (d, e) (Sturm sequence).
inline int sturmCount (const std::vector<double>& d, const std::vector<double>& e, double x)
{
    int count = 0;
    double q = 1.0;
    const int n = int (d.size());
    for (int i = 0; i < n; ++i)
    {
        const double ee = i > 0 ? e[std::size_t (i - 1)] : 0.0;
        q = d[std::size_t (i)] - x - (i > 0 ? ee * ee / q : 0.0);
        if (q == 0.0)
            q = 1e-300;
        if (q < 0.0)
            ++count;
    }
    return count;
}

/// k-th smallest eigenvalue (0-based) of a real symmetric matrix.
inline double symmetricEigenvalue (Mat a, int n, int k)
{
    std::vector<double> d, e;
    tridiagonalise (a, n, d, e);
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i < n; ++i)
    {
        const double r = (i > 0 ? std::abs (e[std::size_t (i - 1)]) : 0.0) + (i + 1 < n ? std::abs (e[std::size_t (i)]) : 0.0);
        lo = std::min (lo, d[std::size_t (i)] - r);
        hi = std::max (hi, d[std::size_t (i)] + r);
    }
    lo -= 1e-12;
    hi += 1e-12;
    for (int it = 0; it < 200 && hi - lo > 1e-15 * std::max (1.0, std::abs (hi)); ++it)
    {
        const double mid = 0.5 * (lo + hi);
        (sturmCount (d, e, mid) > k ? hi : lo) = mid;
    }
    return 0.5 * (lo + hi);
}

inline double lambdaMax (const Mat& a, int n) { return symmetricEigenvalue (a, n, n - 1); }
inline double lambdaMin (const Mat& a, int n) { return symmetricEigenvalue (a, n, 0); }

/// All eigenvalues (ascending) of a small symmetric matrix.
inline std::vector<double> symmetricSpectrum (const Mat& a, int n)
{
    std::vector<double> out;
    for (int k = 0; k < n; ++k)
        out.push_back (symmetricEigenvalue (a, n, k));
    return out;
}

inline double specNorm (const Mat& a, int n)
{
    return std::sqrt (std::max (0.0, lambdaMax (multiply (transpose (a, n), a, n), n)));
}

/// lambda_max of the Hermitian part of e^{i theta} A (real A).
inline double supportFunction (const Mat& A, int n, double theta)
{
    const int m = 2 * n;
    Mat E (std::size_t (m * m), 0.0);
    const double c = std::cos (theta), s = std::sin (theta);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
        {
            const double X = c * 0.5 * (A[std::size_t (i * n + j)] + A[std::size_t (j * n + i)]);
            const double Y = s * 0.5 * (A[std::size_t (i * n + j)] - A[std::size_t (j * n + i)]);
            E[std::size_t (i * m + j)] = X;
            E[std::size_t ((i + n) * m + (j + n))] = X;
            E[std::size_t (i * m + (j + n))] = -Y;
            E[std::size_t ((i + n) * m + j)] = Y;
        }
    return lambdaMax (E, m);
}

/// w(A) for a real square matrix.
inline double numericalRadius (const Mat& A, int n, int grid = 72)
{
    double best = -1e300, bestTheta = 0.0;
    for (int g = 0; g <= grid; ++g)
    {
        const double th = std::numbers::pi * g / grid;
        const double v = supportFunction (A, n, th);
        if (v > best)
            best = v, bestTheta = th;
    }
    double lo = bestTheta - std::numbers::pi / grid, hi = bestTheta + std::numbers::pi / grid;
    for (int it = 0; it < 40; ++it)
    {
        const double m1 = lo + (hi - lo) * 0.381966, m2 = lo + (hi - lo) * 0.618034;
        if (supportFunction (A, n, m1) > supportFunction (A, n, m2))
            hi = m2;
        else
            lo = m1;
    }
    return std::max (best, supportFunction (A, n, 0.5 * (lo + hi)));
}

/// max over k = 1..kMax of ||A^k||_2, and the k where it occurs.
inline double peakPowerNorm (const Mat& A, int n, int kMax, int* argK = nullptr)
{
    Mat P = A;
    double best = 0.0;
    for (int k = 1; k <= kMax; ++k)
    {
        if (k > 1)
            P = multiply (A, P, n);
        const double v = specNorm (P, n);
        if (v > best)
        {
            best = v;
            if (argK != nullptr)
                *argK = k;
        }
    }
    return best;
}

//==============================================================================
// The tank's per-pass matrix (state ordering: core 0..31, S0 32..39, S1 40..47). Row = written line, column = line
// output read. Damping filters at DC (gain 1).

inline constexpr int kPassN = kTotalLines;

inline Mat scatteringMatrix (const GivensLayers& layers)
{
    Mat U = identity (kCoreLines);
    for (const auto& layer : layers)
    {
        Mat G = identity (kCoreLines);
        for (const auto& g : layer)
        {
            G[std::size_t (g.i * kCoreLines + g.i)] = g.c;
            G[std::size_t (g.i * kCoreLines + g.j)] = -double (g.s);
            G[std::size_t (g.j * kCoreLines + g.i)] = g.s;
            G[std::size_t (g.j * kCoreLines + g.j)] = g.c;
        }
        U = multiply (G, U, kCoreLines);
    }
    return U;
}

inline Mat hadamard8Matrix (double scale)
{
    Mat H (64);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j)
            H[std::size_t (i * 8 + j)] = walsh (i, j) * scale;
    return H;
}

inline Mat passMatrix (const BloomTank& tank)
{
    const int n = kPassN;
    Mat A (std::size_t (n * n), 0.0);
    const Mat U = scatteringMatrix (tank.getScattering());
    const Mat H = hadamard8Matrix (tank.hadamardScale());
    for (int i = 0; i < kCoreLines; ++i)
    {
        for (int j = 0; j < kCoreLines; ++j)
            A[std::size_t (i * n + j)] = U[std::size_t (i * kCoreLines + j)] * tank.coreGain (j);
        const int s1 = i & 7;
        A[std::size_t (i * n + (kCoreLines + kSwellWidth + s1))] = tank.shearCoeff (i) * double (tank.swellBeta (1, s1));
    }
    for (int r = 0; r < kSwellWidth; ++r)
        for (int c = 0; c < kSwellWidth; ++c)
        {
            A[std::size_t ((kCoreLines + r) * n + (kCoreLines + c))] = H[std::size_t (r * 8 + c)] * tank.swellAlpha (0, c);
            A[std::size_t ((kCoreLines + kSwellWidth + r) * n + (kCoreLines + kSwellWidth + c))] = H[std::size_t (r * 8 + c)] * tank.swellAlpha (1, c);
        }
    for (int j = 0; j < kSwellWidth; ++j)
        A[std::size_t ((kCoreLines + kSwellWidth + shearSwellTarget (j)) * n + (kCoreLines + j))] = tank.swellBeta (0, j);
    return A;
}

} // namespace sousa::bloom::analysis

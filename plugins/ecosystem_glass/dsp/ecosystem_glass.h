// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ECOSYSTEM GLASS, Part B (T-023): the 64-spin critical Sherrington-Kirkpatrick "glass memory" (Family 227).
//
// Couplings. J_ij = J_ji in {-1, +1} (i < j, deterministic splitmix64 stream from kGlassSeed), J_ii = 0, W = J / sqrt(N),
// N = 64: exactly the Rademacher law D of the preprint's Theorem (eq. (1)). The spectrum of W fills the semicircle on
// [-2, 2]; its upper edge in critical units is g_a = T_n (2 - lambda_a), T_n = N^(2/3) = 16. The seed is fixed (one
// realisation of the disorder, like a physical glass sample); it was chosen (ecosystem_explore G1, 4096 seeds) for an
// ordinary edge (g_1 in the bulk of the Tracy-Widom range, lambda_1 < 2) and a strong overlap of the slowest mode with
// the uniform field, so the instrument fossilises reliably. E6 checks the realisation.
//
// Dynamics (soft spins m in (-1, 1)^N, one step per control tick of dt seconds, clock tau seconds):
//
//     u = beta W m - beta^2 m + beta h,        m <- m + a (tanh(u) - m),     a = 1 - exp(-dt / tau)
//
//  * -beta^2 m is the Onsager reaction term of the TAP equations at the paramagnet (q = 0). Linearised at m = 0 the
//    mode a relaxes at rate (1 + beta^2 - beta lambda_a) / tau, which at the critical beta = 1 is exactly the
//    preprint's d_a = 2 - lambda_a: the slowest mode sits in the critical edge window (critical slowing, time scale
//    T_n tau / g_1). Bulk modes relax ~25 x faster.
//  * |m_i| < 1 always: the update is a convex combination of values in (-1, 1) (a strict discrete invariant).
//  * Thaw guarantee: with beta lambda_1 - beta^2 < 1 (true for every beta when lambda_1 < 2) the only fixed point at
//    h = 0 is m = 0. If m = tanh(A m), A = beta W - beta^2 I, then m.Am <= (beta lambda_1 - beta^2)|m|^2 < |m|^2 but
//    m.Am = sum m_i u_i >= sum tanh(u_i)^2 = |m|^2 (|tanh u| <= |u|, same sign): contradiction unless m = 0. With the
//    Hopfield Lyapunov function every trajectory converges, so a frozen glass always thaws once the field is gone.
//    (The full TAP term -beta^2 (1 - q) m would admit frozen fixed points with q > 2 - lambda_1: a glass that never
//    thaws. We keep the paramagnetic reaction term on purpose.)
//
// Readout = the preprint's critical coordinates. x_a = N^(-1/3) <u_a, m> for the edge modes (g_a <= kEdgeWindowG).
// The Theorem's quench law h_s Pi_g starts at delta_0 (s -> 0: the edge coordinates vanish) and fills in as the
// waiting time s grows. Here the "quench" is a note onset and the waiting time is how long the field (sound) is held:
// a short pluck leaves the edge coordinates near 0 (the fast bulk responds, but it is not read), a long hold builds
// them up on the critical clock, and after release they relax on that same slow clock.
// Psi = sum_edge x_a^2, normalised by its linear-response value at a fully aged hold (Psi_full).
//
// What is NOT claimed: N = 64 is far from the N -> infinity GOE-edge limit (only 2-3 modes lie in the edge window),
// the glass is deterministic mean-field (no thermal noise: the T = 0 spherical-type relaxation of the edge), and the
// field is a musical drive, not part of the theorem. E7 measures this glass's two-time function, E8 runs the
// literal Ising heat-bath dynamics of the theorem on the same J and measures B_n(s, t).

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace sousa::ecosystem
{

inline constexpr int kSpins = 64;
inline constexpr int kLatticeSide = 8;
inline constexpr double kCriticalTime = 16.0;     ///< T_n = N^(2/3)
inline constexpr double kCritScale = 0.25;        ///< N^(-1/3)
inline constexpr std::uint64_t kGlassSeed = 0x5EC0C1A57D7ull; ///< ecosystem_explore G1: best of 2048 seeds
inline constexpr double kEdgeWindowG = 6.0;       ///< edge window in critical units (g_a = 16 (2 - lambda_a) <= 6)
inline constexpr int kMaxEdgeModes = 8;

inline std::uint64_t splitmix64 (std::uint64_t& s) noexcept
{
    std::uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

/// Integer couplings J_ij in {-1, 0, +1} (row-major, symmetric, zero diagonal).
inline void makeCouplings (std::uint64_t seed, std::array<std::int8_t, kSpins * kSpins>& J) noexcept
{
    std::uint64_t s = seed;
    J.fill (0);
    for (int i = 0; i < kSpins; ++i)
        for (int j = i + 1; j < kSpins; ++j)
        {
            const std::int8_t v = (splitmix64 (s) >> 63) != 0 ? std::int8_t (1) : std::int8_t (-1);
            J[std::size_t (i * kSpins + j)] = v;
            J[std::size_t (j * kSpins + i)] = v;
        }
}

/// Cyclic Jacobi eigen-decomposition of a symmetric matrix (double, deterministic sweep order). Eigenvalues sorted
/// descending; vecs[a * n + i] = component i of eigenvector a (unit norm, sign fixed so that sum_i u_ai >= 0).
template <int n>
void symmetricEigen (const std::array<double, n * n>& in, std::array<double, n>& vals, std::array<double, n * n>& vecs) noexcept
{
    std::array<double, n * n> A = in, V {};
    for (int i = 0; i < n; ++i)
        V[std::size_t (i * n + i)] = 1.0;
    for (int sweep = 0; sweep < 60; ++sweep)
    {
        double off = 0.0;
        for (int p = 0; p < n; ++p)
            for (int q = p + 1; q < n; ++q)
                off += A[std::size_t (p * n + q)] * A[std::size_t (p * n + q)];
        if (off < 1.0e-26)
            break;
        for (int p = 0; p < n; ++p)
            for (int q = p + 1; q < n; ++q)
            {
                const double apq = A[std::size_t (p * n + q)];
                if (std::abs (apq) < 1.0e-300)
                    continue;
                const double app = A[std::size_t (p * n + p)], aqq = A[std::size_t (q * n + q)];
                const double theta = (aqq - app) / (2.0 * apq);
                const double t = (theta >= 0.0 ? 1.0 : -1.0) / (std::abs (theta) + std::sqrt (theta * theta + 1.0));
                const double c = 1.0 / std::sqrt (t * t + 1.0), s = t * c;
                for (int k = 0; k < n; ++k)
                {
                    const double akp = A[std::size_t (k * n + p)], akq = A[std::size_t (k * n + q)];
                    A[std::size_t (k * n + p)] = c * akp - s * akq;
                    A[std::size_t (k * n + q)] = s * akp + c * akq;
                }
                for (int k = 0; k < n; ++k)
                {
                    const double apk = A[std::size_t (p * n + k)], aqk = A[std::size_t (q * n + k)];
                    A[std::size_t (p * n + k)] = c * apk - s * aqk;
                    A[std::size_t (q * n + k)] = s * apk + c * aqk;
                }
                for (int k = 0; k < n; ++k)
                {
                    const double vkp = V[std::size_t (k * n + p)], vkq = V[std::size_t (k * n + q)];
                    V[std::size_t (k * n + p)] = c * vkp - s * vkq;
                    V[std::size_t (k * n + q)] = s * vkp + c * vkq;
                }
            }
    }
    std::array<int, n> order {};
    for (int i = 0; i < n; ++i)
        order[std::size_t (i)] = i;
    std::sort (order.begin(), order.end(), [&] (int a, int b) { return A[std::size_t (a * n + a)] > A[std::size_t (b * n + b)]; });
    for (int a = 0; a < n; ++a)
    {
        const int c = order[std::size_t (a)];
        vals[std::size_t (a)] = A[std::size_t (c * n + c)];
        double sum = 0.0;
        for (int i = 0; i < n; ++i)
            sum += V[std::size_t (i * n + c)];
        const double sg = sum >= 0.0 ? 1.0 : -1.0;
        for (int i = 0; i < n; ++i)
            vecs[std::size_t (a * n + i)] = sg * V[std::size_t (i * n + c)];
    }
}

/// The fixed glass sample: couplings, spectrum, edge modes. Built once (constructor work, not real time).
struct GlassSample
{
    std::array<std::int8_t, kSpins * kSpins> J {};
    std::array<float, kSpins * kSpins> W {};    ///< J / sqrt(N), row-major (the per-tick matvec)
    std::array<double, kSpins> lambda {};        ///< eigenvalues of W, descending
    std::array<double, kSpins * kSpins> u {};    ///< eigenvectors (row a = mode a)
    std::array<double, kSpins> g {};             ///< critical-units edge gaps T_n (2 - lambda_a)
    int edgeModes = 1;                           ///< modes with g_a <= kEdgeWindowG (at least 1, at most kMaxEdgeModes)
    std::array<double, kSpins> fieldOverlap {};  ///< c_a = <u_a, 1> / sqrt(N) (uniform-field projection)

    explicit GlassSample (std::uint64_t seed = kGlassSeed) noexcept
    {
        makeCouplings (seed, J);
        std::array<double, kSpins * kSpins> Wd {};
        const double inv = 1.0 / std::sqrt (double (kSpins));
        for (std::size_t k = 0; k < J.size(); ++k)
        {
            Wd[k] = double (J[k]) * inv;
            W[k] = float (Wd[k]);
        }
        symmetricEigen<kSpins> (Wd, lambda, u);
        edgeModes = 0;
        for (int a = 0; a < kSpins; ++a)
        {
            g[std::size_t (a)] = kCriticalTime * (2.0 - lambda[std::size_t (a)]);
            double c = 0.0;
            for (int i = 0; i < kSpins; ++i)
                c += u[std::size_t (a * kSpins + i)];
            fieldOverlap[std::size_t (a)] = c * inv;
            if (g[std::size_t (a)] <= kEdgeWindowG && edgeModes < kMaxEdgeModes)
                ++edgeModes;
        }
        edgeModes = std::max (1, edgeModes);
    }
};

/// The soft-spin TAP glass (real-time part). All state is fixed size; step() is allocation-free.
class SpinGlass
{
public:
    explicit SpinGlass (const GlassSample& sampleToUse) noexcept : sample (&sampleToUse)
    {
        for (int a = 0; a < kMaxEdgeModes; ++a)
            for (int i = 0; i < kSpins; ++i)
                edgeVec[std::size_t (a * kSpins + i)] = a < sample->edgeModes ? float (sample->u[std::size_t (a * kSpins + i)]) : 0.0f;
    }

    void reset() noexcept
    {
        m.fill (0.0f);
        x.fill (0.0f);
    }

    /// One tick. `alpha` = 1 - exp(-dt / tau); `field` = uniform field h (all sites), beta = inverse temperature.
    void step (float alpha, float field, float beta) noexcept
    {
        std::array<float, kSpins> u {};
        const float* Wp = sample->W.data();
        for (int i = 0; i < kSpins; ++i)
        {
            float s = 0.0f;
            const float* row = Wp + i * kSpins;
            for (int j = 0; j < kSpins; ++j)
                s += row[j] * m[std::size_t (j)];
            u[std::size_t (i)] = beta * s - beta * beta * m[std::size_t (i)] + beta * field;
        }
        for (int i = 0; i < kSpins; ++i)
        {
            float& mi = m[std::size_t (i)];
            mi += alpha * (std::tanh (u[std::size_t (i)]) - mi);
            if (std::abs (mi) < 1.0e-30f)
                mi = 0.0f;
        }
        updateEdge();
    }

    void updateEdge() noexcept
    {
        for (int a = 0; a < kMaxEdgeModes; ++a)
        {
            float s = 0.0f;
            const float* v = edgeVec.data() + a * kSpins;
            for (int i = 0; i < kSpins; ++i)
                s += v[i] * m[std::size_t (i)];
            x[std::size_t (a)] = float (kCritScale) * s;
        }
    }

    /// Psi = sum over the edge window of x_a^2 (the critical-units edge overlap).
    float psi() const noexcept
    {
        float s = 0.0f;
        for (int a = 0; a < sample->edgeModes; ++a)
            s += x[std::size_t (a)] * x[std::size_t (a)];
        return s;
    }

    /// Edwards-Anderson-type self overlap q = |m|^2 / N.
    float q() const noexcept
    {
        float s = 0.0f;
        for (float v : m)
            s += v * v;
        return s / float (kSpins);
    }

    /// Edge part of the spin field at site i: sum_edge u_ai <u_a, m> (what is "fossilised" there).
    float edgeLocal (int i) const noexcept
    {
        float s = 0.0f;
        for (int a = 0; a < sample->edgeModes; ++a)
            s += edgeVec[std::size_t (a * kSpins + i)] * x[std::size_t (a)] / float (kCritScale);
        return s;
    }

    std::array<float, kSpins> m {};
    std::array<float, kMaxEdgeModes> x {};
    const GlassSample* sample;

private:
    std::array<float, kMaxEdgeModes * kSpins> edgeVec {};
};

} // namespace sousa::ecosystem

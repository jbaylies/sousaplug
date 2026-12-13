// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ECOSYSTEM GLASS, Part A (T-023): the weakly reversible 4-species mass-action organism (Family 149).
//
// Species (one per band): X0 = Sub, X1 = Low-Mid, X2 = Presence, X3 = Air. Complexes and reactions (the findings-doc
// network, used literally):
//
//     C0 = 2 X0 + X1  --R0-->  C1 = 3 X1  --R1-->  C2 = X2 + 2 X3  --R2-->  C3 = 2 X0 + X3  --R3-->  C0
//
//     x' = sum_r k_r x^{y_r} (y'_r - y_r)          (mass action, eq. (1) of the preprint)
//
// Structure (ecosystem_validation E1 recomputes every number):
//  * one directed cycle through all four complexes: weakly reversible, ONE linkage class;
//  * every complex has total degree 3, so each reaction conserves x0 + x1 + x2 + x3 (S = {v : sum v = 0}, dim 3);
//  * deficiency delta = (complexes) 4 - (linkage classes) 1 - dim S 3 = 0.
//    Consequences (Horn-Jackson-Feinberg deficiency-zero theorem; Anderson 2011 for one linkage class): for every
//    FIXED positive rate vector the system is complex balanced, has exactly one positive equilibrium per class and
//    every positive trajectory converges to it. So the findings' "nonlinear limit oscillations" cannot occur in this
//    network at fixed rates: the groove breathing is DRIVEN, by the envelope-modulated rates, and relaxes back along
//    a damped spiral (complex Jacobian eigenvalues, measured in E1).
//  * all rates equal => complex balanced at x = (1, 1, 1, 1), the class of total mass 4 (our only class: we start
//    there and the integrator conserves the sum exactly up to rounding, which is re-projected every tick).
//
// Permanence. Theorem 1 of the Family 149 preprint gives eps_P <= x_i <= 1 / eps_P eventually for FIXED rates; the
// time-varying case k_r(t) in [kMin, kMax] that the audio drive produces is covered for single-linkage-class networks
// by the earlier results the preprint cites (Gopalkrishnan-Miller-Shiu 2014; Boros-Hofbauer 2020: "these permanence
// results also permit rates varying in time within fixed positive bounds"). Here the upper bound is free: x_i <= 4
// by conservation and positivity. The lower bound eps_P is not explicit in any of these proofs; E3 measures it under
// random, greedy-adversarial and audio-driven rate schedules.
//
// Discrete time. The modified Patankar-Euler scheme (Burchard-Deleersnijder-Meister 2003) on the pairwise
// production-destruction form below is unconditionally positive and exactly conservative for ANY step size:
// (I + dt A) x_{n+1} = x_n with A a column-sum-zero M-matrix (non-negative inverse). It is first order; at the
// 1.5 kHz control rate its trajectories track a high-order reference within 1e-3 (E2), and the discrete bound
// x_{n+1,i} >= x_{n,i} / (1 + dt * outRate_i) holds per step.
//
// Pairwise transfers (each reaction moves mass between species at unit weights):
//     R0 (J0 = k0 x0^2 x1):   X0 -> X1  2 J0
//     R1 (J1 = k1 x1^3):      X1 -> X2  1 J1,   X1 -> X3  2 J1
//     R2 (J2 = k2 x2 x3^2):   X2 -> X0  1 J2,   X3 -> X0  1 J2
//     R3 (J3 = k3 x0^2 x3):   X3 -> X1  1 J3        (X0 is a catalyst: 2 X0 on both sides)

#pragma once

#include <array>
#include <cmath>

namespace sousa::ecosystem
{

inline constexpr int kSpecies = 4;
inline constexpr int kReactions = 4;
inline constexpr double kTotalMass = 4.0;

/// Stoichiometry of the complexes, complex[c][species]. Reaction r goes from complex r to complex (r + 1) % 4.
inline constexpr int kComplex[kReactions][kSpecies] = {
    { 2, 1, 0, 0 }, // C0 = 2 X0 + X1
    { 0, 3, 0, 0 }, // C1 = 3 X1
    { 0, 0, 1, 2 }, // C2 = X2 + 2 X3
    { 2, 0, 0, 1 }, // C3 = 2 X0 + X3
};

using State = std::array<double, kSpecies>;
using Rates = std::array<double, kReactions>;

/// Reaction fluxes J_r = k_r x^{y_r}.
inline Rates fluxes (const State& x, const Rates& k) noexcept
{
    return { k[0] * x[0] * x[0] * x[1],
             k[1] * x[1] * x[1] * x[1],
             k[2] * x[2] * x[3] * x[3],
             k[3] * x[0] * x[0] * x[3] };
}

/// Exact mass-action vector field (for references and tests).
inline State field (const State& x, const Rates& k) noexcept
{
    const auto J = fluxes (x, k);
    State f {};
    for (int r = 0; r < kReactions; ++r)
        for (int i = 0; i < kSpecies; ++i)
            f[std::size_t (i)] += J[std::size_t (r)] * double (kComplex[(r + 1) % kReactions][i] - kComplex[r][i]);
    return f;
}

/// One modified Patankar-Euler step of length dt (seconds x rate units). Positive and conservative for any dt > 0 and
/// any positive x, k. `outRate` (optional) receives the per-species destruction rates sum_j T_{i->j} / x_i.
inline void patankarStep (State& x, const Rates& k, double dt, State* outRate = nullptr) noexcept
{
    const auto J = fluxes (x, k);
    // T[i][j] = transfer flux from species i to species j (pairwise production-destruction form).
    double T[kSpecies][kSpecies] = {};
    T[0][1] = 2.0 * J[0];
    T[1][2] = J[1];
    T[1][3] = 2.0 * J[1];
    T[2][0] = J[2];
    T[3][0] = J[2];
    T[3][1] = J[3];

    // M = I + dt A:  M_ii = 1 + dt sum_j T_ij / x_i,  M_ji = -dt T_ij / x_i  (column sums 1: conservation).
    double M[kSpecies][kSpecies];
    for (int i = 0; i < kSpecies; ++i)
    {
        double out = 0.0;
        for (int j = 0; j < kSpecies; ++j)
            out += T[i][j];
        const double inv = 1.0 / x[std::size_t (i)];
        if (outRate != nullptr)
            (*outRate)[std::size_t (i)] = out * inv;
        for (int j = 0; j < kSpecies; ++j)
            M[j][i] = (i == j) ? 1.0 + dt * out * inv : -dt * T[i][j] * inv;
    }

    // Gaussian elimination without pivoting: M is a column diagonally dominant M-matrix, so every pivot is >= 1 and
    // every Schur complement stays an M-matrix (the solution is the non-negative M^-1 x_n).
    double b[kSpecies] = { x[0], x[1], x[2], x[3] };
    for (int c = 0; c < kSpecies; ++c)
    {
        const double piv = 1.0 / M[c][c];
        for (int r = c + 1; r < kSpecies; ++r)
        {
            const double f = M[r][c] * piv;
            if (f == 0.0)
                continue;
            for (int q = c; q < kSpecies; ++q)
                M[r][q] -= f * M[c][q];
            b[r] -= f * b[c];
        }
    }
    for (int c = kSpecies - 1; c >= 0; --c)
    {
        double s = b[c];
        for (int q = c + 1; q < kSpecies; ++q)
            s -= M[c][q] * b[q];
        b[c] = s / M[c][c];
    }

    // Exact conservation is a property of the scheme; rounding (~1e-16 per step) is removed by a positive rescale.
    double sum = 0.0;
    for (int i = 0; i < kSpecies; ++i)
        sum += b[i];
    const double scale = kTotalMass / sum;
    for (int i = 0; i < kSpecies; ++i)
        x[std::size_t (i)] = b[i] * scale;
}

} // namespace sousa::ecosystem

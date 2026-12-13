// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SALEM FRACTALIZER algebraic landmarks, detent magnet and the reciprocal-quartic reading of beta (T-017).
//
// 1. Quartic Salem numbers in (1, 2): EXACTLY TWO. For P(x) = x^4 - a x^3 + b x^2 - a x + 1 put y = x + 1/x, so
//    P(x) / x^2 = y^2 - a y + (b - 2). A Salem root beta in (1, 2) needs y1 = beta + 1/beta in (2, 2.5) and the other
//    root y2 = a - y1 in (-2, 2) (the unit-circle pair e^{+-i theta}, 2 cos theta = y2). Hence a in {1, 2, 3, 4}, and
//    the discriminant a^2 - 4b + 8 = (2 y1 - a)^2 must lie in ((4 - a)^2, (5 - a)^2) and not be a square:
//        a = 1: 9 - 4b in (9, 16)  -> b = -1 (13)    beta1 = 1.7220838057  (x^4 -  x^3 - x^2 -  x + 1)
//        a = 2: 12 - 4b in (4, 9)  -> b =  1 (8)     beta2 = 1.8832035059  (x^4 - 2x^3 + x^2 - 2x + 1)
//        a = 3: 17 - 4b in (1, 4)  -> none (17 - 4b = 1 mod 4)
//        a = 4: 24 - 4b in (0, 1)  -> none
//    These are the two parameters of Family 153's Corollary (salem.tex, sal:examples); the findings doc's "etc." is
//    empty. (Its formula cos theta = (1 - beta - 1/beta) / 2 is the a = 1 case only; beta2 needs a = 2.)
//
// 2. The other landmarks are what the T-017 measurements showed actually CRYSTALLISE the Galois choir (the
//    beta-geometric chord F beta^k, k = -2..2, intermodulated by the fold): the rank of the lattice of combination
//    tones drops to the algebraic degree of beta, so rationals (rank 1: one harmonic series) and quadratic / cubic
//    numbers lock hardest; the degree-4 Salem detents lock only from rank 5 to rank 4. They are marked so the UI can
//    say so honestly.
//
// 3. The reciprocal-quartic reading (for the constellation display and the stereo Spread phase): every beta in
//    (1, 2] is the large root of x^4 - a x^3 + b x^2 - a x + 1 with y1 = beta + 1/beta, a(beta) = 1 below beta1,
//    2 above beta2, linear in between, and b(beta) = 2 + y1 (a - y1). Its other roots are 1/beta and e^{+-i theta},
//    cos theta = (a - y1) / 2. (a, b) is an integer point -- the polynomial is Salem -- exactly at beta1 and beta2.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace sousa::salem
{

enum class LandmarkClass : std::uint8_t
{
    rational = 0,  ///< just interval p/q: the folded choir is one harmonic series
    quadratic = 1, ///< quadratic irrational that is not Pisot (sqrt 2, sqrt 3)
    pisot = 2,     ///< Pisot number (Erdos 1939: singular Bernoulli convolution)
    salem4 = 3,    ///< degree-4 Salem number: Family 153 (singular, proven October 2026)
    salemHigh = 4  ///< Salem number of higher degree (singularity open)
};

struct Landmark
{
    double beta;
    LandmarkClass kind;
    const char* name;       ///< short UI label
    const char* polynomial; ///< minimal polynomial (or ratio)
    int degree;
    std::array<int, 11> coeffs; ///< minimal polynomial, highest power first (degree + 1 used), integer
};

namespace detail
{
    /// Newton iteration on an integer polynomial (constexpr: no <cmath>).
    constexpr double newtonRoot (const std::array<int, 11>& c, int degree, double x)
    {
        for (int it = 0; it < 100; ++it)
        {
            double p = 0.0, dp = 0.0;
            for (int i = 0; i <= degree; ++i)
            {
                dp = dp * x + p;
                p = p * x + double (c[std::size_t (i)]);
            }
            const double step = p / dp;
            x -= step;
            if (step < 1e-17 && step > -1e-17)
                break;
        }
        return x;
    }

    constexpr Landmark algebraic (LandmarkClass k, const char* name, const char* poly, int degree, std::array<int, 11> c, double guess)
    {
        return { newtonRoot (c, degree, guess), k, name, poly, degree, c };
    }

    constexpr Landmark ratio (int p, int q, const char* name, const char* text)
    {
        return { double (p) / double (q), LandmarkClass::rational, name, text, 1, { q, -p } };
    }
} // namespace detail

// clang-format off
inline constexpr std::array<Landmark, 15> kLandmarks { {
    detail::algebraic (LandmarkClass::salemHigh, "Lehmer",      "x^10+x^9-x^7-x^6-x^5-x^4-x^3+x+1", 10, { 1, 1, 0, -1, -1, -1, -1, -1, 0, 1, 1 }, 1.17628),
    detail::ratio (6, 5, "6:5", "6/5 minor third"),
    detail::ratio (5, 4, "5:4", "5/4 major third"),
    detail::algebraic (LandmarkClass::pisot,     "Plastic",     "x^3-x-1",          3, { 1, 0, -1, -1 },        1.3247),
    detail::ratio (4, 3, "4:3", "4/3 fourth"),
    detail::algebraic (LandmarkClass::quadratic, "Sqrt 2",      "x^2-2",            2, { 1, 0, -2 },            1.4142),
    detail::algebraic (LandmarkClass::pisot,     "Supergolden", "x^3-x^2-1",        3, { 1, -1, 0, -1 },        1.4656),
    detail::ratio (3, 2, "3:2", "3/2 fifth"),
    detail::algebraic (LandmarkClass::pisot,     "Golden",      "x^2-x-1",          2, { 1, -1, -1 },           1.6180),
    detail::ratio (5, 3, "5:3", "5/3 major sixth"),
    detail::algebraic (LandmarkClass::salem4,    "Salem I",     "x^4-x^3-x^2-x+1",  4, { 1, -1, -1, -1, 1 },    1.7221),
    detail::algebraic (LandmarkClass::quadratic, "Sqrt 3",      "x^2-3",            2, { 1, 0, -3 },            1.7321),
    detail::algebraic (LandmarkClass::pisot,     "Tribonacci",  "x^3-x^2-x-1",      3, { 1, -1, -1, -1 },       1.8393),
    detail::algebraic (LandmarkClass::salem4,    "Salem II",    "x^4-2x^3+x^2-2x+1", 4, { 1, -2, 1, -2, 1 },    1.8832),
    detail::ratio (2, 1, "2:1", "2/1 octave"),
} };
// clang-format on

inline constexpr int kNumLandmarks = int (kLandmarks.size());
inline constexpr double kSalem1 = kLandmarks[10].beta; ///< 1.7220838057...
inline constexpr double kSalem2 = kLandmarks[13].beta; ///< 1.8832035059...

/// Detent capture radius in beta: 0.006, or 45 % of the gap to the nearest other landmark if that is smaller.
inline constexpr double kCaptureRadius = 0.006;
/// At Detent 100 % the inner 60 % of the capture window maps exactly onto the landmark.
inline constexpr double kDeadZoneShare = 0.6;

inline double captureRadius (int i) noexcept
{
    double gap = 1.0;
    if (i > 0)
        gap = std::min (gap, kLandmarks[std::size_t (i)].beta - kLandmarks[std::size_t (i - 1)].beta);
    if (i + 1 < kNumLandmarks)
        gap = std::min (gap, kLandmarks[std::size_t (i + 1)].beta - kLandmarks[std::size_t (i)].beta);
    return std::min (kCaptureRadius, 0.45 * gap);
}

inline int nearestLandmark (double beta) noexcept
{
    int best = 0;
    for (int i = 1; i < kNumLandmarks; ++i)
        if (std::abs (kLandmarks[std::size_t (i)].beta - beta) < std::abs (kLandmarks[std::size_t (best)].beta - beta))
            best = i;
    return best;
}

/// Magnetic detent: continuous, monotone, identity at strength 0 and outside every capture window. Inside a window
/// of radius r, offsets |d| <= kDeadZoneShare * strength * r land exactly on the landmark; the rest is stretched
/// linearly back to the window edge.
inline double applyDetent (double beta, double strength) noexcept
{
    if (! (strength > 0.0))
        return beta;
    const int i = nearestLandmark (beta);
    const double l = kLandmarks[std::size_t (i)].beta;
    const double r = captureRadius (i);
    const double d = beta - l;
    const double ad = std::abs (d);
    if (ad >= r)
        return beta;
    const double dead = kDeadZoneShare * std::min (strength, 1.0) * r;
    if (ad <= dead)
        return l;
    const double mapped = (ad - dead) * r / (r - dead);
    return l + (d < 0.0 ? -mapped : mapped);
}

/// The reciprocal-quartic reading of beta (see header, item 3).
struct Quartic
{
    double a = 1.0, b = -1.0;   ///< x^4 - a x^3 + b x^2 - a x + 1
    double y1 = 2.0;            ///< beta + 1/beta
    double cosTheta = -0.5, theta = 2.0; ///< unit-circle conjugates e^{+-i theta}
    double residual = 0.0;      ///< |a - round a| + |b - round b|: 0 <=> integer polynomial (Salem at beta1 / beta2)
};

inline Quartic reciprocalQuartic (double beta) noexcept
{
    Quartic q;
    q.y1 = beta + 1.0 / beta;
    q.a = beta <= kSalem1 ? 1.0 : (beta >= kSalem2 ? 2.0 : 1.0 + (beta - kSalem1) / (kSalem2 - kSalem1));
    q.b = 2.0 + q.y1 * (q.a - q.y1);
    q.cosTheta = std::fmax (-1.0, std::fmin (1.0, 0.5 * (q.a - q.y1)));
    q.theta = std::acos (q.cosTheta);
    q.residual = std::abs (q.a - std::round (q.a)) + std::abs (q.b - std::round (q.b));
    return q;
}

/// Galois choir: voice k (k = -2..2) sings at Root * beta^k.
inline constexpr int kVoices = 5;
inline constexpr int kVoiceExponent0 = -2;

} // namespace sousa::salem

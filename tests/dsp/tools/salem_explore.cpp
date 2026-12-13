// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-017 research tool (not a test): tests the findings-doc SALEM FRACTALIZER claims numerically.
//
//   clang++ -std=c++20 -O2 -I. tests/dsp/tools/salem_explore.cpp -o /tmp/salem_explore && /tmp/salem_explore [A B C D]
//   (Clang / GCC only: the exact Z[beta] orbit uses __int128. Not registered in CMake; results in the T-017 report.)
//
//   A  Catalogue: every x^4 - a x^3 + b x^2 - a x + 1 with a Salem root in (1, 2) (exhaustive over the only
//      possible a, b), conjugates, cos(theta), trace identity, beta-expansion of 1 (exact, in Z[beta]).
//   B  Fourier transform of the Bernoulli convolution |nu^(xi)| = prod_j |cos(pi xi beta^-j)|:
//        B1 at audio-scale fold depths xi in [0.5, 16] across beta (smooth, or a feature at the detents?)
//        B2 at the paper's multipliers xi = A_k beta^n (k with ||k theta / pi|| small), Salem vs neighbours.
//   C  The literal findings-doc engine (sign encoder -> beta^-1 accumulator + unit-circle resonator -> sin fold)
//      rendered at 192 kHz across a dense beta grid: spectral flatness / peakiness vs beta near the detents.
//   D  Partial-lattice rank: 1-bit fold of a 5-voice beta-geometric chord, line count + beating vs beta.

#include "tests/dsp/dsp_test_util.h"

#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

using sousa::test::SectionFilter;
using cd = std::complex<double>;
constexpr double kPi = std::numbers::pi;

namespace
{
/// Largest real root > 1 of x^4 - a x^3 + b x^2 - a x + 1 via y = x + 1/x.
bool salemRoot (int a, int b, double& beta, double& cosTheta)
{
    const double D = double (a) * a - 4.0 * (b - 2.0);
    if (D <= 0.0)
        return false;
    const double y1 = 0.5 * (a + std::sqrt (D)), y2 = 0.5 * (a - std::sqrt (D));
    if (! (y1 > 2.0 && y2 > -2.0 && y2 < 2.0))
        return false;
    beta = 0.5 * (y1 + std::sqrt (y1 * y1 - 4.0));
    cosTheta = 0.5 * y2;
    return true;
}

double nuHat (double xi, double beta, int terms = 400)
{
    double p = 1.0, s = 1.0;
    for (int j = 0; j < terms; ++j)
    {
        p *= std::cos (kPi * xi * s);
        s /= beta;
        if (xi * s < 1e-9)
            break;
    }
    return std::abs (p);
}

// ---- exact arithmetic in Z[beta] / Q(beta) with minimal polynomial x^4 = a x^3 - b x^2 + a x - 1 -------------
using I128 = __int128;
struct Zb
{
    std::array<I128, 4> c {}; // c0 + c1 b + c2 b^2 + c3 b^3
};

Zb mulBeta (const Zb& x, int a, int b)
{
    // x * beta: shift, reduce beta^4
    Zb r;
    const I128 top = x.c[3];
    r.c[3] = x.c[2] + top * a;
    r.c[2] = x.c[1] - top * b;
    r.c[1] = x.c[0] + top * a;
    r.c[0] = -top;
    return r;
}

long double evalZb (const Zb& x, long double beta)
{
    return (long double) x.c[0] + beta * ((long double) x.c[1] + beta * ((long double) x.c[2] + beta * (long double) x.c[3]));
}

/// Greedy beta-expansion of 1 (digits 0 .. floor(beta) = 1), exact orbit of the beta-transformation in Z[beta].
std::string betaExpansionOfOne (int a, int b, long double beta, int maxSteps, int& pre, int& period)
{
    std::map<std::array<long long, 4>, int> seen;
    Zb x;
    x.c[0] = 1;
    std::string digits;
    pre = period = -1;
    for (int n = 0; n < maxSteps; ++n)
    {
        Zb bx = mulBeta (x, a, b);
        const long double v = evalZb (bx, beta);
        const int d = int (std::floor (v + 1e-15L));
        digits += char ('0' + d);
        bx.c[0] -= d;
        x = bx;
        std::array<long long, 4> key { (long long) x.c[0], (long long) x.c[1], (long long) x.c[2], (long long) x.c[3] };
        if (evalZb (x, beta) < 1e-12L) // finite expansion
        {
            pre = n + 1;
            period = 0;
            return digits;
        }
        if (auto it = seen.find (key); it != seen.end())
        {
            pre = it->second + 1;
            period = n - it->second;
            return digits;
        }
        seen[key] = n;
    }
    return digits;
}

//==============================================================================
void sectionA()
{
    std::printf ("\n== A: quartic Salem numbers in (1, 2) ==\n");
    std::printf ("Exhaustive: beta < 2 <=> y1 = beta + 1/beta < 2.5, y2 = a - y1 in (-2, 2) => a in {1..4}; scan a in [-8, 8], b in [-20, 20]\n");
    for (int a = -8; a <= 8; ++a)
        for (int b = -20; b <= 20; ++b)
        {
            double beta, c;
            if (! salemRoot (a, b, beta, c) || beta >= 2.0)
                continue;
            const int D = a * a - 4 * (b - 2);
            const int s = int (std::lround (std::sqrt (double (D))));
            const bool reducible = s * s == D;
            std::printf ("  a=%d b=%d  beta=%.10f  1/beta=%.10f  cos(theta)=%.10f  theta/pi=%.8f  disc=%d%s\n", a, b, beta, 1.0 / beta, c,
                         std::acos (c) / kPi, D, reducible ? " (REDUCIBLE: not Salem)" : "");
            // residual check of the polynomial, the trace identity tr(beta^n) integer, findings-doc cos formula
            const double P = std::pow (beta, 4) - a * std::pow (beta, 3) + b * beta * beta - a * beta + 1.0;
            const double th = std::acos (c);
            double maxTraceErr = 0.0;
            for (int n = 1; n <= 30; ++n)
            {
                const double T = std::pow (beta, n) + std::pow (beta, -n) + 2.0 * std::cos (n * th);
                maxTraceErr = std::max (maxTraceErr, std::abs (T - std::round (T)) / std::max (1.0, std::abs (T)) );
            }
            std::printf ("     P(beta)=%.2e  max rel |tr(beta^n) - round| n<=30: %.2e   findings-doc cos = (1 - y1)/2 = %.6f (%s)\n", P, maxTraceErr,
                         0.5 * (1.0 - beta - 1.0 / beta), a == 1 ? "correct for a=1" : "WRONG for this a");
            int pre, per;
            const auto digits = betaExpansionOfOne (a, b, (long double) beta, 400, pre, per);
            std::printf ("     beta-expansion of 1: %s  (pre-period %d, period %d)%s\n", digits.substr (0, 60).c_str(), pre, per,
                         per > 0 ? "  => Parry number (Boyd 1989)" : "");
            std::printf ("     interval: %.2f semitones\n", 12.0 * std::log2 (beta));
        }

    // Landmarks for comparison
    std::printf ("\n  Pisot / reference landmarks in (1, 2) (not Family 153):\n");
    struct L
    {
        const char* name;
        std::vector<double> poly; // highest first
    };
    const L ls[] = { { "plastic x^3-x-1", { 1, 0, -1, -1 } }, { "x^4-x^3-1", { 1, -1, 0, 0, -1 } }, { "supergolden x^3-x^2-1", { 1, -1, 0, -1 } },
                     { "golden x^2-x-1", { 1, -1, -1 } }, { "x^3-2x^2+x-1", { 1, -2, 1, -1 } }, { "tribonacci x^3-x^2-x-1", { 1, -1, -1, -1 } },
                     { "tetranacci", { 1, -1, -1, -1, -1 } }, { "Lehmer (Salem deg 10)", { 1, 1, 0, -1, -1, -1, -1, -1, 0, 1, 1 } } };
    for (const auto& l : ls)
    {
        double lo = 1.0001, hi = 2.0;
        auto f = [&] (double x) { double v = 0; for (double c : l.poly) v = v * x + c; return v; };
        // bisection for the largest root in (1, 2)
        double best = 0;
        for (int k = 0; k < 2000; ++k)
        {
            const double x0 = lo + (hi - lo) * k / 2000.0, x1 = lo + (hi - lo) * (k + 1) / 2000.0;
            if (f (x0) * f (x1) <= 0)
            {
                double u = x0, v = x1;
                for (int it = 0; it < 80; ++it)
                {
                    const double m = 0.5 * (u + v);
                    (f (u) * f (m) <= 0 ? v : u) = m;
                }
                best = 0.5 * (u + v);
            }
        }
        std::printf ("    %-26s beta=%.7f (%.2f st)\n", l.name, best, 12.0 * std::log2 (best));
    }
}

void sectionB()
{
    std::printf ("\n== B1: |nu^(xi)| at audio-scale fold depths, around the detents ==\n");
    const double b1 = 1.7220838057390, b2 = 1.8832035059135;
    for (double centre : { b1, b2 })
    {
        std::printf ("  centre %.7f\n    xi    ", centre);
        const double offs[] = { -0.02, -0.005, -0.001, 0.0, 0.001, 0.005, 0.02 };
        for (double o : offs)
            std::printf ("  %+8.3f", o);
        std::printf ("\n");
        for (double xi : { 0.5, 1.0, 2.0, 4.0, 8.0, 16.0 })
        {
            std::printf ("    %5.1f ", xi);
            for (double o : offs)
                std::printf ("  %8.5f", nuHat (xi, centre + o));
            std::printf ("\n");
        }
        // smoothness: max over xi in [0.5, 16] of |d/dbeta| via finite differences vs at the detent
        double maxJump = 0.0;
        for (double xi = 0.5; xi <= 16.0; xi += 0.01)
        {
            const double h = 1e-5;
            const double l = nuHat (xi, centre - h), m = nuHat (xi, centre), r = nuHat (xi, centre + h);
            maxJump = std::max (maxJump, std::abs (m - 0.5 * (l + r)));
        }
        std::printf ("    max second difference at the detent (h=1e-5, xi<=16): %.2e  (smooth if ~1e-9)\n", maxJump);
    }

    std::printf ("\n== B2: the paper's mechanism, xi = A_k beta^n with A_k = beta^k - beta^-k ==\n");
    for (double centre : { b1, b2 })
    {
        const double y1 = centre + 1.0 / centre;
        const int a = centre < 1.8 ? 1 : 2;
        const double th = std::acos (0.5 * (a - y1));
        int bestK = 1;
        for (int k = 1; k <= 40; ++k)
            if (std::abs (std::sin (k * th)) < std::abs (std::sin (bestK * th)) && k > 3)
                bestK = k;
        std::printf ("  beta=%.7f  k=%d  |z^k - z^-k| = %.4f  A_k = %.1f\n", centre, bestK, 2 * std::abs (std::sin (bestK * th)),
                     std::pow (centre, bestK) - std::pow (centre, -bestK));
        std::printf ("    n   xi            |nu^| Salem    nbr -1e-3   nbr +1e-3   generic 1.7000/1.8600\n");
        for (int n = 0; n <= 30; n += 5)
        {
            auto at = [&] (double be) { return nuHat ((std::pow (be, bestK) - std::pow (be, -bestK)) * std::pow (be, n), be); };
            std::printf ("    %2d  %12.4g  %10.3e  %10.3e  %10.3e  %10.3e\n", n, (std::pow (centre, bestK) - std::pow (centre, -bestK)) * std::pow (centre, n),
                         at (centre), at (centre - 1e-3), at (centre + 1e-3), at (centre < 1.8 ? 1.7 : 1.86));
        }
    }
}

//==============================================================================
// C: the literal findings-doc engine.
struct Feat
{
    double flatness, peakiness, rmsOut;
};

Feat literalEngine (double beta, int a, bool sineInput, double A = 1.0, double g = 0.5, double rdamp = 0.999)
{
    const double fs = 192000.0;
    const int N = 1 << 17;
    const double lambda = 1.0 / beta;
    const double y1 = beta + 1.0 / beta;
    const double c = std::clamp (0.5 * (a - y1), -1.0, 1.0);
    const double th = std::acos (c);
    const cd rot = std::polar (rdamp, th);
    std::mt19937 rng (7);
    std::normal_distribution<double> nd (0.0, 0.3);
    double e = 0.0, yr = 0.0, lp = 0.0;
    cd w = 0.0;
    std::vector<cd> buf (N);
    const double eta = 1.0;
    for (int n = 0; n < N + 4096; ++n)
    {
        double x;
        if (sineInput)
            x = 0.5 * std::sin (2 * kPi * 220.0 * n / fs);
        else
        {
            lp += 0.05 * (nd (rng) - lp);
            x = 3.0 * lp;
        }
        const double v = x - eta * e;
        const double eps = v >= 0 ? 1.0 : -1.0;
        e = eps - v;
        yr = lambda * yr + eps;
        w = rot * w + eps;
        const double out = std::sin (kPi * A * (yr + 2.0 * g * w.real()));
        if (n >= 4096)
            buf[std::size_t (n - 4096)] = out * sousa::test::blackmanHarris (std::size_t (n - 4096), std::size_t (N));
    }
    sousa::test::fft (buf);
    // 20 Hz .. 20 kHz band features
    const int k0 = int (20.0 * N / fs), k1 = int (20000.0 * N / fs);
    double sumLog = 0, sum = 0, mx = 0, tot = 0;
    for (int k = k0; k <= k1; ++k)
    {
        const double p = std::norm (buf[std::size_t (k)]) + 1e-30;
        sumLog += std::log (p);
        sum += p;
        mx = std::max (mx, p);
    }
    for (int k = 0; k < N / 2; ++k)
        tot += std::norm (buf[std::size_t (k)]);
    const int M = k1 - k0 + 1;
    return { std::exp (sumLog / M) / (sum / M), 10 * std::log10 (mx / (sum / M)), std::sqrt (tot) };
}

void sectionC()
{
    std::printf ("\n== C: literal findings-doc engine, features vs beta (20 Hz-20 kHz band of the 192 kHz output) ==\n");
    const double b1 = 1.7220838057390, b2 = 1.8832035059135;
    for (int inputKind = 0; inputKind < 2; ++inputKind)
        for (double centre : { b1, b2 })
        {
            const int a = centre < 1.8 ? 1 : 2;
            std::printf ("  %s input, centre %.7f (a=%d)\n    offset    flatness   peak/mean dB\n", inputKind ? "sine 220 Hz" : "lowpassed noise", centre, a);
            std::vector<double> fl;
            for (double o : { -0.03, -0.01, -0.003, -0.001, -0.0003, 0.0, 0.0003, 0.001, 0.003, 0.01, 0.03 })
            {
                const auto f = literalEngine (centre + o, a, inputKind == 1);
                std::printf ("    %+8.4f  %8.5f   %7.2f\n", o, f.flatness, f.peakiness);
            }
        }
    // Dense sweep: is there any outlier at the detents relative to a local fit?
    std::printf ("  dense sweep 1.60..1.95 step 0.0025 (noise input), flatness:\n");
    for (double be = 1.60; be <= 1.9501; be += 0.0025)
    {
        const auto f = literalEngine (be, be < 1.8 ? 1 : 2, false);
        const bool near = std::abs (be - b1) < 0.0013 || std::abs (be - b2) < 0.0013;
        std::printf ("    %.4f %8.5f %7.2f%s\n", be, f.flatness, f.peakiness, near ? "   <- detent" : "");
    }
}

//==============================================================================
// D: 1-bit fold of a 5-voice beta-geometric chord F beta^k, k=-2..2. Distinct spectral lines and beating.
struct Lattice
{
    int lines;
    double beatDepth;
};

Lattice chordFold (double beta, double F = 220.0, bool hard = true)
{
    const double fs = 48000.0;
    const int N = 1 << 18; // 5.5 s, 0.18 Hz bins
    std::vector<cd> buf (N);
    std::vector<double> sig (N);
    const double ph0[5] = { 0.1, 0.7, 1.9, 2.6, 4.0 };
    for (int n = 0; n < N; ++n)
    {
        double s = 0.0;
        for (int k = -2; k <= 2; ++k)
            s += std::sin (2 * kPi * F * std::pow (beta, k) * n / fs + ph0[k + 2]);
        const double o = hard ? (s >= 0 ? 1.0 : -1.0) : std::sin (kPi * 0.8 * s);
        sig[std::size_t (n)] = o;
        buf[std::size_t (n)] = o * sousa::test::blackmanHarris (std::size_t (n), std::size_t (N));
    }
    sousa::test::fft (buf);
    std::vector<double> p (N / 2);
    double mx = 0;
    for (int k = 0; k < N / 2; ++k)
        mx = std::max (mx, p[std::size_t (k)] = std::norm (buf[std::size_t (k)]));
    int lines = 0;
    const int k0 = int (20.0 * N / fs), k1 = int (4000.0 * N / fs);
    for (int k = k0; k <= k1; ++k)
        if (p[std::size_t (k)] > mx * 1e-4 && p[std::size_t (k)] > p[std::size_t (k - 1)] && p[std::size_t (k)] >= p[std::size_t (k + 1)])
            ++lines; // peaks within 40 dB of the strongest
    // beating: fluctuation of 50 ms RMS frames (std / mean)
    const int fr = int (0.05 * fs);
    double m = 0, m2 = 0;
    int cnt = 0;
    for (int s = 0; s + fr <= N; s += fr)
    {
        double e = 0;
        // band-limit crudely: one-pole lowpass at 2 kHz to remove the fast sign transitions' dominance
        double lp = 0;
        for (int i = 0; i < fr; ++i)
        {
            lp += 0.23 * (sig[std::size_t (s + i)] - lp);
            e += lp * lp;
        }
        e = std::sqrt (e / fr);
        m += e;
        m2 += e * e;
        ++cnt;
    }
    m /= cnt;
    return { lines, std::sqrt (std::max (0.0, m2 / cnt - m * m)) / m };
}

void sectionD()
{
    std::printf ("\n== D: 1-bit fold of the 5-voice chord F beta^k (k=-2..2, F=220 Hz): lines within 40 dB (20 Hz-4 kHz), beat depth ==\n");
    const double b1 = 1.7220838057390, b2 = 1.8832035059135, phi = 1.6180339887499;
    struct P
    {
        const char* n;
        double b;
    };
    const P ps[] = { { "3/2 (rational)", 1.5 },     { "phi (Pisot)", phi },       { "phi+0.002", phi + 0.002 },
                     { "beta1 (Salem-4)", b1 },      { "beta1+0.0005", b1 + 0.0005 }, { "beta1+0.002", b1 + 0.002 },
                     { "beta1+0.01", b1 + 0.01 },    { "1.7000 generic", 1.70 },    { "beta2 (Salem-4)", b2 },
                     { "beta2+0.002", b2 + 0.002 },  { "beta2+0.01", b2 + 0.01 },   { "1.8600 generic", 1.86 } };
    for (const auto& p : ps)
    {
        const auto h = chordFold (p.b, 220.0, true);
        const auto s = chordFold (p.b, 220.0, false);
        std::printf ("  %-18s %.7f  hard: %5d lines  beat %.4f   sin-fold: %5d lines  beat %.4f\n", p.n, p.b, h.lines, h.beatDepth, s.lines, s.beatDepth);
    }
}
} // namespace

int main (int argc, char** argv)
{
    SectionFilter run { argc, argv };
    if (run ("A"))
        sectionA();
    if (run ("B"))
        sectionB();
    if (run ("C"))
        sectionC();
    if (run ("D"))
        sectionD();
    return 0;
}

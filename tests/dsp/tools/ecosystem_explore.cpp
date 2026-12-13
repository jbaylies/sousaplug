// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-023 exploration (not a test): the design measurements behind ECOSYSTEM GLASS constants.
//   G1  glass seed scan: lambda_1 < 2, g_1 = 16 (2 - lambda_1), uniform-field overlap c_1^2 of the slowest mode
//   N1  network linearisation at x = 1 (all rates equal): Jacobian eigenvalues -> breathing frequency / Q per kappa
//   G2  glass hold experiment: Psi after holds of s seconds, relaxation after release (tau sweep)
//
//   clang++ -std=c++20 -O2 -I. tests/dsp/tools/ecosystem_explore.cpp -o /tmp/ecosystem_explore && /tmp/ecosystem_explore G1

#include "plugins/ecosystem_glass/dsp/ecosystem_engine.h"

#include <complex>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace sousa::ecosystem;

namespace
{
float gMetab = -1.0f, gDepth = -1.0f; // B1 overrides (argv 3, 4)

void g1 (int seeds)
{
    std::printf ("G1 seed scan (%d seeds)\n", seeds);
    int below = 0;
    double bestScore = -1.0;
    std::uint64_t best = 0;
    std::vector<double> g1s;
    for (int s = 0; s < seeds; ++s)
    {
        auto gs = std::make_unique<GlassSample> (std::uint64_t (0x5EC0C1A5500ull + std::uint64_t (s)));
        g1s.push_back (gs->g[0]);
        if (gs->lambda[0] >= 2.0)
            continue;
        ++below;
        const double c1 = gs->fieldOverlap[0];
        // ordinary edge (g1 in [0.6, 2.5]), slowest mode well separated (g2 >= g1 + 1.5), strong uniform overlap
        if (gs->g[0] < 0.6 || gs->g[0] > 2.5 || gs->g[1] < gs->g[0] + 1.5)
            continue;
        const double score = c1 * c1;
        if (score > bestScore)
        {
            bestScore = score;
            best = 0x5EC0C1A5500ull + std::uint64_t (s);
        }
    }
    std::sort (g1s.begin(), g1s.end());
    std::printf ("  lambda1 < 2 in %d / %d;  g1 quartiles %.3f %.3f %.3f\n", below, seeds, g1s[g1s.size() / 4], g1s[g1s.size() / 2],
                 g1s[3 * g1s.size() / 4]);
    auto gs = std::make_unique<GlassSample> (best);
    std::printf ("  best seed 0x%llx  c1^2 = %.4f  lambda1 = %.5f\n", (unsigned long long) best, bestScore, gs->lambda[0]);
    for (int a = 0; a < 8; ++a)
        std::printf ("    a=%d lambda=%.5f g=%.3f c^2=%.4f\n", a, gs->lambda[std::size_t (a)], gs->g[std::size_t (a)],
                     gs->fieldOverlap[std::size_t (a)] * gs->fieldOverlap[std::size_t (a)]);
    std::printf ("  edge modes (g <= %.1f): %d\n", kEdgeWindowG, gs->edgeModes);
}

void n1()
{
    std::printf ("N1 Jacobian at x = 1, k = 1\n");
    State x { 1, 1, 1, 1 };
    Rates k { 1, 1, 1, 1 };
    double Jm[4][4];
    for (int j = 0; j < 4; ++j)
    {
        State xp = x, xm = x;
        xp[std::size_t (j)] += 1e-6;
        xm[std::size_t (j)] -= 1e-6;
        const auto fp = field (xp, k), fm = field (xm, k);
        for (int i = 0; i < 4; ++i)
            Jm[i][j] = (fp[std::size_t (i)] - fm[std::size_t (i)]) / 2e-6;
    }
    for (int i = 0; i < 4; ++i)
        std::printf ("  [% .3f % .3f % .3f % .3f]\n", Jm[i][0], Jm[i][1], Jm[i][2], Jm[i][3]);
    // characteristic polynomial (Faddeev-LeVerrier) and Durand-Kerner roots
    double c[5];
    c[4] = 1.0;
    double Mk[4][4] = {}, AM[4][4];
    for (int k2 = 1; k2 <= 4; ++k2)
    {
        // M_k = A M_{k-1} + c_{n-k+1} I
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
            {
                double s = 0.0;
                for (int q = 0; q < 4; ++q)
                    s += Jm[i][q] * Mk[q][j];
                AM[i][j] = s;
            }
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                Mk[i][j] = AM[i][j] + (i == j ? c[4 - k2 + 1] : 0.0);
        double tr = 0.0;
        for (int i = 0; i < 4; ++i)
        {
            double s = 0.0;
            for (int q = 0; q < 4; ++q)
                s += Jm[i][q] * Mk[q][i];
            tr += s;
        }
        c[4 - k2] = -tr / k2;
    }
    std::complex<double> r[4] = { { 0.4, 0.9 }, { -0.3, 0.5 }, { 0.7, -0.2 }, { -1.1, -0.6 } };
    for (int it = 0; it < 500; ++it)
        for (int i = 0; i < 4; ++i)
        {
            std::complex<double> p = 1.0;
            for (int d = 3; d >= 0; --d)
                p = p * r[i] + c[d];
            std::complex<double> den = 1.0;
            for (int j = 0; j < 4; ++j)
                if (j != i)
                    den *= r[i] - r[j];
            r[i] -= p / den;
        }
    for (auto& z : r)
        std::printf ("  eig % .4f %+.4fi   (period %.3f /kappa, Q %.2f)\n", z.real(), z.imag(),
                     std::abs (z.imag()) > 1e-9 ? 2 * 3.14159265 / std::abs (z.imag()) : 0.0,
                     std::abs (z.real()) > 1e-9 ? std::abs (z) / (2 * std::abs (z.real())) : 0.0);
}

void g2 (double tau, double H)
{
    auto gs = std::make_unique<GlassSample>();
    SpinGlass glass (*gs);
    const double dt = 32.0 / 48000.0;
    const float a = float (1.0 - std::exp (-dt / tau));
    std::printf ("G2 tau=%.3f s H=%.2f (edge clock tau/d1 = %.3f s), edge modes %d\n", tau, H, tau * kCriticalTime / gs->g[0], gs->edgeModes);
    for (double hold : { 0.04, 0.08, 0.16, 0.32, 0.64, 1.0, 2.0, 4.0 })
    {
        glass.reset();
        const int on = int (hold / dt);
        for (int n = 0; n < on; ++n)
            glass.step (a, float (H), 1.0f);
        const float psi0 = glass.psi(), q0 = glass.q();
        // time for Psi to fall to half / tenth after release
        double tHalf = -1, tTenth = -1;
        for (int n = 1; n < int (20.0 / dt); ++n)
        {
            glass.step (a, 0.0f, 1.0f);
            if (tHalf < 0 && glass.psi() < 0.5f * psi0)
                tHalf = n * dt;
            if (tTenth < 0 && glass.psi() < 0.1f * psi0)
            {
                tTenth = n * dt;
                break;
            }
        }
        std::printf ("  hold %.2f s: Psi %.5f  q %.5f  (Psi half %.3f s, tenth %.3f s)\n", hold, psi0, q0, tHalf, tTenth);
    }
}
/// Chord (A3 C#4 E4, 12-TET sines + 2 harmonics) held for `hold` s, then silence. Returns the glass-only tail envelope.
void a1()
{
    std::printf ("A1 engine chord holds (Glass 100, Mix 100, Depth 0)\n");
    const double fs = 48000.0;
    for (double hold : { 0.08, 0.25, 0.5, 1.0, 2.0 })
    {
        auto e = std::make_unique<EcosystemEngine>();
        e->setParameter (params::glass, 100.0f);
        e->setParameter (params::depth, 0.0f);
        e->prepare (fs);
        const int nOn = int (hold * fs), nTot = nOn + int (12.0 * fs);
        std::vector<float> L (std::size_t (nTot), 0.0f), R;
        for (int n = 0; n < nOn; ++n)
        {
            double s = 0.0;
            for (double f0 : { 220.0, 277.1826, 329.6276 })
                for (int h = 1; h <= 3; ++h)
                    s += 0.08 / h * std::sin (2 * 3.14159265358979 * f0 * h * n / fs);
            const double ramp = std::min ({ 1.0, n / (0.003 * fs), (nOn - n) / (0.003 * fs) });
            L[std::size_t (n)] = float (s * ramp);
        }
        R = L;
        double phiRel = 0;
        for (int p = 0; p < nTot; p += 256)
        {
            const int m = std::min (256, nTot - p);
            e->process (L.data() + p, R.data() + p, m);
            if (p <= nOn && p + m > nOn)
                phiRel = e->fossilFraction();
        }
        // RMS in 10 ms windows after release; reference = 10 ms window just after release
        auto rms = [&] (int a) {
            double s = 0;
            for (int n = a; n < a + 480 && n < nTot; ++n)
                s += double (L[std::size_t (n)]) * L[std::size_t (n)];
            return std::sqrt (s / 480);
        };
        const double ref = rms (nOn + 480);
        double t20 = -1, t30 = -1, t60 = -1;
        for (int a = nOn + 480; a + 480 < nTot; a += 240)
        {
            const double d = 20 * std::log10 (std::max (1e-12, rms (a) / ref));
            const double t = double (a - nOn) / fs;
            if (t20 < 0 && d < -20)
                t20 = t;
            if (t30 < 0 && d < -30)
                t30 = t;
            if (t60 < 0 && d < -60)
            {
                t60 = t;
                break;
            }
        }
        std::printf ("  hold %.2f s: phi at release %.3f  ref %.1f dB  T20 %.2f  T30 %.2f  T60 %.2f s\n", hold, phiRel, 20 * std::log10 (ref), t20,
                     t30, t60);
    }
}

/// Drum groove at 120 BPM (kick / snare / hat, 8 bars), default params: band gain swings and lags.
void b1 (float hunger)
{
    std::printf ("B1 groove, hunger %.0f\n", hunger);
    const double fs = 48000.0;
    auto e = std::make_unique<EcosystemEngine>();
    e->setParameter (params::hunger, hunger);
    if (gMetab > 0.0f)
        e->setParameter (params::metabolism, gMetab);
    if (gDepth >= 0.0f)
        e->setParameter (params::depth, gDepth);
    e->setParameter (params::glass, 0.0f);
    e->prepare (fs);
    const int beat = int (0.5 * fs), nTot = 16 * beat;
    std::vector<float> L (std::size_t (nTot), 0.0f);
    std::uint64_t s = 99;
    for (int n = 0; n < nTot; ++n)
    {
        const int b = n / beat, t = n % beat;
        double v = 0;
        if (b % 2 == 0) // kick: 55 Hz decaying sine with pitch drop
            v += 0.8 * std::exp (-t / (0.12 * fs)) * std::sin (2 * 3.14159265 * (50.0 * t / fs + 2.0 * (1 - std::exp (-t / (0.02 * fs)))));
        if (b % 2 == 1) // snare: noise burst + 190 Hz
        {
            const double nz = double (std::int64_t (splitmix64 (s) >> 11) - (1ll << 52)) / double (1ll << 52);
            v += 0.4 * std::exp (-t / (0.08 * fs)) * nz + 0.3 * std::exp (-t / (0.05 * fs)) * std::sin (2 * 3.14159265 * 190 * t / fs);
        }
        const int th = n % (beat / 2); // hats on 8ths: high noise
        const double nz2 = double (std::int64_t (splitmix64 (s) >> 11) - (1ll << 52)) / double (1ll << 52);
        v += 0.15 * std::exp (-th / (0.015 * fs)) * nz2;
        L[std::size_t (n)] = float (v);
    }
    std::vector<float> R = L;
    std::vector<std::array<double, 4>> trace;
    for (int p = 0; p < nTot; p += 64)
    {
        e->process (L.data() + p, R.data() + p, 64);
        std::array<double, 4> g;
        for (int b = 0; b < 4; ++b)
            g[std::size_t (b)] = 20 * std::log10 (e->bandGain (b));
        trace.push_back (g);
    }
    // last 4 bars: per band min / max dB and time of max within the 1 s (2-beat) cycle
    const int per = int (fs / 64); // traces per second
    for (int b = 0; b < 4; ++b)
    {
        double mn = 1e9, mx = -1e9;
        std::vector<double> cyc (std::size_t (per), 0.0);
        for (std::size_t i = trace.size() - 4 * std::size_t (per); i < trace.size(); ++i)
        {
            mn = std::min (mn, trace[i][std::size_t (b)]);
            mx = std::max (mx, trace[i][std::size_t (b)]);
            cyc[i % std::size_t (per)] += trace[i][std::size_t (b)];
        }
        const auto it = std::max_element (cyc.begin(), cyc.end());
        const auto it2 = std::min_element (cyc.begin(), cyc.end());
        std::printf ("  band %d: %.2f .. %.2f dB (swing %.2f), peak at %.0f ms, trough at %.0f ms of the 1 s kick-snare cycle\n", b, mn, mx,
                     mx - mn, 1000.0 * double (it - cyc.begin()) / per, 1000.0 * double (it2 - cyc.begin()) / per);
    }
    std::printf ("  min population ever %.4f\n", e->permanenceFloor());
}
/// Floor of the populations vs the rate span L (rates in [kappa e^-L, kappa e^L]): corner equilibria, dwell and greedy
/// adversaries.
void n2()
{
    std::printf ("N2 eps_P vs rate span\n");
    const double kappa = params::metabolismToKappa (8.0), dt = 1.0 / 1500.0;
    for (double L : { 0.25, 0.35, 0.5, 0.7, 1.0, 1.4, 2.08 })
    {
        auto corner = [&] (int mask) {
            Rates ks;
            for (int r = 0; r < 4; ++r)
                ks[std::size_t (r)] = kappa * std::exp ((mask >> r) & 1 ? L : -L);
            return ks;
        };
        double eq = 1e9, eqMax = 0;
        for (int mask = 0; mask < 16; ++mask)
        {
            State xs { 1, 1, 1, 1 };
            for (int n = 0; n < 200000; ++n)
                patankarStep (xs, corner (mask), 0.01);
            eq = std::min (eq, std::min ({ xs[0], xs[1], xs[2], xs[3] }));
            eqMax = std::max (eqMax, std::max ({ xs[0], xs[1], xs[2], xs[3] }));
        }
        double greedy = 1e9;
        {
            State xs { 1, 1, 1, 1 };
            for (int n = 0; n < int (60.0 / dt); ++n)
            {
                State best = xs;
                double bm = 1e9;
                for (int mask = 0; mask < 16; ++mask)
                {
                    State y = xs;
                    patankarStep (y, corner (mask), dt);
                    const double m = std::min ({ y[0], y[1], y[2], y[3] });
                    if (m < bm)
                    {
                        bm = m;
                        best = y;
                    }
                }
                xs = best;
                greedy = std::min (greedy, bm);
            }
        }
        std::printf ("  L %.2f (k ratio %.2f): corner equilibria min %.4f max %.3f, greedy %.4f\n", L, std::exp (2 * L), eq, eqMax, greedy);
    }
}
} // namespace

int main (int argc, char** argv)
{
    const std::string what = argc > 1 ? argv[1] : "all";
    if (what == "N2")
        n2();
    if (what == "A1")
        a1();
    if (what == "B1")
    {
        gMetab = argc > 3 ? float (std::atof (argv[3])) : -1.0f;
        gDepth = argc > 4 ? float (std::atof (argv[4])) : -1.0f;
        b1 (argc > 2 ? float (std::atof (argv[2])) : 50.0f);
    }
    if (what == "G1" || what == "all")
        g1 (argc > 2 ? std::atoi (argv[2]) : 1024);
    if (what == "N1" || what == "all")
        n1();
    if (what == "G2" || what == "all")
        g2 (argc > 2 ? std::atof (argv[2]) : 0.08, argc > 3 ? std::atof (argv[3]) : 0.3);
    return 0;
}

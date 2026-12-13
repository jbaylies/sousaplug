// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-021 VORTEX SHEET exploration (not a test): measurements behind the design choices in the T-021 report.
//   A  fixed-point underdamped Langevin vs an independent double-precision Metropolis sampler (free 10 x 10 XY):
//      bond energy, vortex density, |magnetisation| across T
//   B  the findings-doc overdamped SDE (noise sqrt(2K / b)) samples b^2, not b
//
//   clang++ -std=c++20 -O2 -I. tests/dsp/tools/vortex_explore.cpp -o /tmp/vortex_explore && /tmp/vortex_explore A

#include "plugins/vortex_sheet/dsp/vortex_engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace sousa::vortex;

namespace
{
constexpr double kPi = 3.14159265358979323846;

struct Stats
{
    double e = 0, v = 0, m = 0;
};

double wrapPi (double a)
{
    a = std::fmod (a + kPi, 2.0 * kPi);
    if (a < 0)
        a += 2.0 * kPi;
    return a - kPi;
}

/// Double-precision observables of an angle array.
Stats observe (const std::vector<double>& th)
{
    Stats s;
    double cx = 0, sy = 0;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x)
        {
            const double t = th[std::size_t (site (x, y))];
            cx += std::cos (t);
            sy += std::sin (t);
            if (x < kSide - 1)
                s.e += std::cos (th[std::size_t (site (x + 1, y))] - t);
            if (y < kSide - 1)
                s.e += std::cos (th[std::size_t (site (x, y + 1))] - t);
        }
    s.e /= kBonds;
    s.m = std::sqrt (cx * cx + sy * sy) / kSites;
    int nv = 0;
    for (int y = 0; y < kPlaqSide; ++y)
        for (int x = 0; x < kPlaqSide; ++x)
        {
            const double a = th[std::size_t (site (x, y))], b = th[std::size_t (site (x + 1, y))];
            const double c = th[std::size_t (site (x + 1, y + 1))], d = th[std::size_t (site (x, y + 1))];
            const double w = wrapPi (b - a) + wrapPi (c - b) + wrapPi (d - c) + wrapPi (a - d);
            nv += std::abs (int (std::lround (w / (2 * kPi))));
        }
    s.v = double (nv) / kPlaquettes;
    return s;
}

Stats metropolis (double T, long sweeps, unsigned seed)
{
    std::mt19937_64 rng (seed);
    std::uniform_real_distribution<double> u (0.0, 1.0);
    std::vector<double> th (kSites, 0.0);
    const double delta = std::min (kPi, 1.6 * std::sqrt (T) + 0.5);
    Stats acc;
    long n = 0;
    for (long sw = 0; sw < sweeps; ++sw)
    {
        for (int i = 0; i < kSites; ++i)
        {
            const int x = i % kSide, y = i / kSide;
            const double old = th[std::size_t (i)], nu = old + delta * (2 * u (rng) - 1);
            double dE = 0;
            auto bond = [&] (int j) { dE += -std::cos (th[std::size_t (j)] - nu) + std::cos (th[std::size_t (j)] - old); };
            if (x > 0) bond (i - 1);
            if (x < kSide - 1) bond (i + 1);
            if (y > 0) bond (i - kSide);
            if (y < kSide - 1) bond (i + kSide);
            if (dE <= 0 || u (rng) < std::exp (-dE / T))
                th[std::size_t (i)] = nu;
        }
        if (sw > sweeps / 10 && sw % 5 == 0)
        {
            const auto s = observe (th);
            acc.e += s.e;
            acc.v += s.v;
            acc.m += s.m;
            ++n;
        }
    }
    acc.e /= double (n);
    acc.v /= double (n);
    acc.m /= double (n);
    return acc;
}

Stats langevin (double T, double h, double gamma, long ticks)
{
    XYLattice L;
    L.reset();
    LatticeParams p;
    p.h = h;
    p.T = T;
    p.gamma = gamma;
    const auto c = p.coefficients();
    Stats acc;
    long n = 0;
    std::vector<double> th (kSites);
    const long every = std::max (1L, long (1.0 / h));
    for (long t = 0; t < ticks; ++t)
    {
        L.step (c);
        if (t > ticks / 10 && t % every == 0)
        {
            for (int i = 0; i < kSites; ++i)
                th[std::size_t (i)] = toRadians (L.theta[std::size_t (i)]);
            const auto s = observe (th);
            acc.e += s.e;
            acc.v += s.v;
            acc.m += s.m;
            ++n;
        }
    }
    acc.e /= double (n);
    acc.v /= double (n);
    acc.m /= double (n);
    return acc;
}

/// The findings-doc SDE as written: d theta = [K b sum sin] dt + sqrt(2K / b) dW (overdamped, float Euler).
Stats findingsSde (double b, double K, double dt, long steps, unsigned seed)
{
    std::mt19937_64 rng (seed);
    std::normal_distribution<double> g (0.0, 1.0);
    std::vector<double> th (kSites, 0.0), f (kSites);
    Stats acc;
    long n = 0;
    for (long s = 0; s < steps; ++s)
    {
        for (int i = 0; i < kSites; ++i)
        {
            const int x = i % kSide, y = i / kSide;
            double t = 0;
            if (x > 0) t += std::sin (th[std::size_t (i - 1)] - th[std::size_t (i)]);
            if (x < kSide - 1) t += std::sin (th[std::size_t (i + 1)] - th[std::size_t (i)]);
            if (y > 0) t += std::sin (th[std::size_t (i - kSide)] - th[std::size_t (i)]);
            if (y < kSide - 1) t += std::sin (th[std::size_t (i + kSide)] - th[std::size_t (i)]);
            f[std::size_t (i)] = t;
        }
        for (int i = 0; i < kSites; ++i)
            th[std::size_t (i)] += K * b * f[std::size_t (i)] * dt + std::sqrt (2 * K / b * dt) * g (rng);
        if (s > steps / 10 && s % 20 == 0)
        {
            const auto o = observe (th);
            acc.e += o.e;
            acc.v += o.v;
            acc.m += o.m;
            ++n;
        }
    }
    acc.e /= double (n);
    acc.v /= double (n);
    acc.m /= double (n);
    return acc;
}

void sectionA()
{
    std::printf ("\n[A] fixed-point Langevin (h = 0.1, gamma = 0.3) vs Metropolis, free 10 x 10\n");
    std::printf ("   T     T/Tc |  <cos> MC  <cos> LV | rho_v MC  rho_v LV | |M| MC  |M| LV\n");
    for (double T : { 0.3, 0.5, 0.7, 0.8, 0.9, 1.0, 1.1, 1.2, 1.4, 1.6, 2.0 })
    {
        const auto mc = metropolis (T, 400000, 7);
        const auto lv = langevin (T, 0.1, 0.3, 2000000);
        std::printf ("  %.2f  %.2f |  %.4f   %.4f  |  %.4f   %.4f  | %.3f  %.3f\n", T, T / kCriticalT, mc.e, lv.e, mc.v, lv.v, mc.m, lv.m);
    }
}

void sectionB()
{
    std::printf ("\n[B] findings-doc SDE d theta = K b sum sin dt + sqrt(2K/b) dW, at b = 1.6 (T = 0.625)\n");
    const double b = 1.6;
    const auto f = findingsSde (b, 1.0, 0.01, 2000000, 3);
    const auto atB = metropolis (1.0 / b, 200000, 5);
    const auto atB2 = metropolis (1.0 / (b * b), 200000, 6);
    std::printf ("  findings SDE <cos> %.4f rho_v %.4f | Metropolis at b: %.4f %.4f | at b^2: %.4f %.4f\n", f.e, f.v, atB.e, atB.v, atB2.e, atB2.v);
}
struct Vtx
{
    double x, y;
    int q;
};

std::vector<Vtx> vortices (const XYLattice& L)
{
    std::vector<Vtx> v;
    for (int y = 0; y < kPlaqSide; ++y)
        for (int x = 0; x < kPlaqSide; ++x)
            if (int q = L.winding (x, y); q != 0)
                v.push_back ({ x + 0.5, y + 0.5, q });
    return v;
}

/// Driven sheet: torque on the top row, transmission = bottom-row angular velocity / drive rate; vortex drift by charge;
/// free fraction (no opposite charge within sqrt 2).
void sectionC()
{
    std::printf ("\n[C] driven sheet (h = 0.1, gamma = 0.3): drive w_L rad / unit on the top row\n");
    std::printf ("   T    w_L  | transmit | rho_v  free%% | <q dx> per unit (n moves)\n");
    for (double wL : { 0.02, 0.05 })
        for (double T : { 0.3, 0.6, 0.8, 0.9, 1.0, 1.2, 1.5 })
        {
            XYLattice L;
            L.reset();
            LatticeParams p;
            p.h = 0.1;
            p.T = T;
            p.tau = 0.3 * 10.0 * wL;
            const auto c = p.coefficients();
            const long ticks = 600000, burn = 60000;
            double top0 = 0, bot0 = 0, top = 0, bot = 0;
            auto rowMean = [&] (int y) {
                double s = 0;
                for (int x = 0; x < kSide; ++x)
                    s += double (L.vel[std::size_t (site (x, y))]);
                return s / kSide / kUnitsPerRad;
            };
            double nv = 0, nfree = 0, qdx = 0;
            long moves = 0, snaps = 0;
            std::vector<Vtx> prev;
            for (long t = 0; t < ticks; ++t)
            {
                L.step (c);
                if (t < burn)
                    continue;
                top += rowMean (0);
                bot += rowMean (kSide - 1);
                if (t % 10 == 0)
                {
                    auto v = vortices (L);
                    ++snaps;
                    for (const auto& a : v)
                    {
                        nv += 1;
                        bool bound = false;
                        for (const auto& b : v)
                            if (b.q == -a.q && std::hypot (a.x - b.x, a.y - b.y) < 1.5)
                                bound = true;
                        nfree += bound ? 0 : 1;
                        for (const auto& b : prev)
                            if (b.q == a.q && std::hypot (a.x - b.x, a.y - b.y) <= 1.01 && (a.x != b.x || a.y != b.y))
                            {
                                qdx += a.q * (a.x - b.x);
                                ++moves;
                            }
                    }
                    prev = v;
                }
            }
            (void) top0;
            (void) bot0;
            const double n = double (ticks - burn);
            const double units = n * p.h;
            std::printf ("  %.2f  %.2f |  %.3f   | %.4f %5.1f | %+.4f (%ld)\n", T, wL, (bot / n) / (p.h * wL), nv / snaps / kPlaquettes,
                         nv > 0 ? 100.0 * nfree / nv : 0.0, qdx / units, moves);
            (void) top;
        }
}

/// Smoothed phasor field M (one-pole, time constant tauS lattice units): gradient magnitude statistics at an interior
/// site, overall and next to a smoothed-field vortex; |M|.
void sectionD()
{
    std::printf ("\n[D] smoothed field gradient g = sqrt(sum_4 d^2 / 2) at site (3, 5); tau_s in lattice units\n");
    for (double tauS : { 0.0, 1.0, 3.0 })
        for (double T : { 0.4, 0.7, 0.9, 1.1, 1.4 })
        {
            XYLattice L;
            L.reset();
            LatticeParams p;
            p.h = 0.1;
            p.T = T;
            const auto c = p.coefficients();
            std::vector<double> mr (kSites, 1.0), mi (kSites, 0.0);
            const double a = tauS > 0 ? 1.0 - std::exp (-p.h / tauS) : 1.0;
            std::vector<double> gs, gcore;
            double magAcc = 0;
            long n = 0;
            for (long t = 0; t < 400000; ++t)
            {
                L.step (c);
                for (int i = 0; i < kSites; ++i)
                {
                    const double th = toRadians (L.theta[std::size_t (i)]);
                    mr[std::size_t (i)] += a * (std::cos (th) - mr[std::size_t (i)]);
                    mi[std::size_t (i)] += a * (std::sin (th) - mi[std::size_t (i)]);
                }
                if (t < 40000 || t % 10)
                    continue;
                auto ang = [&] (int x, int y) { return std::atan2 (mi[std::size_t (site (x, y))], mr[std::size_t (site (x, y))]); };
                const int x = 3, y = 5;
                const double c0 = ang (x, y);
                const double d1 = wrapPi (ang (x + 1, y) - c0), d2 = wrapPi (c0 - ang (x - 1, y));
                const double d3 = wrapPi (ang (x, y + 1) - c0), d4 = wrapPi (c0 - ang (x, y - 1));
                const double g = std::sqrt ((d1 * d1 + d2 * d2 + d3 * d3 + d4 * d4) / 2);
                gs.push_back (g);
                // smoothed-field vortex in one of the 4 plaquettes touching (x, y)?
                bool core = false;
                for (int py = y - 1; py <= y; ++py)
                    for (int px = x - 1; px <= x; ++px)
                    {
                        const double A = ang (px, py), B = ang (px + 1, py), C = ang (px + 1, py + 1), D = ang (px, py + 1);
                        const double w = wrapPi (B - A) + wrapPi (C - B) + wrapPi (D - C) + wrapPi (A - D);
                        core = core || std::abs (w) > kPi;
                    }
                if (core)
                    gcore.push_back (g);
                magAcc += std::hypot (mr[std::size_t (site (x, y))], mi[std::size_t (site (x, y))]);
                ++n;
            }
            std::sort (gs.begin(), gs.end());
            std::sort (gcore.begin(), gcore.end());
            auto pct = [] (const std::vector<double>& v, double q) { return v.empty() ? 0.0 : v[std::size_t (q * double (v.size() - 1))]; };
            std::printf ("  tau %.0f T %.1f: g p10 %.3f p50 %.3f p90 %.3f p99 %.3f | at cores (%5.2f%%) p50 %.3f | |M| %.3f\n", tauS, T, pct (gs, 0.1),
                         pct (gs, 0.5), pct (gs, 0.9), pct (gs, 0.99), 100.0 * double (gcore.size()) / double (gs.size()), pct (gcore, 0.5),
                         magAcc / double (n));
        }
}
/// Frozen readout: wet magnitude across frequency vs steering angle; where is the deepest notch (100 Hz .. 12 kHz)?
void sectionE()
{
    std::printf ("\n[E] frozen readout |Y(f)| vs steering angle (a = 3, Size 0.6 ms, Tone 900 Hz)\n");
    VortexEngine e;
    e.prepare (48000.0);
    const double a = 3.0;
    for (int deg = 0; deg < 360; deg += 15)
    {
        const double ph = deg * kPi / 180.0;
        double fmin = 0, vmin = 1e9, vmax = 0, mean = 0;
        int n = 0;
        for (double f = 100; f < 12000; f *= 1.01)
        {
            const double v = std::abs (e.readoutResponse (f, a * std::cos (ph), a * std::sin (ph)));
            if (v < vmin)
            {
                vmin = v;
                fmin = f;
            }
            vmax = std::max (vmax, v);
            mean += v * v;
            ++n;
        }
        std::printf ("  %3d deg: notch %7.0f Hz (%.3f), max %.3f, rms %.3f |", deg, fmin, vmin, vmax, std::sqrt (mean / n));
        // coarse magnitude profile at octave points
        for (double f : { 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0 })
            std::printf (" %.2f", std::abs (e.readoutResponse (f, a * std::cos (ph), a * std::sin (ph))));
        std::printf ("\n");
    }
}

/// Live engine across Heat: telemetry statistics, clamp on vs off.
void sectionF()
{
    std::printf ("\n[F] live engine, white noise 0.1 rms stereo, 20 s, defaults except Heat (Mix 100)\n");
    std::printf (" heat T/Tc clamp | dens  rips/s clamp%% | tapSpd p50 p99 max | wetGain max | wet/in  corr\n");
    for (float heat : { 0.0f, 25.0f, 40.0f, 50.0f, 60.0f, 75.0f, 100.0f })
        for (bool clamp : { true, false })
        {
            VortexEngine e;
            e.setParameter (params::heat, heat);
            e.setParameter (params::mix, 100.0f);
            e.prepare (48000.0);
            e.setClampEnabled (clamp);
            std::mt19937 rng (1);
            std::normal_distribution<float> g (0.0f, 0.1f);
            std::vector<float> L (480), R (480);
            std::vector<double> spd, wg, dens, tr, cl, cor;
            double win = 0, wout = 0;
            for (int b = 0; b < 2000; ++b)
            {
                for (int i = 0; i < 480; ++i)
                {
                    L[std::size_t (i)] = g (rng);
                    R[std::size_t (i)] = g (rng);
                    win += double (L[std::size_t (i)]) * L[std::size_t (i)];
                }
                e.process (L.data(), R.data(), 480);
                for (float x : L)
                    wout += double (x) * x;
                VortexTelemetryFrame f;
                while (e.telemetry().tryPop (f))
                {
                    spd.push_back (f.tapSpeed);
                    wg.push_back (f.wetGainMax);
                    dens.push_back (f.vortexDensity);
                    tr.push_back (f.ripRate);
                    cl.push_back (f.clampActive);
                    cor.push_back (f.wetCorrelation);
                }
            }
            auto mean = [] (const std::vector<double>& v) { double s = 0; for (double x : v) s += x; return s / double (v.size()); };
            std::sort (spd.begin(), spd.end());
            const double mx = *std::max_element (wg.begin(), wg.end());
            std::printf (" %3.0f  %.2f  %s  | %.3f %.2f  %4.0f   | %.4f %.4f %.4f | %.3f      | %.3f  %.3f\n", double (heat),
                         params::heatToTc (heat), clamp ? "on " : "off", mean (dens), tr.back(), 100 * mean (cl), spd[spd.size() / 2],
                         spd[spd.size() * 99 / 100], spd.back(), mx, std::sqrt (wout / win), mean (cor));
        }
}
/// Pink-ish (1/f, Voss) mono-correlated input: wet level, L/R wet correlation, steering rips per second, CPU.
void sectionG()
{
    std::printf ("\n[G] pink noise, L = R (+ 10 %% independent), 20 s, Mix 100\n");
    std::printf (" heat | wet/in  corr | rips/s (|dphi| > pi in 150 ms) | sweep rad/s p50 p99 | ms per s\n");
    for (float heat : { 0.0f, 25.0f, 40.0f, 50.0f, 60.0f, 75.0f, 100.0f })
    {
        VortexEngine e;
        e.setParameter (params::heat, heat);
        e.setParameter (params::mix, 100.0f);
        e.prepare (48000.0);
        std::mt19937 rng (2);
        std::normal_distribution<float> g (0.0f, 1.0f);
        float pk[7] {};
        int cnt = 0;
        auto pink = [&] {
            ++cnt;
            for (int k = 0; k < 7; ++k)
                if ((cnt & ((1 << k) - 1)) == 0)
                    pk[k] = g (rng);
            float s = 0;
            for (float v : pk)
                s += v;
            return 0.03f * (s + g (rng));
        };
        std::vector<float> L (480), R (480);
        double win = 0, wout = 0, ll = 0, rr = 0, lr = 0;
        std::vector<std::vector<double>> ang (kPickups);
        double secs = 0;
        for (int b = 0; b < 2000; ++b)
        {
            for (int i = 0; i < 480; ++i)
            {
                const float m = pink();
                L[std::size_t (i)] = m + 0.1f * pink();
                R[std::size_t (i)] = m + 0.1f * pink();
                win += double (L[std::size_t (i)]) * L[std::size_t (i)];
            }
            const auto t0 = std::chrono::steady_clock::now();
            e.process (L.data(), R.data(), 480);
            secs += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            for (int i = 0; i < 480; ++i)
            {
                wout += double (L[std::size_t (i)]) * L[std::size_t (i)];
                ll += double (L[std::size_t (i)]) * L[std::size_t (i)];
                rr += double (R[std::size_t (i)]) * R[std::size_t (i)];
                lr += double (L[std::size_t (i)]) * R[std::size_t (i)];
            }
            for (int k = 0; k < kPickups; ++k)
                ang[std::size_t (k)].push_back (e.pickup (k).angle);
        }
        // unwrap, rips, sweep speeds (blocks are 10 ms)
        int rips = 0;
        std::vector<double> sp;
        for (auto& a : ang)
        {
            for (std::size_t i = 1; i < a.size(); ++i)
            {
                double d = std::remainder (a[i] - a[i - 1], 2 * kPi);
                a[i] = a[i - 1] + d;
                sp.push_back (std::abs (d) / 0.01);
            }
            for (std::size_t i = 15; i < a.size();)
                if (std::abs (a[i] - a[i - 15]) > kPi)
                {
                    ++rips;
                    i += 15;
                }
                else
                    ++i;
        }
        std::sort (sp.begin(), sp.end());
        std::printf (" %3.0f  | %.3f  %.3f | %.2f | %.2f %.2f | %.2f\n", double (heat), std::sqrt (wout / win), lr / std::sqrt (ll * rr),
                     rips / 20.0, sp[sp.size() / 2], sp[sp.size() * 99 / 100], 1000.0 * secs / 20.0);
    }
}
} // namespace

int main (int argc, char** argv)
{
    const std::string s = argc > 1 ? argv[1] : "A";
    if (s == "A") sectionA();
    if (s == "B") sectionB();
    if (s == "C") sectionC();
    if (s == "D") sectionD();
    if (s == "E") sectionE();
    if (s == "F") sectionF();
    if (s == "G") sectionG();
    return 0;
}

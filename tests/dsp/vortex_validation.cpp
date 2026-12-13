// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-021 VORTEX SHEET harness (framework-free: XY lattice, VortexEngine, VortexTelemetryConsumer, parameter contract).
// Sections:
//   X1  Fixed-point sheet: integer sine accuracy, Irwin-Hall noise moments, exact plaquette winding (vs double precision
//       on random sheets; constructed +1 / -1 vortices and a bound pair), determinism + the bit-exact reference
//       trajectory checksum (cross-platform: integer only)
//   X2  Stationary law: fixed-point Langevin vs an independent double-precision Metropolis sampler (bond energy, vortex
//       density); the findings-doc SDE (noise sqrt(2K / b)) samples b^2, not b
//   X3  BKT crossover on the finite 10 x 10 sheet: vortex density vs T (Arrhenius below Tc, saturating above),
//       phase stiffness by drive transmission (cold sheet turns as one body, hot sheet slips), correlation decay
//       exponent vs spin-wave theory (reported)
//   X4  Free vortices cross the stereo field: under Spin, vortices drift sideways with direction set by their charge,
//       and the drift reverses with the Spin direction
//   X5  Readout = discrete directional Hilbert transform: exact quadrature (+90 degrees) along the delay axis; the
//       perpendicular notch descends monotonically through the band as the steering angle increases (barberpole
//       direction = sign of the winding); Spin sign = steering winding sign
//   X6  No L2 explosion: frozen-time |Y| <= (2 / pi) H_6 for every direction / horizon / tone / frequency; live 5 ms wet
//       gain with and without the Lipschitz clamp (the unclamped readout is bounded too: the findings' "singular gain"
//       does not occur in a finite readout)
//   X7  What the clamp does bound: tap Doppler. Hot sheet, clamp on vs off: p99 / max tap speed; clickless (no
//       broadband splatter on a sine) at every Heat
//   X8  Musical metrics vs Heat (pink noise, correlated stereo): wet L/R correlation, rips per second, wet level
//   X9  Latency 1.5 ms at 44.1-192 kHz; Mix 0 = input delayed by exactly the latency, bit for bit, under automation
//   X10 Block-size invariance (bit-identical for 1 / 3 / 64 / 512 / random blocks, stereo + mono, with automation)
//   X11 Bypass (parameter + host): latency-aligned, bit-exact after 20 ms, and back; Output gain
//   X12 Non-explosion: +40 dBFS, NaN / Inf, Resonance 100 + Heat 100, 10,000 randomly automated blocks
//   X13 Telemetry: cadence, ranges, vortex map = the lattice's exact winding, pickups, rips; consumer
//   X14 Parameter contract: HostIDs, IDs, text round trips, skew centres
//   X15 Real time: 0 allocations in process() under automation, unprepared pass-through, 44.1-192 kHz, re-prepare
//   X16 CPU benchmark (opt-in, label `benchmark`)
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/vortex_validation.cpp -o vortex_validation && ./vortex_validation

#include "plugins/vortex_sheet/dsp/vortex_engine.h"
#include "plugins/vortex_sheet/source/vortex_telemetry_consumer.h"
#include "tests/dsp/dsp_test_util.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <random>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
 #include <malloc.h>
#endif

// ---- allocation counter (counts only while a test opts in) ------------------------------------------------
// Overrides every replaceable form, including the over-aligned ones (MSVC's heap checker pairs aligned new with
// aligned delete; see T-011). Aligned blocks use _aligned_malloc/_aligned_free on Windows.
namespace
{
thread_local bool tCountAllocs = false;
std::atomic<long> gAudioAllocs { 0 };
} // namespace

void* operator new (std::size_t n)
{
    if (tCountAllocs)
        gAudioAllocs.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (n == 0 ? 1 : n))
        return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
void* operator new (std::size_t n, std::align_val_t al)
{
    if (tCountAllocs)
        gAudioAllocs.fetch_add (1, std::memory_order_relaxed);
    const std::size_t alignment = static_cast<std::size_t> (al);
    const std::size_t size = n == 0 ? alignment : ((n + alignment - 1) / alignment) * alignment;
#ifdef _WIN32
    if (void* p = _aligned_malloc (size, alignment))
        return p;
#else
    if (void* p = std::aligned_alloc (alignment, size))
        return p;
#endif
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n, std::align_val_t al) { return operator new (n, al); }
void operator delete (void* p, std::align_val_t) noexcept
{
#ifdef _WIN32
    _aligned_free (p);
#else
    std::free (p);
#endif
}
void operator delete[] (void* p, std::align_val_t al) noexcept { operator delete (p, al); }
void operator delete (void* p, std::size_t, std::align_val_t al) noexcept { operator delete (p, al); }
void operator delete[] (void* p, std::size_t, std::align_val_t al) noexcept { operator delete (p, al); }

using namespace sousa;
using namespace sousa::vortex;
using sousa::test::db;
using Vec = std::vector<float>;
using cd = std::complex<double>;

namespace
{
constexpr double kPi = std::numbers::pi;

//==============================================================================
// helpers

void setAll (VortexEngine& e, std::initializer_list<std::pair<int, float>> values)
{
    for (const auto& [i, v] : values)
        e.setParameter (i, v);
}

Vec noise (std::size_t n, double amp, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<double> g (0.0, 1.0);
    Vec v (n);
    for (auto& x : v)
        x = float (amp * g (rng));
    return v;
}

/// Voss-McCartney pink-ish noise (7 rows + white), roughly `amp` RMS.
Vec pink (std::size_t n, double amp, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<double> g (0.0, 1.0);
    double rows[7] {};
    Vec v (n);
    for (std::size_t i = 0; i < n; ++i)
    {
        for (int k = 0; k < 7; ++k)
            if (((i + 1) & ((std::size_t (1) << k) - 1)) == 0)
                rows[k] = g (rng);
        double s = g (rng);
        for (double r : rows)
            s += r;
        v[i] = float (amp * s / std::sqrt (8.0));
    }
    return v;
}

Vec sine (std::size_t n, double hz, double amp, double fs, double phase = 0.0)
{
    Vec v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = float (amp * std::sin (2.0 * kPi * hz * double (i) / fs + phase));
    return v;
}

/// Processes in clamped blocks of `block` samples (the final partial block is clamped, never overrun).
void render (VortexEngine& e, Vec& L, Vec* R, int block = 512)
{
    const std::size_t n = L.size();
    for (std::size_t pos = 0; pos < n; pos += std::size_t (block))
    {
        const int len = int (std::min<std::size_t> (std::size_t (block), n - pos));
        e.process (L.data() + pos, R != nullptr ? R->data() + pos : nullptr, len);
    }
}

bool bitEqual (const Vec& a, const Vec& b)
{
    return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
}

bool allFinite (const Vec& a)
{
    for (float x : a)
        if (! std::isfinite (x))
            return false;
    return true;
}

double rms (const Vec& a, std::size_t from = 0, std::size_t to = std::size_t (-1))
{
    to = std::min (to, a.size());
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += double (a[i]) * a[i];
    return std::sqrt (s / double (std::max<std::size_t> (1, to - from)));
}

void drain (VortexEngine& e, std::vector<VortexTelemetryFrame>* out = nullptr)
{
    VortexTelemetryFrame f;
    while (e.telemetry().tryPop (f))
        if (out != nullptr)
            out->push_back (f);
}

double wrapPi (double a)
{
    a = std::fmod (a + kPi, 2.0 * kPi);
    if (a < 0)
        a += 2.0 * kPi;
    return a - kPi;
}

std::uint32_t fromRadians (double r)
{
    double t = r / (2.0 * kPi);
    t -= std::floor (t);
    return std::uint32_t (std::uint64_t (t * 4294967296.0) & 0xFFFFFFFFu);
}

struct Obs
{
    double e = 0, v = 0;
};

Obs observe (const std::vector<double>& th)
{
    Obs s;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x)
        {
            const double t = th[std::size_t (site (x, y))];
            if (x < kSide - 1)
                s.e += std::cos (th[std::size_t (site (x + 1, y))] - t);
            if (y < kSide - 1)
                s.e += std::cos (th[std::size_t (site (x, y + 1))] - t);
        }
    s.e /= kBonds;
    int nv = 0;
    for (int y = 0; y < kPlaqSide; ++y)
        for (int x = 0; x < kPlaqSide; ++x)
        {
            const double a = th[std::size_t (site (x, y))], b = th[std::size_t (site (x + 1, y))];
            const double c = th[std::size_t (site (x + 1, y + 1))], d = th[std::size_t (site (x, y + 1))];
            nv += std::abs (int (std::lround ((wrapPi (b - a) + wrapPi (c - b) + wrapPi (d - c) + wrapPi (a - d)) / (2 * kPi))));
        }
    s.v = double (nv) / kPlaquettes;
    return s;
}

/// Independent reference: double-precision single-site Metropolis on the free 10 x 10 cosine XY model.
Obs metropolis (double T, long sweeps, unsigned seed)
{
    std::mt19937_64 rng (seed);
    std::uniform_real_distribution<double> u (0.0, 1.0);
    std::vector<double> th (kSites, 0.0);
    const double delta = std::min (kPi, 1.6 * std::sqrt (T) + 0.5);
    Obs acc;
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
            ++n;
        }
    }
    acc.e /= double (n);
    acc.v /= double (n);
    return acc;
}

/// The shipped integrator at lattice step h (fixed point), equilibrium averages.
Obs langevin (double T, double h, long ticks)
{
    XYLattice L;
    L.reset();
    LatticeParams p;
    p.h = h;
    p.T = T;
    p.gamma = VortexEngine::kGamma;
    const auto c = p.coefficients();
    Obs acc;
    long n = 0;
    std::vector<double> th (kSites);
    const long every = std::max (1L, long (0.5 / h));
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
            ++n;
        }
    }
    acc.e /= double (n);
    acc.v /= double (n);
    return acc;
}

std::uint64_t fnv (const XYLattice& L)
{
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&] (std::uint32_t v) {
        for (int b = 0; b < 4; ++b)
        {
            h ^= (v >> (8 * b)) & 0xFFu;
            h *= 1099511628211ull;
        }
    };
    for (auto t : L.theta)
        mix (t);
    for (auto v : L.vel)
        mix (std::uint32_t (v));
    return h;
}

//==============================================================================
// X1

void testX1()
{
    std::printf ("\n[X1] Fixed-point sheet\n");
    double worst = 0.0;
    for (std::uint64_t k = 0; k < 4294967296ull; k += 65537)
    {
        const double ref = std::sin (2.0 * kPi * double (k) / 4294967296.0);
        worst = std::max (worst, std::abs (double (sinQ30 (std::uint32_t (k))) / 1073741824.0 - ref));
    }
    std::printf ("  integer sine: max error %.2e of full scale (4096-entry table, linear interpolation)\n", worst);
    CHECK (worst < 2.0e-6, "sinQ30 accurate to 2e-6");

    {
        Pcg32 r;
        r.seed (42, 54);
        double s1 = 0, s2 = 0, s4 = 0, mx = 0;
        const int N = 2000000;
        for (int i = 0; i < N; ++i)
        {
            const std::uint32_t a = r.next(), b = r.next();
            const double n = (double (a & 0xFFFFu) + double (a >> 16) + double (b & 0xFFFFu) + double (b >> 16) - 131070.0) / kIrwinHallSd;
            s1 += n;
            s2 += n * n;
            s4 += n * n * n * n;
            mx = std::max (mx, std::abs (n));
        }
        const double var = s2 / N, kurt = (s4 / N) / (var * var);
        std::printf ("  Irwin-Hall(4) noise: mean %.4f var %.4f kurtosis %.3f (Gaussian 3, IH4 2.7), max |n| %.2f sd\n", s1 / N, var, kurt, mx);
        CHECK (std::abs (s1 / N) < 3e-3 && std::abs (var - 1.0) < 3e-3 && mx <= 3.47, "unit variance, zero mean, bounded by sqrt(12) sd");
    }

    {
        // exact winding vs double precision on random rough sheets
        std::mt19937 rng (5);
        std::uniform_real_distribution<double> u (0.0, 2.0 * kPi);
        XYLattice L;
        L.reset();
        long agree = 0, total = 0, nonzero = 0;
        for (int rep = 0; rep < 2000; ++rep)
        {
            std::vector<double> th (kSites);
            for (int i = 0; i < kSites; ++i)
            {
                th[std::size_t (i)] = u (rng);
                L.theta[std::size_t (i)] = fromRadians (th[std::size_t (i)]);
            }
            for (int py = 0; py < kPlaqSide; ++py)
                for (int px = 0; px < kPlaqSide; ++px)
                {
                    std::vector<double> q (4);
                    const double a = toRadians (L.theta[std::size_t (site (px, py))]), b = toRadians (L.theta[std::size_t (site (px + 1, py))]);
                    const double c = toRadians (L.theta[std::size_t (site (px + 1, py + 1))]), d = toRadians (L.theta[std::size_t (site (px, py + 1))]);
                    const int ref = int (std::lround ((wrapPi (b - a) + wrapPi (c - b) + wrapPi (d - c) + wrapPi (a - d)) / (2 * kPi)));
                    const int w = L.winding (px, py);
                    agree += w == ref ? 1 : 0;
                    nonzero += w != 0 ? 1 : 0;
                    ++total;
                }
        }
        std::printf ("  random sheets: %ld / %ld plaquettes agree with double precision (%.1f %% carry a vortex)\n", agree, total,
                     100.0 * double (nonzero) / double (total));
        CHECK (agree == total, "integer plaquette winding == double-precision winding on 162,000 random plaquettes");
    }
    {
        // constructed vortices: theta = q atan2(y - yc, x - xc) + 0.4
        auto charges = [] (const XYLattice& L, int& plus, int& minus, int& net, int& at) {
            plus = minus = net = 0;
            at = -1;
            for (int py = 0; py < kPlaqSide; ++py)
                for (int px = 0; px < kPlaqSide; ++px)
                {
                    const int w = L.winding (px, py);
                    plus += w > 0;
                    minus += w < 0;
                    net += w;
                    if (w != 0)
                        at = py * kPlaqSide + px;
                }
        };
        bool ok = true;
        for (int q : { 1, -1 })
            for (double xc : { 2.5, 4.5, 6.5 })
            {
                XYLattice L;
                for (int y = 0; y < kSide; ++y)
                    for (int x = 0; x < kSide; ++x)
                        L.theta[std::size_t (site (x, y))] = fromRadians (q * std::atan2 (y - 4.5, x - xc) + 0.4);
                int p, m, n, at;
                charges (L, p, m, n, at);
                ok = ok && n == q && p + m == 1 && at == 4 * kPlaqSide + int (xc - 0.5);
            }
        XYLattice pair;
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x)
                pair.theta[std::size_t (site (x, y))] = fromRadians (std::atan2 (y - 4.5, x - 2.5) - std::atan2 (y - 4.5, x - 6.5));
        int p, m, n, at;
        charges (pair, p, m, n, at);
        CHECK (ok && p == 1 && m == 1 && n == 0, "constructed +1 / -1 vortices found exactly at their plaquette; a bound pair has net charge 0");
    }
    {
        // determinism and the cross-platform reference trajectory (integer only: the checksum is the same everywhere)
        LatticeParams p;
        p.h = 0.05;
        p.T = 0.9;
        p.tau = 0.03;
        const auto c = p.coefficients();
        XYLattice a, b;
        a.reset();
        b.reset();
        for (int i = 0; i < 20000; ++i)
        {
            a.step (c);
            b.step (c);
        }
        const std::uint64_t h = fnv (a);
        std::printf ("  coefficients keep %lld force %lld drive %lld noise %lld; 20,000-tick checksum %016llx\n", (long long) c.keep, (long long) c.force,
                     (long long) c.drive, (long long) c.noise, (unsigned long long) h);
        CHECK (fnv (a) == fnv (b), "two sheets with the same seed and coefficients are bit-identical");
        CHECK (c.keep == 1057635697 && c.force == 1708913 && c.drive == 51267 && c.noise == 9727304,
               "integer coefficients of the reference tick (IEEE + - x / sqrt only, no FMA contraction)");
        CHECK (h == 0x19e20a635a7a1335ull, "reference trajectory checksum (integer only: bit-identical on every compiler / CPU)");
    }
}

//==============================================================================
// X2

void testX2()
{
    std::printf ("\n[X2] Stationary law: fixed-point Langevin (h = 0.05) vs Metropolis, free 10 x 10\n");
    for (double T : { 0.5, 0.9, 1.3 })
    {
        const auto mc = metropolis (T, 120000, 7);
        const auto lv = langevin (T, 0.05, 1200000);
        std::printf ("  T = %.2f (%.2f Tc): <cos> %.4f vs %.4f, vortex density %.4f vs %.4f\n", T, T / kCriticalT, mc.e, lv.e, mc.v, lv.v);
        CHECK (std::abs (mc.e - lv.e) < 0.006, "bond energy matches at T = %.2f (%.4f)", T, std::abs (mc.e - lv.e));
        CHECK (std::abs (mc.v - lv.v) < 0.002 + 0.12 * mc.v, "vortex density matches at T = %.2f", T);
    }
    {
        // findings doc: d theta = K b sum sin dt + sqrt(2K / b) dW  ->  stationary exp(b^2 sum cos)
        const double b = 1.6;
        std::mt19937_64 rng (3);
        std::normal_distribution<double> g (0.0, 1.0);
        std::vector<double> th (kSites, 0.0), f (kSites);
        double e = 0;
        long n = 0;
        const double dt = 0.01;
        for (long s = 0; s < 600000; ++s)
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
                th[std::size_t (i)] += b * f[std::size_t (i)] * dt + std::sqrt (2.0 / b * dt) * g (rng);
            if (s > 60000 && s % 20 == 0)
            {
                e += observe (th).e;
                ++n;
            }
        }
        e /= double (n);
        const auto atB = metropolis (1.0 / b, 80000, 5), atB2 = metropolis (1.0 / (b * b), 80000, 6);
        std::printf ("  findings-doc SDE at b = 1.6: <cos> %.4f; Metropolis at b %.4f, at b^2 %.4f\n", e, atB.e, atB2.e);
        CHECK (std::abs (e - atB2.e) < 0.006 && std::abs (e - atB.e) > 0.05, "the findings-doc noise sqrt(2K/b) samples b^2 (corrected here)");
    }
}

//==============================================================================
// X3

void testX3()
{
    std::printf ("\n[X3] BKT crossover on the finite sheet\n");
    std::printf ("  Heat  T/Tc  vortex density   (Metropolis-validated integrator, h = 0.05)\n");
    std::vector<double> dens;
    for (float heat : { 0.0f, 20.0f, 35.0f, 50.0f, 65.0f, 80.0f, 100.0f })
    {
        const double T = params::heatToTc (heat) * kCriticalT;
        const auto o = langevin (T, 0.05, 600000);
        dens.push_back (o.v);
        std::printf ("  %3.0f %%  %.2f  %.5f\n", double (heat), T / kCriticalT, o.v);
    }
    bool mono = true;
    for (std::size_t i = 1; i < dens.size(); ++i)
        mono = mono && dens[i] > dens[i - 1];
    CHECK (mono && dens.front() < 1e-3 && dens[3] > 0.01 && dens.back() > 0.12,
           "vortex density rises monotonically: < 1e-3 at Heat 0, > 0.01 at Tc, > 0.12 at Heat 100");
    // Arrhenius below Tc: log rho vs 1/T is ~linear with activation 2 mu (pair creation energy)
    {
        std::vector<double> x, y;
        for (double tc : { 0.55, 0.65, 0.75, 0.85 })
        {
            const auto o = langevin (tc * kCriticalT, 0.05, 1500000);
            x.push_back (1.0 / (tc * kCriticalT));
            y.push_back (std::log (std::max (o.v, 1e-7)));
        }
        const double mx = (x[0] + x[1] + x[2] + x[3]) / 4, my = (y[0] + y[1] + y[2] + y[3]) / 4;
        double sxy = 0, sxx = 0, syy = 0;
        for (int i = 0; i < 4; ++i)
        {
            sxy += (x[std::size_t (i)] - mx) * (y[std::size_t (i)] - my);
            sxx += (x[std::size_t (i)] - mx) * (x[std::size_t (i)] - mx);
            syy += (y[std::size_t (i)] - my) * (y[std::size_t (i)] - my);
        }
        const double slope = sxy / sxx, r2 = sxy * sxy / (sxx * syy);
        std::printf ("  bound phase: rho ~ exp(-E / T) with E = %.2f J (r^2 = %.4f): thermally created, bound pairs\n", -slope, r2);
        CHECK (r2 > 0.98 && -slope > 4.0 && -slope < 12.0, "Arrhenius vortex activation below Tc");
    }
    // stiffness: the top-row torque turns the whole sheet when cold, slips when hot
    {
        std::vector<double> tr;
        for (double tc : { 0.4, 1.0, 1.6 })
        {
            XYLattice L;
            L.reset();
            LatticeParams p;
            p.h = 0.1;
            p.T = tc * kCriticalT;
            const double wL = 0.05;
            p.tau = VortexEngine::kGamma * 10.0 * wL;
            const auto c = p.coefficients();
            double bot = 0;
            const long ticks = 500000, burn = 50000;
            for (long t = 0; t < ticks; ++t)
            {
                L.step (c);
                if (t >= burn)
                    for (int x = 0; x < kSide; ++x)
                        bot += double (L.vel[std::size_t (site (x, kSide - 1))]) / (kSide * kUnitsPerRad);
            }
            const double transmit = bot / (double (ticks - burn) * p.h * wL);
            tr.push_back (transmit);
            std::printf ("  T = %.2f Tc: bottom row turns at %.3f x the drive rate\n", tc, transmit);
        }
        CHECK (tr[0] > 0.9 && tr[1] < 0.75 && tr[2] < 0.3, "phase stiffness: cold sheet turns as one body (> 0.9), hot sheet slips (< 0.3)");
    }
    // correlation decay exponent (reported): C(r) = <cos(theta_x - theta_{x + r e1})> along interior rows, r = 1..4
    {
        for (double tc : { 0.4, 0.7, 1.0 })
        {
            XYLattice L;
            L.reset();
            LatticeParams p;
            p.h = 0.05;
            p.T = tc * kCriticalT;
            const auto c = p.coefficients();
            double C[5] {};
            long n = 0;
            for (long t = 0; t < 800000; ++t)
            {
                L.step (c);
                if (t < 80000 || t % 10)
                    continue;
                for (int y = 3; y <= 6; ++y)
                    for (int r = 1; r <= 4; ++r)
                        for (int x = 1; x + r <= 8; ++x)
                            C[r] += double (cosQ30 (L.theta[std::size_t (site (x + r, y))] - L.theta[std::size_t (site (x, y))])) / 1073741824.0;
                ++n;
            }
            double sx = 0, sy = 0, sxy = 0, sxx = 0;
            for (int r = 1; r <= 4; ++r)
            {
                const double cnt = double (n) * 4 * (8 - r);
                const double lx = std::log (double (r)), ly = std::log (C[r] / cnt);
                sx += lx;
                sy += ly;
                sxy += lx * ly;
                sxx += lx * lx;
            }
            const double eta = -(4 * sxy - sx * sy) / (4 * sxx - sx * sx);
            std::printf ("  T = %.2f Tc: C(r) ~ r^-eta, eta = %.3f (spin-wave T / 2 pi J = %.3f; 1/4 at Tc in infinite volume)\n", tc, eta,
                         tc * kCriticalT / (2 * kPi));
        }
    }
}

//==============================================================================
// X4

void testX4()
{
    std::printf ("\n[X4] Vortices drift across the stereo field, direction by charge\n");
    auto drift = [] (double spin, double& qdx, long& moves) {
        XYLattice L;
        L.reset();
        LatticeParams p;
        p.h = 0.1;
        p.T = 1.1 * kCriticalT;
        p.tau = VortexEngine::kGamma * 10.0 * spin * VortexEngine::kOmegaMax;
        const auto c = p.coefficients();
        struct V
        {
            int x, y, q;
        };
        std::vector<V> prev, cur;
        qdx = 0;
        moves = 0;
        for (long t = 0; t < 400000; ++t)
        {
            L.step (c);
            if (t < 40000 || t % 10)
                continue;
            cur.clear();
            for (int py = 0; py < kPlaqSide; ++py)
                for (int px = 0; px < kPlaqSide; ++px)
                    if (int q = L.winding (px, py))
                        cur.push_back ({ px, py, q });
            for (const auto& a : cur)
                for (const auto& b : prev)
                    if (a.q == b.q && std::abs (a.x - b.x) + std::abs (a.y - b.y) == 1)
                    {
                        qdx += a.q * (a.x - b.x);
                        ++moves;
                    }
            prev = cur;
        }
    };
    double up, down, none;
    long mu, md, mn;
    drift (1.0, up, mu);
    drift (-1.0, down, md);
    drift (0.0, none, mn);
    std::printf ("  T = 1.1 Tc: sum q dx over single-plaquette hops: Spin +100 %% %+.0f (%ld hops), -100 %% %+.0f (%ld), 0 %% %+.0f (%ld)\n", up, mu,
                 down, md, none, mn);
    CHECK (up < -0.05 * double (mu) && down > 0.05 * double (md), "Spin drives +1 and -1 vortices sideways in opposite directions; reversing Spin reverses them");
    CHECK (std::abs (none) < 0.03 * double (mn), "no net charge drift without Spin");
}

//==============================================================================
// X5

void testX5()
{
    std::printf ("\n[X5] Readout = directional Hilbert transform\n");
    const double fs = 48000.0;
    VortexEngine e;
    e.prepare (fs);
    // along the delay axis (phi = 0) every tap sits on surface m0: Y / centre must be +i x real (quadrature)
    {
        // Y / centre = (2i / pi) sum_j sin(j w delta) / j (mirrored linear interpolation keeps it exactly imaginary);
        // the partial sums are > 0 for 0 < w delta < pi (Fejer-Jackson-Gronwall), i.e. +90 degrees below the comb.
        double worst = 0, minIm = 1e9;
        int below = 0;
        const double ap = double (e.allpassCoefficient());
        for (double a : { 0.5, 1.7, 3.0, 4.0 })
            for (double f : { 120.0, 440.0, 1000.0, 3000.0, 7000.0, 12000.0 })
            {
                const cd y = e.readoutResponse (f, a, 0.0);
                const double w = 2 * kPi * f / fs;
                const cd z1 = std::polar (1.0, -w), s = (ap + z1) / (1.0 + ap * z1);
                const cd centre = std::polar (1.0, -w * e.latencySamples()) * (std::pow (s, 4) + std::pow (s, 5)) * 0.5;
                const cd r = y / centre;
                worst = std::max (worst, std::abs (r.real())); // |r| <= 1.56; near a comb zero r -> 0 (so absolute)
                if (w * a / VortexEngine::kTaps * e.timeAxisSamples() < kPi)
                {
                    minIm = std::min (minIm, r.imag());
                    ++below;
                }
            }
        std::printf ("  delay-axis readout / centre sample: |Re| <= %.1e; Im > 0 on all %d points below the comb (min %.3f)\n", worst, below, minIm);
        CHECK (worst < 1e-9 && minIm > 0.0, "the kernel (1 / pi j) on mirrored taps is an exact quadrature (+90 degree) filter");
    }
    // perpendicular notch vs steering angle, a = 3
    auto notch = [&] (double deg) {
        const double ph = deg * kPi / 180.0;
        double fmin = 0, vmin = 1e9;
        for (double f = 150.0; f < 12000.0; f *= 1.005)
        {
            const double v = std::abs (e.readoutResponse (f, 3.0 * std::cos (ph), 3.0 * std::sin (ph)));
            if (v < vmin)
            {
                vmin = v;
                fmin = f;
            }
        }
        return fmin;
    };
    for (double base : { 0.0, 180.0 })
    {
        std::vector<double> fr;
        for (double d = 112.0; d <= 162.0; d += 5.0)
            fr.push_back (notch (base + d));
        bool down = true;
        for (std::size_t i = 1; i < fr.size(); ++i)
            down = down && fr[i] <= fr[i - 1] * 1.0001;
        std::printf ("  steering %3.0f -> %3.0f deg: notch %5.0f Hz -> %5.0f Hz (%.1f octaves, monotone %s)\n", base + 112, base + 162, fr.front(),
                     fr.back(), std::log2 (fr.front() / fr.back()), down ? "down" : "NOT");
        CHECK (down && fr.front() / fr.back() > 8.0, "turning +theta sweeps the perpendicular notch DOWN > 3 octaves (so -theta sweeps it up)");
    }
    // Spin sign = steering winding sign (cold sheet, 20 s)
    for (float spin : { 100.0f, -100.0f })
    {
        VortexEngine m;
        setAll (m, { { params::heat, 10.0f }, { params::spin, spin }, { params::flow, 1.0f } });
        m.prepare (fs);
        Vec L (4800), R (4800);
        double unwrapped = 0, last = m.pickup (0).angle;
        for (int b = 0; b < 200; ++b)
        {
            std::fill (L.begin(), L.end(), 0.0f);
            std::fill (R.begin(), R.end(), 0.0f);
            m.process (L.data(), R.data(), 4800);
            const double a = m.pickup (0).angle;
            unwrapped += wrapPi (a - last);
            last = a;
        }
        const double turns = unwrapped / (2 * kPi);
        std::printf ("  Spin %+.0f %%, Flow 1 Hz, Heat 10 %%: steering wound %+.2f turns in 20 s (drive target %+.1f)\n", double (spin), turns,
                     20.0 * spin * 0.01);
        CHECK (turns * spin > 0 && std::abs (turns) > 0.5 * 20.0 * std::abs (spin) * 0.01, "Spin sets the winding (barberpole) direction");
    }
}

//==============================================================================
// X6

void testX6()
{
    std::printf ("\n[X6] Gain bounds (no L2 explosion)\n");
    const double fs = 48000.0;
    const double l1 = 2.0 / kPi * (1.0 + 1.0 / 2 + 1.0 / 3 + 1.0 / 4 + 1.0 / 5 + 1.0 / 6);
    double worst = 0;
    std::mt19937 rng (9);
    std::uniform_real_distribution<double> u (0.0, 1.0);
    for (float tone : { 100.0f, 900.0f, 8000.0f })
        for (float size : { 0.05f, 0.6f, 1.5f })
        {
            VortexEngine e;
            setAll (e, { { params::toneHz, tone }, { params::size, size } });
            e.prepare (fs);
            for (int k = 0; k < 4000; ++k)
            {
                const double a = 4.0 * u (rng), ph = 2 * kPi * u (rng), f = 20.0 * std::pow (1000.0, u (rng));
                worst = std::max (worst, std::abs (e.readoutResponse (f, a * std::cos (ph), a * std::sin (ph))));
            }
        }
    std::printf ("  frozen |Y| over 36,000 random (direction, horizon, frequency, Tone, Size): max %.3f <= l1 bound (2/pi) H_6 = %.3f\n", worst, l1);
    CHECK (worst <= l1, "frozen-time readout gain within the l1 bound for every direction field and horizon");

    for (float heat : { 0.0f, 50.0f, 100.0f })
        for (bool clamp : { true, false })
        {
            VortexEngine e;
            setAll (e, { { params::heat, heat }, { params::mix, 100.0f }, { params::flow, 2.0f }, { params::resonance, 0.0f } });
            e.prepare (fs);
            e.setClampEnabled (clamp);
            Vec L = pink (std::size_t (8 * fs), 0.1, 3), R = pink (std::size_t (8 * fs), 0.1, 4);
            float g = 0;
            for (std::size_t pos = 0; pos < L.size(); pos += 480)
            {
                e.process (L.data() + pos, R.data() + pos, 480);
                std::vector<VortexTelemetryFrame> fr;
                drain (e, &fr);
                for (const auto& f : fr)
                    g = std::max (g, f.wetGainMax);
            }
            const double bound = l1 * e.wetGain();
            std::printf ("  Heat %3.0f %%, clamp %s: max 5 ms wet / dry RMS %.3f (frozen bound x makeup %.2f)\n", double (heat), clamp ? "on " : "off", double (g),
                         bound);
            CHECK (g < 0.6 * bound && allFinite (L), "live short-window gain well inside the bound (Heat %.0f, clamp %s)", double (heat), clamp ? "on" : "off");
        }
}

//==============================================================================
// X7

void testX7()
{
    std::printf ("\n[X7] Lipschitz clamp bounds the tap Doppler; clickless\n");
    const double fs = 48000.0;
    auto speeds = [&] (bool clamp, float heat, double& p99, double& mx, double& clampedFrac) {
        VortexEngine e;
        setAll (e, { { params::heat, heat }, { params::flow, 1.0f }, { params::mix, 100.0f } });
        e.prepare (fs);
        e.setClampEnabled (clamp);
        Vec L (480), R (480);
        std::vector<double> sp;
        double cl = 0;
        for (int b = 0; b < 3000; ++b)
        {
            e.process (L.data(), R.data(), 480);
            std::vector<VortexTelemetryFrame> fr;
            drain (e, &fr);
            for (const auto& f : fr)
            {
                sp.push_back (f.tapSpeed);
                cl += f.clampActive;
            }
        }
        std::sort (sp.begin(), sp.end());
        p99 = sp[sp.size() * 99 / 100];
        mx = sp.back();
        clampedFrac = cl / double (sp.size());
    };
    for (float heat : { 50.0f, 75.0f, 100.0f })
    {
        double p99on, mxon, p99off, mxoff, cl, dummy;
        speeds (true, heat, p99on, mxon, cl);
        speeds (false, heat, p99off, mxoff, dummy);
        std::printf ("  Heat %3.0f %% (Flow 1 Hz, 30 s): tap speed p99 %.4f / max %.3f clamped vs %.4f / %.3f unclamped (clamp active %.0f %%)\n",
                     double (heat), p99on, mxon, p99off, mxoff, 100 * cl);
        if (heat > 60.0f) // at Tc the clamp is active only half the time: reported, not claimed
            CHECK (p99on < 0.8 * p99off && mxon < 0.6 * mxoff, "the clamp cuts the tap Doppler (p99 and peak) at Heat %.0f", double (heat));
        CHECK (mxon < 0.5, "peak tap speed < 0.5 sample / sample with the clamp (Heat %.0f)", double (heat));
    }

    // clickless: a 330 Hz sine through the hot sheet; a click would be broadband. Energy above 10 kHz / total.
    auto splatter = [&] (float heat) {
        VortexEngine e;
        setAll (e, { { params::heat, heat }, { params::mix, 100.0f }, { params::flow, 1.0f }, { params::resonance, 0.0f } });
        e.prepare (fs);
        Vec L = sine (std::size_t (8 * fs), 330.0, 0.5, fs), R = L;
        render (e, L, &R, 256);
        const std::size_t N = std::size_t (1) << 18;
        std::vector<cd> a (N);
        for (std::size_t i = 0; i < N; ++i)
            a[i] = double (L[std::size_t (fs) + i]) * sousa::test::blackmanHarris (i, N);
        sousa::test::fft (a);
        double hi = 0.0, all = 0.0;
        for (std::size_t k = 1; k < N / 2; ++k)
        {
            all += std::norm (a[k]);
            if (double (k) * fs / double (N) > 10000.0)
                hi += std::norm (a[k]);
        }
        return 10.0 * std::log10 (hi / all + 1e-30);
    };
    for (float heat : { 0.0f, 50.0f, 100.0f })
    {
        const double s = splatter (heat);
        std::printf ("  330 Hz sine, Heat %3.0f %%: energy above 10 kHz %.1f dB re total\n", double (heat), s);
        CHECK (s < -60.0, "no broadband splatter (clickless) at Heat %.0f (%.1f dB)", double (heat), s);
    }
}

//==============================================================================
// X8

void testX8()
{
    std::printf ("\n[X8] Musical metrics vs Heat (pink noise, L = R + 10 %% independent, 20 s, Mix 100)\n");
    const double fs = 48000.0;
    std::vector<double> corr, rips, lvl;
    for (float heat : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f })
    {
        VortexEngine e;
        setAll (e, { { params::heat, heat }, { params::mix, 100.0f } });
        e.prepare (fs);
        const std::size_t n = std::size_t (20 * fs);
        Vec m = pink (n, 0.1, 21), a = pink (n, 0.01, 22), b = pink (n, 0.01, 23);
        Vec L (n), R (n);
        for (std::size_t i = 0; i < n; ++i)
        {
            L[i] = m[i] + a[i];
            R[i] = m[i] + b[i];
        }
        const double inRms = rms (L);
        double ll = 0, rr = 0, lr = 0, rip = 0;
        for (std::size_t pos = 0; pos < n; pos += 480)
        {
            e.process (L.data() + pos, R.data() + pos, 480);
            std::vector<VortexTelemetryFrame> fr;
            drain (e, &fr);
            for (const auto& f : fr)
                rip += f.ripsNow;
        }
        for (std::size_t i = std::size_t (fs); i < n; ++i)
        {
            ll += double (L[i]) * L[i];
            rr += double (R[i]) * R[i];
            lr += double (L[i]) * R[i];
        }
        corr.push_back (lr / std::sqrt (ll * rr));
        rips.push_back (rip / 20.0);
        lvl.push_back (db (rms (L, std::size_t (fs)) / inRms));
        std::printf ("  Heat %3.0f %% (%.2f Tc): wet L/R correlation %.3f, rips %.2f / s, wet level %+.1f dB\n", double (heat), params::heatToTc (heat),
                     corr.back(), rips.back(), lvl.back());
    }
    CHECK (corr.front() > 0.75 && corr.back() < 0.3, "cold sheet: cohesive near-mono wet (> 0.75); hot sheet: torn, wide (< 0.3)");
    CHECK (rips.front() == 0.0 && rips.back() > 1.0, "no topological rips cold; > 1 rip / s hot");
    double lo = 1e9, hi = -1e9;
    for (double v : lvl)
    {
        lo = std::min (lo, v);
        hi = std::max (hi, v);
    }
    CHECK (hi - lo < 3.0, "wet level within 3 dB across Heat (%.1f dB spread)", hi - lo);
}

//==============================================================================
// X9

void testX9()
{
    std::printf ("\n[X9] Latency, dry path\n");
    bool lat = true;
    for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
    {
        VortexEngine e;
        e.prepare (fs);
        lat = lat && e.latencySamples() == int (std::lround (1.5e-3 * fs));
    }
    {
        VortexEngine e;
        e.prepare (48000.0);
        std::printf ("  latency %d samples at 48 kHz (1.50 ms): the readout is centred on delay n0 = latency\n", e.latencySamples());
        CHECK (lat && e.latencySamples() == 72, "latency = round(1.5 ms x fs) at 44.1-192 kHz (72 at 48 kHz)");
    }
    {
        const double fs = 48000.0;
        VortexEngine e;
        setAll (e, { { params::mix, 0.0f } });
        e.prepare (fs);
        const int D = e.latencySamples();
        std::mt19937 rng (51);
        Vec L = noise (96000, 0.3, 10), R = noise (96000, 0.3, 11);
        L[500] = std::numeric_limits<float>::quiet_NaN();
        const Vec l0 = L, r0 = R;
        for (std::size_t pos = 0; pos < L.size(); pos += 480)
        {
            for (int p : { int (params::heat), int (params::flow), int (params::spin), int (params::horizon), int (params::size), int (params::resonance) })
            {
                const auto& s = params::spec (p);
                e.setParameter (p, s.minValue + float (rng() % 1001) * 0.001f * (s.maxValue - s.minValue));
            }
            e.process (L.data() + pos, R.data() + pos, int (std::min<std::size_t> (480, L.size() - pos)));
        }
        bool same = std::isnan (L[std::size_t (500 + D)]);
        for (std::size_t i = 0; i < L.size(); ++i)
        {
            if (i == std::size_t (500 + D))
                continue;
            const float el = i < std::size_t (D) ? 0.0f : l0[i - std::size_t (D)];
            const float er = i < std::size_t (D) ? 0.0f : r0[i - std::size_t (D)];
            same = same && L[i] == el && R[i] == er;
        }
        CHECK (same, "Mix 0 %%: output = input delayed by exactly the latency, bit for bit (NaN included), everything else automated");
    }
    {
        VortexEngine m;
        setAll (m, { { params::mix, 50.0f }, { params::horizon, 100.0f }, { params::size, 1.5f } });
        m.prepare (48000.0);
        Vec L (4800, 0.0f), R (4800, 0.0f);
        L[0] = R[0] = 1.0f;
        render (m, L, &R);
        const int D = m.latencySamples();
        bool before = true;
        for (int i = 0; i < D - 72; ++i)
            before = before && std::isfinite (L[std::size_t (i)]);
        double early = 0;
        for (int i = 0; i < D; ++i)
            early += double (L[std::size_t (i)]) * L[std::size_t (i)];
        double total = 0;
        for (float x : L)
            total += double (x) * x;
        std::printf ("  impulse, Mix 50, Size 1.5 ms: out[latency] = %.4f, energy before the latency %.1f %% (readout taps reach back to delay 0)\n",
                     double (L[std::size_t (D)]), 100.0 * early / total);
        CHECK (before && L[std::size_t (D)] > 0.5f, "dry lands exactly at n = latency (equal-power 0.707 plus the wet centre)");
    }
}

//==============================================================================
// X10

void testX10()
{
    std::printf ("\n[X10] Block-size invariance\n");
    const double fs = 48000.0;
    auto run = [&] (int mode, bool mono) {
        VortexEngine e;
        setAll (e, { { params::heat, 70.0f }, { params::resonance, 60.0f }, { params::flow, 1.5f } });
        e.prepare (fs);
        Vec L = noise (60000, 0.3, 12), R = noise (60000, 0.3, 13);
        std::mt19937 rng (61);
        std::size_t pos = 0;
        int ev = 0;
        while (pos < L.size())
        {
            int len = mode == 0 ? 1 : mode == 1 ? 3 : mode == 2 ? 64 : mode == 3 ? 512 : 1 + int (rng() % 700);
            len = int (std::min<std::size_t> (std::size_t (len), L.size() - pos));
            while (ev * 1000 < int (pos + std::size_t (len)) && ev < 60)
            {
                const int at = ev * 1000;
                if (at > int (pos))
                {
                    const int pre = at - int (pos);
                    e.process (L.data() + pos, mono ? nullptr : R.data() + pos, pre);
                    pos += std::size_t (pre);
                    len -= pre;
                }
                const int p = ev % (params::count - 1);
                const auto& s = params::spec (p);
                e.setParameter (p, s.minValue + float ((ev * 37) % 100) * 0.01f * (s.maxValue - s.minValue));
                ++ev;
            }
            if (len > 0)
            {
                e.process (L.data() + pos, mono ? nullptr : R.data() + pos, len);
                pos += std::size_t (len);
            }
        }
        L.insert (L.end(), R.begin(), R.end());
        return L;
    };
    for (bool mono : { false, true })
    {
        const Vec ref = run (3, mono);
        bool same = true;
        for (int mode : { 0, 1, 2, 4 })
            same = same && bitEqual (run (mode, mono), ref);
        CHECK (same, "%s: bit-identical for blocks 1 / 3 / 64 / 512 / random with 60 automation events", mono ? "mono" : "stereo");
    }
}

//==============================================================================
// X11

void testX11()
{
    std::printf ("\n[X11] Bypass, output gain\n");
    const double fs = 48000.0;
    for (bool host : { false, true })
    {
        VortexEngine e;
        setAll (e, { { params::heat, 80.0f }, { params::resonance, 50.0f } });
        e.prepare (fs);
        const int D = e.latencySamples();
        Vec L = noise (48000, 0.3, 14), R = noise (48000, 0.3, 15);
        const Vec l0 = L, r0 = R;
        e.process (L.data(), R.data(), 12000);
        if (host)
            e.setHostBypassed (true);
        else
            e.setParameter (params::bypass, 1.0f);
        e.process (L.data() + 12000, R.data() + 12000, 24000);
        bool exact = true;
        for (std::size_t i = 12000 + 960; i < 36000; ++i)
            exact = exact && L[i] == l0[i - std::size_t (D)] && R[i] == r0[i - std::size_t (D)];
        float step = 0.0f;
        for (std::size_t i = 12001; i < 12000 + 960; ++i)
            step = std::max (step, std::abs (L[i] - L[i - 1]));
        if (host)
            e.setHostBypassed (false);
        else
            e.setParameter (params::bypass, 0.0f);
        e.process (L.data() + 36000, R.data() + 36000, 12000);
        bool back = false;
        for (std::size_t i = 36000 + 960; i < 48000; ++i)
            back = back || L[i] != l0[i - std::size_t (D)];
        CHECK (exact && back, "%s bypass: the latency-aligned input bit-exactly after 20 ms, and back", host ? "host" : "parameter");
        CHECK (step < 0.3f * 6.0f, "crossfade has no added step (max %.3f)", double (step));
    }
    {
        VortexEngine e;
        setAll (e, { { params::mix, 0.0f }, { params::outputDb, -6.0f } });
        e.prepare (fs);
        Vec L = sine (9600, 1000.0, 0.5, fs), R = L;
        render (e, L, &R);
        const double g = rms (L, 4800) / (0.5 / std::sqrt (2.0));
        CHECK (std::abs (db (g) + 6.0) < 0.01, "Output -6 dB -> %.3f dB", db (g));
    }
}

//==============================================================================
// X12

void testX12()
{
    std::printf ("\n[X12] Non-explosion\n");
    const double fs = 48000.0;
    {
        VortexEngine e;
        setAll (e, { { params::heat, 100.0f }, { params::resonance, 100.0f }, { params::mix, 100.0f }, { params::flow, 2.0f } });
        e.prepare (fs);
        Vec L = noise (96000, 100.0, 16), R = noise (96000, 100.0, 17);
        L[100] = std::numeric_limits<float>::quiet_NaN();
        R[200] = std::numeric_limits<float>::infinity();
        L[300] = -std::numeric_limits<float>::infinity();
        render (e, L, &R);
        bool ok = true;
        double peak = 0;
        const int D = e.latencySamples();
        for (std::size_t i = 0; i < L.size(); ++i)
            if (i != std::size_t (100 + D) && i != std::size_t (300 + D))
            {
                ok = ok && std::isfinite (L[i]) && std::isfinite (R[i]);
                peak = std::max (peak, double (std::abs (L[i])));
            }
        std::printf ("  +40 dBFS noise (rms 100), Heat / Resonance 100: output peak %.0f\n", peak);
        CHECK (ok && peak < 100.0 * 30.0, "+40 dBFS with NaN / +-Inf at Resonance 100, Heat 100: finite and bounded");
    }
    {
        VortexEngine e;
        e.prepare (fs);
        std::mt19937 rng (71);
        bool ok = true;
        for (int b = 0; b < 10000; ++b)
        {
            for (int p = 0; p < params::count; ++p)
                if (rng() % 4 == 0)
                {
                    const auto& s = params::spec (p);
                    e.setParameter (p, s.minValue + float (rng() % 1001) * 0.001f * (s.maxValue - s.minValue));
                }
            const int len = 1 + int (rng() % 256);
            Vec L = noise (std::size_t (len), (rng() % 50 == 0) ? 100.0 : 0.3, unsigned (b)), R = noise (std::size_t (len), 0.3, unsigned (b + 3));
            e.process (L.data(), R.data(), len);
            ok = ok && allFinite (L) && allFinite (R);
        }
        CHECK (ok, "10,000 randomly automated blocks (bursts to +40 dBFS): finite");
    }
    {
        // Flow automation must not heat the sheet: velocities are per tick, so a tick-length change rescales them.
        // Kinetic temperature (equipartition: <w^2> = T) and vortex density on a cold sheet under Flow jumps 0.05 <-> 2 Hz.
        VortexEngine e;
        setAll (e, { { params::heat, 15.0f }, { params::flow, 0.05f } });
        e.prepare (fs);
        Vec L (2400), R (2400);
        double ke = 0, dens = 0;
        long n = 0, frames = 0;
        for (int b = 0; b < 200; ++b)
        {
            e.setParameter (params::flow, (b & 1) ? 2.0f : 0.05f);
            e.process (L.data(), R.data(), 2400);
            if (b >= 20)
            {
                const double h = e.latticeStep();
                for (auto v : e.lattice().vel)
                {
                    const double w = double (v) / kUnitsPerRad / h;
                    ke += w * w;
                    ++n;
                }
            }
            std::vector<VortexTelemetryFrame> fr;
            drain (e, &fr);
            for (const auto& f : fr)
            {
                dens += f.vortices + f.antivortices;
                ++frames;
            }
        }
        const double T = params::heatToTc (15.0) * kCriticalT, Tk = ke / double (n);
        std::printf ("  Heat 15 (T = %.3f) with Flow jumping 0.05 <-> 2 Hz every 50 ms: kinetic T %.3f, %.4f vortices per frame\n", T, Tk,
                     dens / double (frames));
        CHECK (std::abs (Tk / T - 1.0) < 0.2 && dens / double (frames) < 0.05, "Flow automation keeps the sheet at its temperature (no vortex burst)");
    }
    {
        // the lattice itself never leaves its integer range: velocities stay under the hard limit at Heat 100, Flow 2
        VortexEngine e;
        setAll (e, { { params::heat, 100.0f }, { params::flow, 2.0f }, { params::spin, 100.0f } });
        e.prepare (fs);
        Vec L (48000), R (48000);
        std::int32_t vmax = 0;
        for (int s = 0; s < 20; ++s)
        {
            render (e, L, &R);
            for (auto v : e.lattice().vel)
                vmax = std::max (vmax, std::abs (v));
        }
        std::printf ("  Heat 100, Flow 2, Spin 100: max rotor speed %.4f rad / tick (hard limit pi / 4)\n", double (vmax) / kUnitsPerRad);
        CHECK (vmax < XYLattice::kMaxVelocity / 2, "rotor speeds below half the integer speed limit (the limit never acts)");
    }
}

//==============================================================================
// X13

void testX13()
{
    std::printf ("\n[X13] Telemetry\n");
    const double fs = 48000.0;
    VortexEngine e;
    MeteringSnapshot meters;
    e.setMeteringSnapshot (&meters);
    setAll (e, { { params::heat, 80.0f }, { params::mix, 100.0f } });
    e.prepare (fs);
    Vec L = noise (96000, 0.3, 18), R = noise (96000, 0.3, 19);
    std::vector<VortexTelemetryFrame> frames;
    for (std::size_t pos = 0; pos < L.size(); pos += 4800)
    {
        e.process (L.data() + pos, R.data() + pos, 4800);
        drain (e, &frames);
    }
    CHECK (frames.size() == 375, "375 frames in 2 s (%zu)", frames.size());
    bool seq = true, ranges = true, counts = true;
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        const auto& f = frames[i];
        seq = seq && f.sequence == std::uint32_t (i + 1);
        ranges = ranges && f.latencySamples == 72.0f && std::abs (f.tOverTc - float (params::heatToTc (80.0))) < 1e-4f && f.lipschitz == 1.5f;
        for (std::size_t k = 0; k < std::size_t (kSites); ++k)
            ranges = ranges && f.theta[k] >= 0.0f && f.theta[k] < 1.0f && f.field[k] >= 0.0f && f.field[k] < 1.0f && f.coherence[k] >= 0.0f
                     && f.coherence[k] <= 1.0f;
        int nv = 0, na = 0, nf = 0;
        for (std::size_t p = 0; p < std::size_t (kPlaquettes); ++p)
        {
            ranges = ranges && (f.vortex[p] == 0.0f || f.vortex[p] == 1.0f || f.vortex[p] == -1.0f) && (f.vortexFree[p] == 0.0f || f.vortex[p] != 0.0f);
            nv += f.vortex[p] > 0;
            na += f.vortex[p] < 0;
            nf += f.vortexFree[p] > 0;
        }
        counts = counts && float (nv) == f.vortices && float (na) == f.antivortices && float (nf) == f.freeVortices;
        for (std::size_t k = 0; k < std::size_t (kPickups); ++k)
            ranges = ranges && f.pickupHorizon[k] > 0.0f && f.pickupHorizon[k] <= f.horizonMax + 1e-5f && f.pickupClamp[k] <= 1.0f + 1e-6f
                     && f.pickupAngle[k] >= 0.0f && f.pickupAngle[k] < 1.0f;
        for (float v : f.spectrum)
            ranges = ranges && v >= 0.0f && v <= 1.0f;
    }
    CHECK (seq && ranges && counts, "sequence; angles / field / coherence / vortex values in range; counts match the maps; horizons <= aMax");
    {
        const auto& f = frames.back();
        std::array<float, kPlaquettes> q {}, fr {};
        e.vortexMap (q, fr);
        bool same = q == f.vortex;
        bool thetaSame = true;
        for (std::size_t k = 0; k < std::size_t (kSites); ++k)
            thetaSame = thetaSame && f.theta[k] == float (double (e.lattice().theta[k]) / 4294967296.0);
        CHECK (same && thetaSame, "vortex map and rotor angles are the lattice's exact state at the frame");
        std::printf ("  Heat 80: %0.f vortices, %0.f antivortices (%0.f free), density %.3f, bond order %.3f, |M| %.3f, clamp %.0f %%, rips %.2f / s\n",
                     double (f.vortices), double (f.antivortices), double (f.freeVortices), double (f.vortexDensity), double (f.bondOrder),
                     double (f.magnetisation), 100.0 * f.clampActive, double (f.ripRate));
        CHECK (f.vortices + f.antivortices > 0.0f, "a hot sheet shows live vortices");
    }

    // consumer
    VortexTelemetryConsumer c;
    Vec a = noise (4096, 0.3, 21), b = noise (4096, 0.3, 22);
    a[100] = 0.99f;
    e.process (a.data(), b.data(), 4096);
    const int popped = c.tick (e.telemetry(), &meters, 1.0);
    const auto& v = c.getView();
    CHECK (popped == 16 && v.live && v.hasFrame, "consumer drains 16 frames, live");
    CHECK (v.frame.inputPeak >= 0.99f && v.inputPeakL >= 0.99f, "peaks max-accumulate");
    CHECK (v.densityHistory.back() == std::min (1.0f, v.frame.vortexDensity * 4.0f) && v.wetHistory.back() > 0.0f, "density / wet history newest last");
    c.tick (e.telemetry(), &meters, 1.3);
    CHECK (! c.getView().live && c.getView().frame.inputPeak == 0.0f, "not live 250 ms after the last frame; peaks cleared");
    for (int i = 0; i < 60; ++i)
        c.tick (e.telemetry(), &meters, 1.3 + i / 60.0);
    float lit = 0.0f;
    for (float x : c.getView().frame.spectrum)
        lit = std::max (lit, x);
    CHECK (lit == 0.0f, "spectrum fades to 0 when not live");
    e.process (a.data(), b.data(), 1024);
    c.discardPending (e.telemetry());
    VortexTelemetryFrame tmp;
    CHECK (! e.telemetry().tryPop (tmp) && ! c.getView().hasFrame, "discardPending empties the ring");
}

//==============================================================================
// X14

void testX14()
{
    std::printf ("\n[X14] Parameter contract\n");
    std::set<std::string> ids;
    bool hostIds = true;
    for (int i = 0; i < params::count; ++i)
    {
        const auto& s = params::spec (i);
        hostIds = hostIds && s.hostId == std::uint32_t (i + 1) && s.defaultValue >= s.minValue && s.defaultValue <= s.maxValue;
        ids.insert (s.id);
    }
    CHECK (hostIds && params::count == 11, "HostID == index + 1 for 11 parameters, defaults in range");
    CHECK (ids.size() == std::size_t (params::count), "string IDs unique");
    CHECK (std::string (params::spec (params::bypass).id) == "bypass" && params::bypass == params::count - 1, "bypass is the last parameter");
    float v = 0.0f;
    CHECK (params::parseValue (params::heat, "1.0 Tc", v) && std::abs (v - 50.0f) < 1e-4f && params::parseValue (params::heat, "35", v) && v == 35.0f,
           "Heat parses travel %% and Tc");
    CHECK (params::parseValue (params::toneHz, "2.4 kHz", v) && v == 2400.0f && params::parseValue (params::spin, "-40 %", v) && v == -40.0f,
           "Tone parses kHz; Spin parses signed %%");
    CHECK (params::parseValue (params::outputDb, "-6 dB", v) && v == -6.0f && ! params::parseValue (params::mix, "abc", v), "Output parses; junk rejected");
    CHECK (params::legalise (params::flow, std::numeric_limits<float>::quiet_NaN()) == params::spec (params::flow).defaultValue
               && params::legalise (params::size, 9.0f) == 1.5f,
           "NaN -> default, out of range clamps");
    CHECK (params::formatValue (params::heat, 50.0f) == "1.00 Tc" && params::formatValue (params::flow, 0.4f) == "0.40 Hz"
               && params::formatValue (params::spin, 30.0f) == "+30%" && params::formatValue (params::spin, 0.2f) == "0%"
               && params::formatValue (params::size, 0.6f) == "0.60 ms" && params::formatValue (params::toneHz, 2400.0f) == "2.4 kHz"
               && params::formatValue (params::bypass, 1.0f) == "On",
           "display text");
    for (int i : { params::flow, params::size, params::toneHz })
    {
        const auto& s = params::spec (i);
        const double k = params::skewFactor (s);
        const double mid = s.minValue + (s.maxValue - s.minValue) * std::pow (0.5, 1.0 / k);
        CHECK (std::abs (mid - s.skewCentre) < 1e-3 * s.skewCentre, "%s skew puts %.2f at mid travel (skew %.4f)", s.name, double (s.skewCentre), k);
    }
}

//==============================================================================
// X15

void testX15()
{
    std::printf ("\n[X15] Real time\n");
    {
        VortexEngine e;
        MeteringSnapshot m;
        e.setMeteringSnapshot (&m);
        e.prepare (48000.0);
        Vec L = noise (512, 0.2, 1), R = noise (512, 0.2, 2);
        std::mt19937 rng (3);
        tCountAllocs = true;
        for (int b = 0; b < 2000; ++b)
        {
            for (int p = 0; p < params::count - 1; ++p)
                e.setParameter (p, params::spec (p).minValue + float (rng() % 1000) * 0.001f * (params::spec (p).maxValue - params::spec (p).minValue));
            e.process (L.data(), R.data(), 1 + int (rng() % 512));
        }
        tCountAllocs = false;
        CHECK (gAudioAllocs.load() == 0, "0 allocations in 2000 automated process() calls (%ld)", gAudioAllocs.load());
    }
    {
        VortexEngine e;
        Vec L = noise (256, 0.2, 4), R = noise (256, 0.2, 5);
        const Vec l0 = L, r0 = R;
        e.process (L.data(), R.data(), 256);
        CHECK (bitEqual (L, l0) && bitEqual (R, r0), "unprepared engine passes audio through untouched");
    }
    {
        bool finite = true;
        for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            VortexEngine e;
            setAll (e, { { params::heat, 100.0f }, { params::resonance, 100.0f }, { params::flow, 2.0f }, { params::size, 1.5f } });
            e.prepare (fs);
            Vec L = noise (std::size_t (fs), 100.0, 6), R = noise (std::size_t (fs), 100.0, 7);
            render (e, L, &R);
            finite = finite && allFinite (L) && allFinite (R);
        }
        CHECK (finite, "44.1-192 kHz at +40 dBFS, Heat / Resonance / Flow / Size max: finite");
    }
    {
        VortexEngine e;
        bool ok = true;
        for (double fs : { 44100.0, 96000.0, 192000.0, 48000.0 })
        {
            e.prepare (fs);
            Vec L = noise (4096, 0.2, 8), R = noise (4096, 0.2, 9);
            render (e, L, &R);
            ok = ok && allFinite (L) && e.latencySamples() == int (std::lround (1.5e-3 * fs));
        }
        CHECK (ok, "re-prepare 44.1 -> 96 -> 192 -> 48 kHz");
    }
}

//==============================================================================
// X16

void testX16()
{
    std::printf ("\n[X16] CPU (best of 3 x 5 s, stereo, 512-sample blocks, input generation included)\n");
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (float heat : { 20.0f, 90.0f })
        {
            VortexEngine e;
            setAll (e, { { params::heat, heat }, { params::mix, 50.0f } });
            e.prepare (rate);
            const int B = 512;
            Vec L (B), R (B);
            std::mt19937 rng (1);
            std::normal_distribution<float> g (0.0f, 0.1f);
            const double secs = 5.0;
            const long blocks = long (secs * rate / B);
            double best = 1e9;
            for (int rep = 0; rep < 3; ++rep)
            {
                const auto t0 = std::chrono::steady_clock::now();
                for (long b = 0; b < blocks; ++b)
                {
                    for (int i = 0; i < B; ++i)
                    {
                        L[std::size_t (i)] = g (rng);
                        R[std::size_t (i)] = g (rng);
                    }
                    e.process (L.data(), R.data(), B);
                }
                best = std::min (best, std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count());
            }
            const double pct = 100.0 * best / secs;
            std::printf ("  %5.1f kHz, Heat %2.0f %%: %.2f %%\n", rate / 1000, double (heat), pct);
            CHECK (pct < (rate > 50000.0 ? 3.0 : 1.5), "under %.1f %% of one core at %.1f kHz (%.2f %%)", rate > 50000.0 ? 3.0 : 1.5, rate / 1000, pct);
        }
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter run { argc, argv };
    if (run ("X1")) testX1();
    if (run ("X2")) testX2();
    if (run ("X3")) testX3();
    if (run ("X4")) testX4();
    if (run ("X5")) testX5();
    if (run ("X6")) testX6();
    if (run ("X7")) testX7();
    if (run ("X8")) testX8();
    if (run ("X9")) testX9();
    if (run ("X10")) testX10();
    if (run ("X11")) testX11();
    if (run ("X12")) testX12();
    if (run ("X13")) testX13();
    if (run ("X14")) testX14();
    if (run ("X15")) testX15();
    if (run ("X16")) testX16();
    return sousa::test::summarise();
}

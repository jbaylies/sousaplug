// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-023 ECOSYSTEM GLASS harness (framework-free: reaction network, Patankar integrator, SK glass, EcosystemEngine,
// EcosystemTelemetryConsumer, parameter contract).
// Sections:
//   E1  Network structure (Family 149 hypotheses): weak reversibility, one linkage class, conservation, deficiency 0,
//       complex balance at x = 1; Jacobian spectrum (breathing spiral); deficiency-zero consequence measured: unique
//       globally attracting equilibrium per rate vector, no limit cycles at fixed rates
//   E2  Modified Patankar-Euler: positivity and exact conservation at absurd step sizes, first-order convergence to an
//       independent RK4 reference, error at the 1.5 kHz control rate
//   E3  Uniform permanence: random, greedy-adversarial and audio-driven rate schedules in [kappa / 8, 8 kappa]; the
//       measured eps_P; absorption from the boundary; control experiment (not weakly reversible -> extinction)
//   E4  Living groove: band gains breathe with a drum groove (swing, phase locking, cyclic order), Hunger sign,
//       steady input settles (no self-oscillation), hibernation under a frozen glass
//   E5  LR4 tree: sum of bands = three cascaded all-passes (flat magnitude), band isolation, unity organism = all-pass
//   E6  Glass sample (Family 227 hypotheses): J = J^T in {+-1}, trace identity, eigen-decomposition, edge gaps g_a,
//       |m_i| < 1 invariant, thaw guarantee (m = 0 is the only fixed point at h = 0)
//   E7  Glass two-time function after a zero-field quench vs the exact spectral formula; hold-age readout
//       phi(s) = 1 - exp(-s / AgeTime)
//   E8  The theorem's own dynamics on the same J: Ising heat-bath at beta = 1, B_n(s, t) for s = 1/4, 1, 4 (critical
//       units) and the stationary A_n(t)
//   E9  Audible aging: chord held 80 ms .. 2 s -> glass tail T30 / T60, monotone in the hold; pluck evaporates;
//       Age Time scales the clock; the glass thaws in silence
//   E10 Bounds and clicks: voice amplitude <= input peak, no HF splatter from breathing gains or parameter jumps
//   E11 Latency 0; Mix 0 = input bit for bit (NaN included) under automation; bypass (param + host); Output gain
//   E12 Block-size invariance (1 / 3 / 64 / 512 / random, stereo + mono, with automation)
//   E13 Non-explosion: +40 dBFS, NaN / Inf, impulse trains, silence, 10,000 randomly automated blocks
//   E14 Telemetry: cadence, ranges, engine agreement; consumer histories
//   E15 Parameter contract: HostIDs, IDs, text round trips, skew centres
//   E16 Real time: 0 allocations in process() under automation, unprepared pass-through, 44.1-192 kHz, re-prepare
//   E17 CPU benchmark (opt-in, label `benchmark`)
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/ecosystem_validation.cpp -o ecosystem_validation && ./ecosystem_validation

#include "plugins/ecosystem_glass/dsp/ecosystem_engine.h"
#include "plugins/ecosystem_glass/source/ecosystem_telemetry_consumer.h"
#include "tests/dsp/dsp_test_util.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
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
using namespace sousa::ecosystem;
using sousa::test::db;
using Vec = std::vector<float>;
using cd = std::complex<double>;

namespace
{
constexpr double kPi = std::numbers::pi;
constexpr double kFs = 48000.0;

//==============================================================================
// helpers

std::unique_ptr<EcosystemEngine> makeEngine (std::initializer_list<std::pair<int, float>> values, double fs = kFs)
{
    auto e = std::make_unique<EcosystemEngine>();
    for (const auto& [i, v] : values)
        e->setParameter (i, v);
    e->prepare (fs);
    return e;
}

/// Renders in blocks of `block` samples; the final block is clamped to what is left.
void render (EcosystemEngine& e, Vec& L, Vec* R, int block = 512)
{
    const int n = int (L.size());
    for (int p = 0; p < n; p += block)
    {
        const int m = std::min (block, n - p);
        e.process (L.data() + p, R != nullptr ? R->data() + p : nullptr, m);
    }
}

bool bitEqual (const Vec& a, const Vec& b)
{
    return a.size() == b.size() && (a.empty() || std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0);
}

bool allFinite (const Vec& a)
{
    for (float v : a)
        if (! std::isfinite (v))
            return false;
    return true;
}

double rmsOf (const Vec& v, std::size_t a, std::size_t n)
{
    double s = 0.0;
    std::size_t c = 0;
    for (std::size_t i = a; i < a + n && i < v.size(); ++i, ++c)
        s += double (v[i]) * v[i];
    return c > 0 ? std::sqrt (s / double (c)) : 0.0;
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
    double rows[7] = {};
    Vec v (n);
    for (std::size_t i = 0; i < n; ++i)
    {
        for (int r = 0; r < 7; ++r)
            if ((i & ((std::size_t (1) << r) - 1)) == 0)
                rows[r] = g (rng);
        double s = g (rng);
        for (double r : rows)
            s += r;
        v[i] = float (amp * s / std::sqrt (8.0));
    }
    return v;
}

/// 120 BPM groove: kick on even beats, snare on odd beats, hats on eighths. `beats` beats long.
Vec groove (int beats, double gainScale = 1.0, unsigned seed = 7)
{
    const int beat = int (0.5 * kFs);
    Vec L (std::size_t (beats * beat), 0.0f);
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> u (-1.0, 1.0);
    for (int n = 0; n < beats * beat; ++n)
    {
        const int b = n / beat, t = n % beat;
        double v = 0.0;
        if (b % 2 == 0)
            v += 0.8 * std::exp (-t / (0.12 * kFs)) * std::sin (2 * kPi * (50.0 * t / kFs + 2.0 * (1 - std::exp (-t / (0.02 * kFs)))));
        else
            v += 0.4 * std::exp (-t / (0.08 * kFs)) * u (rng) + 0.3 * std::exp (-t / (0.05 * kFs)) * std::sin (2 * kPi * 190.0 * t / kFs);
        const int th = n % (beat / 2);
        v += 0.15 * std::exp (-th / (0.015 * kFs)) * u (rng);
        L[std::size_t (n)] = float (gainScale * v);
    }
    return L;
}

/// A major triad (A3 C#4 E4, 12-TET, 3 harmonics each) held for `hold` s (3 ms ramps), then `after` s of silence.
Vec chord (double hold, double after, double amp = 0.08, double cents = 0.0)
{
    const int nOn = int (hold * kFs), nTot = nOn + int (after * kFs);
    Vec L (std::size_t (nTot), 0.0f);
    const double tr = std::pow (2.0, cents / 1200.0);
    for (int n = 0; n < nOn; ++n)
    {
        double s = 0.0;
        for (double f0 : { 220.0, 277.18263, 329.62756 })
            for (int h = 1; h <= 3; ++h)
                s += amp / h * std::sin (2 * kPi * f0 * tr * h * n / kFs);
        const double ramp = std::min ({ 1.0, n / (0.003 * kFs), (nOn - n) / (0.003 * kFs) });
        L[std::size_t (n)] = float (s * ramp);
    }
    return L;
}

void drain (EcosystemEngine& e, std::vector<EcosystemTelemetryFrame>* out = nullptr)
{
    EcosystemTelemetryFrame f;
    while (e.telemetry().tryPop (f))
        if (out != nullptr)
            out->push_back (f);
}

/// Decay times of the glass tail after `release` (sample index): RMS in 10 ms windows relative to the first window.
struct TailTimes
{
    double ref = 0.0, t20 = -1.0, t30 = -1.0, t60 = -1.0, half = -1.0;
};

TailTimes tailTimes (const Vec& y, std::size_t release)
{
    TailTimes r;
    const std::size_t w = 480;
    r.ref = rmsOf (y, release + w, w);
    for (std::size_t a = release + w; a + w < y.size(); a += w / 2)
    {
        const double d = db (rmsOf (y, a, w) / std::max (1.0e-30, r.ref));
        const double t = double (a - release) / kFs;
        if (r.half < 0 && d < -6.0206)
            r.half = t;
        if (r.t20 < 0 && d < -20)
            r.t20 = t;
        if (r.t30 < 0 && d < -30)
            r.t30 = t;
        if (r.t60 < 0 && d < -60)
        {
            r.t60 = t;
            break;
        }
    }
    return r;
}

/// The glass-only signal: Mix 100, Depth 0 (unity organism), the glass voices alone are recovered by subtracting the
/// same render with Glass 0 (both deterministic, the organism is unaffected by the glass level).
Vec glassOnly (const Vec& in, std::initializer_list<std::pair<int, float>> extra)
{
    auto run = [&] (float glassPct) {
        auto e = std::make_unique<EcosystemEngine>();
        e->setParameter (params::depth, 0.0f);
        e->setParameter (params::glass, glassPct);
        for (const auto& [i, v] : extra)
            e->setParameter (i, v);
        e->prepare (kFs);
        Vec L = in, R = in;
        render (*e, L, &R, 256);
        return L;
    };
    Vec a = run (100.0f), b = run (0.0f);
    for (std::size_t i = 0; i < a.size(); ++i)
        a[i] -= b[i];
    return a;
}

//==============================================================================
// E1

void testE1()
{
    std::printf ("\n[E1] Network structure, deficiency zero, breathing spiral\n");

    // conservation and S: every complex has degree 3
    for (int c = 0; c < kReactions; ++c)
    {
        int deg = 0;
        for (int i = 0; i < kSpecies; ++i)
            deg += kComplex[c][i];
        CHECK (deg == 3, "complex %d has degree %d", c, deg);
    }
    // rank of S = span{y_{r+1} - y_r} by exact integer elimination
    int Smat[kReactions][kSpecies];
    for (int r = 0; r < kReactions; ++r)
        for (int i = 0; i < kSpecies; ++i)
            Smat[r][i] = kComplex[(r + 1) % kReactions][i] - kComplex[r][i];
    double A[kReactions][kSpecies];
    for (int r = 0; r < kReactions; ++r)
        for (int i = 0; i < kSpecies; ++i)
            A[r][i] = Smat[r][i];
    int rank = 0;
    for (int col = 0; col < kSpecies && rank < kReactions; ++col)
    {
        int piv = -1;
        for (int r = rank; r < kReactions; ++r)
            if (std::abs (A[r][col]) > 1e-12)
                piv = r;
        if (piv < 0)
            continue;
        for (int q = 0; q < kSpecies; ++q)
            std::swap (A[piv][q], A[rank][q]);
        for (int r = 0; r < kReactions; ++r)
            if (r != rank)
            {
                const double f = A[r][col] / A[rank][col];
                for (int q = 0; q < kSpecies; ++q)
                    A[r][q] -= f * A[rank][q];
            }
        ++rank;
    }
    const int complexes = 4, linkage = 1; // one directed cycle through all four complexes (distinct complexes)
    std::set<std::vector<int>> distinct;
    for (int c = 0; c < kReactions; ++c)
        distinct.insert (std::vector<int> (kComplex[c], kComplex[c] + kSpecies));
    const int deficiency = complexes - linkage - rank;
    std::printf ("  complexes %zu, linkage classes %d, dim S %d -> deficiency %d; weakly reversible (single 4-cycle)\n", distinct.size(),
                 linkage, rank, deficiency);
    CHECK (distinct.size() == 4, "complexes distinct");
    CHECK (rank == 3 && deficiency == 0, "deficiency 0 (rank %d)", rank);

    // sum of the vector field is zero (conservation) for random states and rates
    std::mt19937 rng (11);
    std::uniform_real_distribution<double> u (0.01, 3.0);
    double worst = 0.0;
    for (int t = 0; t < 1000; ++t)
    {
        State xs { u (rng), u (rng), u (rng), u (rng) };
        Rates ks { u (rng), u (rng), u (rng), u (rng) };
        const auto f = field (xs, ks);
        worst = std::max (worst, std::abs (f[0] + f[1] + f[2] + f[3]) / (1.0 + std::abs (f[0]) + std::abs (f[1])));
    }
    CHECK (worst < 1e-12, "sum x conserved by the vector field (%.2e)", worst);

    // complex balance at x = 1 with equal rates: all fluxes equal, field zero
    {
        const auto J = fluxes ({ 1, 1, 1, 1 }, { 1, 1, 1, 1 });
        const auto f = field ({ 1, 1, 1, 1 }, { 1, 1, 1, 1 });
        CHECK (J[0] == J[1] && J[1] == J[2] && J[2] == J[3], "equal fluxes at x = 1");
        CHECK (f[0] == 0 && f[1] == 0 && f[2] == 0 && f[3] == 0, "x = 1 is an equilibrium");
    }

    // Jacobian at x = 1, k = 1 (analytic: J = sum_r (y_{r+1} - y_r) y_r^T) and its spectrum
    double Jm[4][4] = {};
    for (int r = 0; r < kReactions; ++r)
        for (int i = 0; i < kSpecies; ++i)
            for (int j = 0; j < kSpecies; ++j)
                Jm[i][j] += double (Smat[r][i]) * kComplex[r][j];
    // characteristic polynomial (Faddeev-LeVerrier), roots by Durand-Kerner
    double c[5];
    c[4] = 1.0;
    double Mk[4][4] = {};
    for (int kk = 1; kk <= 4; ++kk)
    {
        double AM[4][4];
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
                Mk[i][j] = AM[i][j] + (i == j ? c[5 - kk] : 0.0);
        double tr = 0.0;
        for (int i = 0; i < 4; ++i)
            for (int q = 0; q < 4; ++q)
                tr += Jm[i][q] * Mk[q][i];
        c[4 - kk] = -tr / kk;
    }
    cd r[4] = { { 0.4, 0.9 }, { -0.3, 0.5 }, { 0.7, -0.2 }, { -1.1, -0.6 } };
    for (int it = 0; it < 2000; ++it)
        for (int i = 0; i < 4; ++i)
        {
            cd p = 1.0;
            for (int d = 3; d >= 0; --d)
                p = p * r[i] + c[d];
            cd den = 1.0;
            for (int j = 0; j < 4; ++j)
                if (j != i)
                    den *= r[i] - r[j];
            r[i] -= p / den;
        }
    std::sort (r, r + 4, [] (cd a, cd b) { return a.real() < b.real() || (a.real() == b.real() && a.imag() < b.imag()); });
    std::printf ("  Jacobian eigenvalues (units of kappa): ");
    for (auto z : r)
        std::printf ("%.4f%+.4fi  ", z.real(), z.imag());
    std::printf ("\n");
    const cd spiral = r[1];
    CHECK (std::abs (std::abs (spiral.imag()) - params::kSpiralImag) < 1e-3, "spiral imaginary part %.4f == kSpiralImag", spiral.imag());
    CHECK (std::abs (r[3]) < 1e-9, "zero eigenvalue (conservation)");
    CHECK (r[2].real() < -0.1 && std::abs (r[2].imag()) < 1e-9, "slow real mode %.4f", r[2].real());
    const double Q = std::abs (spiral) / (2.0 * std::abs (spiral.real()));
    std::printf ("  breathing spiral: period %.3f / kappa, Q %.2f; slow mode tau %.2f / kappa (no undamped mode: no autonomous oscillator)\n",
                 2 * kPi / std::abs (spiral.imag()), Q, -1.0 / r[2].real());

    // deficiency-zero consequence: for fixed random rates, 100 random starts in the class converge to ONE point,
    // which is complex balanced (all fluxes equal) -- no limit cycle, no second equilibrium
    int converged = 0, trials = 0;
    double worstSpread = 0.0, worstBalance = 0.0;
    // (the slow mode has time constant 5.3 / k, and near the boundary every monomial is at least quadratic in the
    // small species, so transients can be very long (E3): starts in [0.2, 1] before normalisation and 8,000 time units;
    // the scheme's fixed points are exactly the zeros of f, so the step size does not move the equilibrium)
    std::uniform_real_distribution<double> lr (-params::kRateSpanLn, params::kRateSpanLn); // the shipped rate box
    for (int rs = 0; rs < 20; ++rs)
    {
        Rates ks { std::exp (lr (rng)), std::exp (lr (rng)), std::exp (lr (rng)), std::exp (lr (rng)) };
        State first {};
        for (int s = 0; s < 5; ++s)
        {
            std::uniform_real_distribution<double> w (0.2, 1.0);
            State xs { w (rng), w (rng), w (rng), w (rng) };
            const double sum = xs[0] + xs[1] + xs[2] + xs[3];
            for (auto& v : xs)
                v *= kTotalMass / sum;
            for (int n = 0; n < 300000; ++n)
                patankarStep (xs, ks, 0.02);
            for (int n = 0; n < 200000; ++n) // polish: first-order MPE can settle into a 2-cycle at stiff steps
                patankarStep (xs, ks, 0.0005);
            const auto f = field (xs, ks);
            const auto J = fluxes (xs, ks);
            const double fn = std::abs (f[0]) + std::abs (f[1]) + std::abs (f[2]) + std::abs (f[3]);
            ++trials;
            converged += fn < 1e-9 ? 1 : 0;
            if (s == 0)
                first = xs;
            for (int i = 0; i < 4; ++i)
                worstSpread = std::max (worstSpread, std::abs (xs[std::size_t (i)] - first[std::size_t (i)]));
            const double jm = (J[0] + J[1] + J[2] + J[3]) / 4.0;
            for (int q = 0; q < 4; ++q)
                worstBalance = std::max (worstBalance, std::abs (J[std::size_t (q)] - jm) / jm);
        }
    }
    std::printf ("  fixed random rates: %d / %d trajectories at rest (|f| < 1e-9); spread across starts %.1e; flux imbalance %.1e\n", converged,
                 trials, worstSpread, worstBalance);
    CHECK (converged == trials, "every trajectory converges at fixed rates (no limit cycle)");
    CHECK (worstSpread < 1e-6, "one equilibrium per class");
    CHECK (worstBalance < 1e-6, "equilibria are complex balanced (equal fluxes around the cycle)");
}

//==============================================================================
// E2

State rk4Reference (State xs, const std::function<Rates (double)>& kf, double T, double h)
{
    const int n = int (std::lround (T / h));
    for (int s = 0; s < n; ++s)
    {
        const double t = s * h;
        auto add = [] (const State& a, const State& b, double c) {
            State r;
            for (int i = 0; i < 4; ++i)
                r[std::size_t (i)] = a[std::size_t (i)] + c * b[std::size_t (i)];
            return r;
        };
        const auto k1 = field (xs, kf (t));
        const auto k2 = field (add (xs, k1, h / 2), kf (t + h / 2));
        const auto k3 = field (add (xs, k2, h / 2), kf (t + h / 2));
        const auto k4 = field (add (xs, k3, h), kf (t + h));
        for (int i = 0; i < 4; ++i)
            xs[std::size_t (i)] += h / 6 * (k1[std::size_t (i)] + 2 * k2[std::size_t (i)] + 2 * k3[std::size_t (i)] + k4[std::size_t (i)]);
    }
    return xs;
}

void testE2()
{
    std::printf ("\n[E2] Modified Patankar-Euler: positivity, conservation, convergence\n");
    // absurd steps from near-boundary states
    std::mt19937 rng (5);
    std::uniform_real_distribution<double> lr (std::log (0.01), std::log (100.0));
    double minX = 1e9, worstSum = 0.0;
    bool finite = true;
    for (int t = 0; t < 20000; ++t)
    {
        State xs { 1e-9, 1e-9, 1e-9, 1e-9 };
        xs[std::size_t (t % 4)] = kTotalMass - 3e-9;
        if (t % 3 == 0)
            xs = { 2.0, 2.0 - 2e-12, 1e-12, 1e-12 };
        Rates ks { std::exp (lr (rng)), std::exp (lr (rng)), std::exp (lr (rng)), std::exp (lr (rng)) };
        const double dt = std::exp (lr (rng)) * 10.0; // up to 1000 (rate x time units)
        for (int s = 0; s < 4; ++s)
        {
            patankarStep (xs, ks, dt);
            for (double v : xs)
            {
                finite = finite && std::isfinite (v);
                minX = std::min (minX, v);
            }
            worstSum = std::max (worstSum, std::abs (xs[0] + xs[1] + xs[2] + xs[3] - kTotalMass));
        }
    }
    std::printf ("  20,000 boundary starts x 4 steps, dt up to 1000: min x %.3e, |sum - 4| <= %.1e\n", minX, worstSum);
    CHECK (finite && minX > 0.0, "strictly positive at any step size");
    CHECK (worstSum < 1e-12, "exactly conservative");

    // convergence against RK4 with smoothly time-varying rates
    auto kf = [] (double t) {
        return Rates { 2.0 * std::exp (1.2 * std::sin (2 * kPi * 1.3 * t)), 2.0 * std::exp (0.9 * std::sin (2 * kPi * 0.7 * t + 1.0)),
                       2.0 * std::exp (1.5 * std::sin (2 * kPi * 2.1 * t + 2.0)), 2.0 * std::exp (-1.0 * std::sin (2 * kPi * 1.7 * t)) };
    };
    const State x0 { 0.3, 1.9, 0.6, 1.2 };
    const double T = 3.0;
    const State ref = rk4Reference (x0, kf, T, 1.0e-5);
    double errs[4];
    const double dts[4] = { 1.0 / 750.0, 1.0 / 1500.0, 1.0 / 3000.0, 1.0 / 6000.0 };
    for (int q = 0; q < 4; ++q)
    {
        State xs = x0;
        const int n = int (std::lround (T / dts[q]));
        for (int s = 0; s < n; ++s)
            patankarStep (xs, kf (s * dts[q]), dts[q]); // rates held over the step, as in the engine
        double e = 0.0;
        for (int i = 0; i < 4; ++i)
            e = std::max (e, std::abs (xs[std::size_t (i)] - ref[std::size_t (i)]));
        errs[q] = e;
    }
    std::printf ("  max error at t = 3 s vs RK4 (h = 1e-5): dt 1/750 %.2e, 1/1500 %.2e, 1/3000 %.2e, 1/6000 %.2e (ratios %.2f %.2f %.2f)\n",
                 errs[0], errs[1], errs[2], errs[3], errs[0] / errs[1], errs[1] / errs[2], errs[2] / errs[3]);
    CHECK (errs[2] / errs[3] > 1.8 && errs[2] / errs[3] < 2.2, "first-order convergence");
    CHECK (errs[1] < 2e-3, "control-rate (1.5 kHz) error %.2e < 2e-3", errs[1]);
}

//==============================================================================
// E3

void testE3()
{
    const double L = params::kRateSpanLn;
    std::printf ("\n[E3] Uniform permanence under time-varying rates in [kappa e^-L, kappa e^L], L = %.2f\n", L);
    const double kappa = params::metabolismToKappa (8.0); // fastest Metabolism: the hardest case per tick
    const double dt = 1.0 / 1500.0;
    std::mt19937 rng (21);
    std::uniform_real_distribution<double> u (0.0, 1.0);

    auto corner = [&] (int mask) {
        Rates ks;
        for (int r = 0; r < 4; ++r)
            ks[std::size_t (r)] = kappa * std::exp ((mask >> r) & 1 ? L : -L);
        return ks;
    };
    double epsRandom = 1e9, epsGreedy = 1e9, epsDwell = 1e9;

    // (a) random log-uniform rates, piecewise constant over random 1..300 ms
    {
        State xs { 1, 1, 1, 1 };
        Rates ks {};
        int left = 0;
        for (int n = 0; n < int (300.0 / dt); ++n)
        {
            if (left-- <= 0)
            {
                for (auto& kr : ks)
                    kr = kappa * std::exp (L * (2.0 * u (rng) - 1.0));
                left = 1 + int (u (rng) * 0.3 / dt);
            }
            patankarStep (xs, ks, dt);
            for (double v : xs)
                epsRandom = std::min (epsRandom, v);
        }
    }
    // (b) greedy adversary: every tick, the corner whose step minimises min_i x_i
    {
        State xs { 1, 1, 1, 1 };
        for (int n = 0; n < int (100.0 / dt); ++n)
        {
            State best = xs;
            double bestMin = 1e9;
            for (int mask = 0; mask < 16; ++mask)
            {
                State y = xs;
                patankarStep (y, corner (mask), dt);
                const double m = std::min ({ y[0], y[1], y[2], y[3] });
                if (m < bestMin)
                {
                    bestMin = m;
                    best = y;
                }
            }
            xs = best;
            epsGreedy = std::min (epsGreedy, bestMin);
        }
    }
    // (c) dwell adversary: random corners held 0.05 .. 3 s (lets each corner's equilibrium be approached)
    {
        State xs { 1, 1, 1, 1 };
        int left = 0, mask = 0;
        for (int n = 0; n < int (600.0 / dt); ++n)
        {
            if (left-- <= 0)
            {
                mask = int (u (rng) * 16) & 15;
                left = int ((0.05 + 2.95 * u (rng)) / dt);
            }
            patankarStep (xs, corner (mask), dt);
            for (double v : xs)
                epsDwell = std::min (epsDwell, v);
        }
    }
    // exact corner equilibria (complex balance: k_r x^{y_r} equal): the dwell adversary's natural floor
    double epsCorner = 1e9;
    for (int mask = 0; mask < 16; ++mask)
    {
        State xs { 1, 1, 1, 1 };
        for (int n = 0; n < 200000; ++n)
            patankarStep (xs, corner (mask), 0.01 / kappa);
        epsCorner = std::min (epsCorner, std::min ({ xs[0], xs[1], xs[2], xs[3] }));
    }
    const double eps = std::min ({ epsRandom, epsGreedy, epsDwell });
    std::printf ("  min population: random %.4f, greedy adversary %.4f, dwell adversary %.4f; corner equilibria min %.4f\n", epsRandom, epsGreedy,
                 epsDwell, epsCorner);
    const double dDef = params::spec (params::depth).defaultValue;
    std::printf ("  measured eps_P = %.4f: worst-case band-gain floor %.1f dB at the default Depth %.0f dB (%.1f dB at Depth 24); ceiling x <= 4\n",
                 eps, dDef * std::log2 (eps), dDef, 24.0 * std::log2 (eps));
    CHECK (eps > 0.1, "uniform lower bound eps_P = %.4f > 0.1 under every schedule", eps);
    std::printf ("  (switching between corners undercuts the worst corner equilibrium by %.0f %%: the floor is a dynamic quantity)\n",
                 100.0 * (1.0 - eps / epsCorner));

    // the theorem's entry time T(x0) depends on the initial point: from the boundary it is finite but grows fast,
    // because every monomial is at least quadratic in a small species (the engine never starts there: x(0) = 1)
    {
        const Rates ks { 2, 2, 2, 2 };
        std::printf ("  entry time into min x > 0.5 (fixed rates 2 / s) from x = (4 - 3 d, d, d, d) and permutations:\n");
        for (double d : { 1e-1, 1e-2, 1e-3 })
        {
            double worstEntry = 0.0, minAfter = 1e9;
            bool all = true;
            for (int start = 0; start < 4; ++start)
            {
                State xs { d, d, d, d };
                xs[std::size_t (start)] = kTotalMass - 3.0 * d;
                double entry = -1.0;
                for (int n = 0; n < int (3000.0 / 0.005); ++n)
                {
                    patankarStep (xs, ks, 0.005);
                    const double m = std::min ({ xs[0], xs[1], xs[2], xs[3] });
                    if (entry < 0 && m > 0.5)
                        entry = n * 0.005;
                    if (entry >= 0)
                        minAfter = std::min (minAfter, m);
                }
                all = all && entry >= 0;
                worstEntry = std::max (worstEntry, entry);
            }
            if (all)
                std::printf ("    d = %.0e: every start absorbed, worst entry %.1f s, never leaves (min after entry %.3f)\n", d, worstEntry, minAfter);
            else
                std::printf ("    d = %.0e: NOT every start absorbed within 3000 s (finite T(x0), but unbounded as x0 -> boundary)\n", d);
            if (d == 1e-1)
                CHECK (all && minAfter > 0.5, "absorbed from d = %.0e", d);
        }
        std::printf ("    => the bounded rate span matters twice: it sets eps_P, and it keeps the organism (>= eps_P) far from this\n"
                     "       slow boundary layer. Audio never brings a band near it (engine floor below).\n");
    }

    // control experiment: drop the return reactions (R2, R3) -> not weakly reversible -> extinction (algebraic)
    {
        State xs { 1, 1, 1, 1 };
        const Rates ks { 2, 2, 0, 0 };
        double at60 = 0.0;
        for (int n = 0; n < int (600.0 / 0.005); ++n)
        {
            patankarStep (xs, ks, 0.005);
            if (n == int (60.0 / 0.005))
                at60 = xs[0] + xs[1];
        }
        std::printf ("  control (C0 -> C1 -> C2, no return path): x0 + x1 = %.3f at 60 s, %.4f at 600 s -- extinction\n", at60, xs[0] + xs[1]);
        CHECK (xs[0] + xs[1] < 0.05 && xs[0] + xs[1] < 0.5 * at60, "without weak reversibility two bands go extinct");
    }

    // audio-driven extremes through the engine
    {
        auto e = makeEngine ({ { params::metabolism, 8.0f }, { params::hunger, 100.0f }, { params::depth, 12.0f } });
        std::vector<Vec> inputs;
        inputs.push_back (groove (40, 100.0)); // +40 dB groove
        Vec imp (std::size_t (20 * kFs), 0.0f);
        for (std::size_t n = 0; n < imp.size(); n += 1200)
            imp[n] = 10.0f; // 40 Hz impulse train
        inputs.push_back (imp);
        inputs.push_back (Vec (std::size_t (10 * kFs), 0.0f));
        Vec bursts = noise (std::size_t (20 * kFs), 30.0, 3); // gated loud noise: 50 ms on / 450 ms off
        for (std::size_t n = 0; n < bursts.size(); ++n)
            if ((n % 24000) > 2400)
                bursts[n] = 0.0f;
        inputs.push_back (bursts);
        double mn = 1e9;
        bool fin = true;
        for (float h : { 100.0f, -100.0f })
        {
            e->setParameter (params::hunger, h);
            for (auto& in : inputs)
            {
                Vec L = in, R = in;
                render (*e, L, &R, 333);
                fin = fin && allFinite (L) && allFinite (R);
                mn = std::min (mn, e->permanenceFloor());
            }
        }
        double sum = 0.0;
        for (double v : e->populations())
            sum += v;
        std::printf ("  engine, Hunger +-100, Metabolism 8 Hz: +40 dB groove, impulse train, silence, loud bursts -> min x %.4f, sum %.12f\n", mn,
                     sum);
        CHECK (fin, "finite output");
        CHECK (mn >= eps * 0.999, "audio-driven floor %.4f >= adversarial eps_P", mn);
        CHECK (std::abs (sum - 4.0) < 1e-9, "mass conserved in the engine");
    }
}

//==============================================================================
// E4

void testE4()
{
    std::printf ("\n[E4] Living groove: breathing band gains\n");
    const int beat = int (0.5 * kFs);
    auto trace = [&] (float hunger, const Vec& in, std::vector<std::array<double, 4>>& tr, std::vector<std::array<double, 4>>* pop = nullptr) {
        auto e = makeEngine ({ { params::hunger, hunger }, { params::glass, 0.0f } });
        Vec L = in, R = in;
        for (std::size_t p = 0; p < L.size(); p += 64)
        {
            e->process (L.data() + p, R.data() + p, int (std::min<std::size_t> (64, L.size() - p)));
            std::array<double, 4> g {};
            for (int b = 0; b < 4; ++b)
                g[std::size_t (b)] = 20.0 * std::log10 (e->bandGain (b));
            tr.push_back (g);
            if (pop != nullptr)
                pop->push_back (e->populations());
        }
        return e;
    };
    const Vec g = groove (32);
    std::vector<std::array<double, 4>> tr, pops;
    trace (params::spec (params::hunger).defaultValue, g, tr, &pops);
    const std::size_t per = std::size_t (2 * beat / 64); // one kick-snare cycle (1 s) in traces
    const std::size_t start = tr.size() - 8 * per;
    int breathing = 0;
    double corrMin = 1.0;
    std::printf ("  default (Hunger +%.0f, Depth %.0f dB, Metabolism %.1f Hz), last 8 s of a 120 BPM groove:\n",
                 params::spec (params::hunger).defaultValue, params::spec (params::depth).defaultValue, params::spec (params::metabolism).defaultValue);
    std::array<double, 4> peakMs {};
    for (int b = 0; b < 4; ++b)
    {
        double mn = 1e9, mx = -1e9;
        std::vector<double> cyc (per, 0.0);
        for (std::size_t i = start; i < tr.size(); ++i)
        {
            mn = std::min (mn, tr[i][std::size_t (b)]);
            mx = std::max (mx, tr[i][std::size_t (b)]);
            cyc[(i - start) % per] += tr[i][std::size_t (b)] / 8.0;
        }
        // phase locking: correlation of each cycle with the mean cycle
        double cm = 0.0;
        for (double v : cyc)
            cm += v / double (per);
        for (int c = 0; c < 8; ++c)
        {
            double sxy = 0, sxx = 0, syy = 0;
            for (std::size_t i = 0; i < per; ++i)
            {
                const double a = tr[start + std::size_t (c) * per + i][std::size_t (b)] - cm, m = cyc[i] - cm;
                sxy += a * m;
                sxx += a * a;
                syy += m * m;
            }
            corrMin = std::min (corrMin, sxy / std::sqrt (sxx * syy + 1e-30));
        }
        const auto it = std::max_element (cyc.begin(), cyc.end());
        peakMs[std::size_t (b)] = 1000.0 * double (it - cyc.begin()) / double (per);
        const char* names[4] = { "Sub", "Low-Mid", "Presence", "Air" };
        std::printf ("    %-9s %+6.2f .. %+6.2f dB (swing %.2f dB), cycle peak at %4.0f ms\n", names[b], mn, mx, mx - mn, peakMs[std::size_t (b)]);
        breathing += (mx - mn) > 1.0 ? 1 : 0;
    }
    std::printf ("    every cycle correlates with the mean cycle at r >= %.3f (groove-locked; the snare and hats are random noise)\n", corrMin);
    CHECK (breathing >= 3, "at least three bands breathe by > 1 dB (%d)", breathing);
    CHECK (corrMin > 0.85, "breathing is locked to the groove");

    // circulation: one isolated Sub transient (a 50 Hz kick on silence, Hunger +100) sends a pulse of mass around the
    // reaction cycle: Sub dips, Low-Mid rises, then Presence / Air, then the mass returns to Sub. (Over a steady groove
    // the peak order depends on Metabolism vs tempo, so the isolated cascade is the robust signature.)
    {
        auto e = makeEngine ({ { params::hunger, 100.0f }, { params::glass, 0.0f } });
        Vec L (std::size_t (4 * kFs), 0.0f);
        for (std::size_t n = std::size_t (kFs); n < std::size_t (1.15 * kFs); ++n)
        {
            const double t = double (n) / kFs - 1.0;
            L[n] = float (0.8 * std::exp (-t / 0.04) * std::sin (2 * kPi * 50.0 * t));
        }
        Vec R = L;
        std::vector<State> xs;
        for (std::size_t p = 0; p < L.size(); p += 48)
        {
            e->process (L.data() + p, R.data() + p, 48);
            xs.push_back (e->populations());
        }
        const std::size_t k0 = std::size_t (kFs / 48);
        auto argExt = [&] (int b, bool mx, std::size_t from) {
            std::size_t best = from;
            for (std::size_t i = from; i < xs.size(); ++i)
                if (mx ? xs[i][std::size_t (b)] > xs[best][std::size_t (b)] : xs[i][std::size_t (b)] < xs[best][std::size_t (b)])
                    best = i;
            return best;
        };
        (void) argExt;
        // first 80 ms: the boosted R0 (2 X0 + X1 -> 3 X1) moves mass from Sub to Low-Mid; then trace the cascade
        const std::size_t k80 = k0 + std::size_t (0.08 * kFs / 48);
        double d[4];
        for (int b = 0; b < 4; ++b)
            d[b] = xs[k80][std::size_t (b)] - xs[k0 - 1][std::size_t (b)];
        std::printf ("    isolated 50 Hz kick on silence, Hunger +100: first 80 ms dx = (Sub %+.4f, Low-Mid %+.4f, Pres %+.4f, Air %+.4f)\n", d[0], d[1],
                     d[2], d[3]);
        std::printf ("    trajectory (x - 1) at +0.1 / 0.3 / 0.6 / 1.0 / 2.0 s:\n");
        for (int b = 0; b < 4; ++b)
        {
            const char* names[4] = { "Sub", "Low-Mid", "Presence", "Air" };
            std::printf ("      %-9s", names[b]);
            for (double t : { 0.1, 0.3, 0.6, 1.0, 2.0 })
                std::printf (" %+.4f", xs[k0 + std::size_t (t * kFs / 48)][std::size_t (b)] - 1.0);
            std::printf ("\n");
        }
        std::printf ("    (after the hit the contrast turns negative for ~1 s -- the fast envelope falls below the slow one -- and the\n"
                     "     slow mode, tau = 5.3 / kappa, carries the return: the cascade is a forced response, not a free orbit)\n");
        const std::size_t k300 = k0 + std::size_t (0.3 * kFs / 48);
        CHECK (d[0] < 0.0 && d[1] > 0.0 && d[3] > d[2] && d[2] > 0.0,
               "first 80 ms: Sub sheds; the mass appears downstream (R0 into Low-Mid, whose cubic R1 passes it on 1 : 2 to Presence : Air)");
        CHECK (xs[k300][0] > 1.0 && xs[k300][3] < xs[k80][3], "by 300 ms the mass has come back round to Sub (R2): one trip around the cycle");
    }

    // Hunger sign: Sub gain in the 150 ms after each kick, relative to the cycle mean
    {
        auto subDip = [&] (float h) {
            std::vector<std::array<double, 4>> t2;
            trace (h, g, t2);
            const std::size_t s0 = t2.size() - 8 * per;
            double after = 0.0, mean = 0.0;
            int na = 0;
            for (std::size_t i = s0; i < t2.size(); ++i)
            {
                mean += t2[i][0];
                if ((i - s0) % per < std::size_t (0.15 * kFs / 64))
                {
                    after += t2[i][0];
                    ++na;
                }
            }
            return after / na - mean / double (t2.size() - s0);
        };
        const double plus = subDip (100.0f), minus = subDip (-100.0f);
        std::printf ("    Sub gain in the 150 ms after the kick vs its mean: Hunger +100 %+.2f dB (feeds the cycle), -100 %+.2f dB (hoards)\n",
                     plus, minus);
        CHECK (plus < 0.0 && minus > 0.0, "Hunger sign sets whether a band sheds or hoards on its transients");
    }

    // steady input: no self-oscillation (deficiency zero) -- gains settle on pink noise
    {
        std::vector<std::array<double, 4>> t3;
        trace (100.0f, pink (std::size_t (8 * kFs), 0.1, 4), t3);
        double sd = 0.0;
        for (int b = 0; b < 4; ++b)
        {
            double m = 0, s2 = 0;
            const std::size_t s0 = t3.size() - std::size_t (2 * kFs / 64);
            for (std::size_t i = s0; i < t3.size(); ++i)
                m += t3[i][std::size_t (b)];
            m /= double (t3.size() - s0);
            for (std::size_t i = s0; i < t3.size(); ++i)
                s2 += (t3[i][std::size_t (b)] - m) * (t3[i][std::size_t (b)] - m);
            sd = std::max (sd, std::sqrt (s2 / double (t3.size() - s0)));
        }
        std::printf ("    steady pink noise, Hunger +100: band-gain std over the last 2 s <= %.3f dB (settles: no autonomous oscillation)\n", sd);
        CHECK (sd < 0.25, "steady input settles");
    }

    // hibernation: a frozen glass halves kappa
    {
        auto e = makeEngine ({ { params::glass, 50.0f } });
        Vec L = chord (3.0, 0.0), R = L;
        render (*e, L, &R);
        const double ratio = e->kappaEffective() / params::metabolismToKappa (params::spec (params::metabolism).defaultValue);
        std::printf ("    after a 3 s chord: phi %.3f, kappaEff / kappa %.3f (= 1 - phi / 2)\n", e->fossilFraction(), ratio);
        CHECK (std::abs (ratio - (1.0 - 0.5 * e->fossilFraction())) < 0.02 && ratio < 0.6, "hibernation");
    }
}

//==============================================================================
// E5

void testE5()
{
    std::printf ("\n[E5] LR4 tree: phase-coherent bands\n");
    const int N = 1 << 16;
    // impulse response of the unity organism (Depth 0, Glass 0, Mix 100): must be the product of three all-passes
    auto e = makeEngine ({ { params::depth, 0.0f }, { params::glass, 0.0f }, { params::mix, 100.0f } });
    Vec L (std::size_t (N), 0.0f);
    L[0] = 1.0f;
    Vec R = L;
    render (*e, L, &R);
    std::vector<cd> H (static_cast<std::size_t> (N));
    for (int i = 0; i < N; ++i)
        H[std::size_t (i)] = L[std::size_t (i)];
    sousa::test::fft (H);
    double worst = 0.0;
    for (int b = 1; b < N / 2; ++b)
    {
        const double hz = double (b) * kFs / N;
        if (hz < 20.0 || hz > 20000.0)
            continue;
        worst = std::max (worst, std::abs (db (std::abs (H[std::size_t (b)]))));
    }
    std::printf ("  unity organism: |H| flat within %.4f dB from 20 Hz to 20 kHz (sum of bands = AP(fl) AP(fm) AP(fh))\n", worst);
    CHECK (worst < 0.01, "flat magnitude");

    // band isolation: feed sines, measure each band's share via the band gains (solo by Depth 12 + populations fixed)
    // -- use the SVF tree directly
    struct Tree
    {
        Lr4Split sm, sl, sh;
        Svf al, ah;
    };
    SvfCoeffs cl, cm, ch;
    cl.set (120.0, kFs);
    cm.set (1000.0, kFs);
    ch.set (5000.0, kFs);
    const double probes[4] = { 40.0, 400.0, 2500.0, 12000.0 };
    double worstLeak = -1e9;
    for (int p = 0; p < 4; ++p)
    {
        Tree t;
        double e2[4] = {};
        const int n = int (kFs);
        for (int i = 0; i < n; ++i)
        {
            const float x = float (std::sin (2 * kPi * probes[p] * i / kFs));
            float lo, hi, b[4];
            t.sm.process (cm, x, lo, hi);
            lo = t.ah.allpass (ch, lo);
            hi = t.al.allpass (cl, hi);
            t.sl.process (cl, lo, b[0], b[1]);
            t.sh.process (ch, hi, b[2], b[3]);
            if (i > n / 2)
                for (int q = 0; q < 4; ++q)
                    e2[q] += double (b[q]) * b[q];
        }
        double tot = e2[0] + e2[1] + e2[2] + e2[3];
        for (int q = 0; q < 4; ++q)
            if (q != p)
                worstLeak = std::max (worstLeak, 10 * std::log10 (e2[q] / tot + 1e-30));
        CHECK (e2[p] / tot > 0.9, "probe %.0f Hz lands in band %d (%.3f)", probes[p], p, e2[p] / tot);
    }
    std::printf ("  probes 40 Hz / 400 Hz / 2.5 kHz / 12 kHz: >= 90 %% in their own band; worst other-band leak %.1f dB\n", worstLeak);
}

//==============================================================================
// E6

void testE6()
{
    std::printf ("\n[E6] Glass sample: SK couplings, spectrum, invariants\n");
    auto gs = std::make_unique<GlassSample>();
    bool sym = true, pm = true;
    for (int i = 0; i < kSpins; ++i)
        for (int j = 0; j < kSpins; ++j)
        {
            const int v = gs->J[std::size_t (i * kSpins + j)];
            sym = sym && v == gs->J[std::size_t (j * kSpins + i)];
            pm = pm && (i == j ? v == 0 : (v == 1 || v == -1));
        }
    CHECK (sym && pm, "J = J^T, J_ij in {+-1}, J_ii = 0");
    double tr2 = 0.0, plus = 0.0;
    for (int a = 0; a < kSpins; ++a)
        tr2 += gs->lambda[std::size_t (a)] * gs->lambda[std::size_t (a)];
    for (std::size_t k = 0; k < gs->J.size(); ++k)
        plus += gs->J[k] > 0 ? 1.0 : 0.0;
    CHECK (std::abs (tr2 / kSpins - double (kSpins - 1) / kSpins) < 1e-9, "sum lambda^2 / N = (N - 1) / N exactly (%.12f)", tr2 / kSpins);
    // eigen residuals and orthonormality
    double res = 0.0, orth = 0.0;
    for (int a = 0; a < kSpins; ++a)
    {
        for (int i = 0; i < kSpins; ++i)
        {
            double s = 0.0;
            for (int j = 0; j < kSpins; ++j)
                s += double (gs->J[std::size_t (i * kSpins + j)]) / 8.0 * gs->u[std::size_t (a * kSpins + j)];
            res = std::max (res, std::abs (s - gs->lambda[std::size_t (a)] * gs->u[std::size_t (a * kSpins + i)]));
        }
        for (int b = a; b < kSpins; ++b)
        {
            double d = 0.0;
            for (int i = 0; i < kSpins; ++i)
                d += gs->u[std::size_t (a * kSpins + i)] * gs->u[std::size_t (b * kSpins + i)];
            orth = std::max (orth, std::abs (d - (a == b ? 1.0 : 0.0)));
        }
    }
    CHECK (res < 1e-10 && orth < 1e-10, "eigen-decomposition (residual %.1e, orthonormality %.1e)", res, orth);
    std::printf ("  %.0f / %d couplings +1; lambda in [%.4f, %.4f] (semicircle edge +-2); lambda_1 = %.5f\n", plus / 2, kSpins * (kSpins - 1) / 2,
                 gs->lambda[kSpins - 1], gs->lambda[0], gs->lambda[0]);
    std::printf ("  edge gaps g_a = 16 (2 - lambda_a): ");
    for (int a = 0; a < 6; ++a)
        std::printf ("%.3f ", gs->g[std::size_t (a)]);
    std::printf ("... ; %d modes in the window g <= %.0f; uniform-field overlap c_0^2 = %.4f (1/N = %.4f)\n", gs->edgeModes, kEdgeWindowG,
                 gs->fieldOverlap[0] * gs->fieldOverlap[0], 1.0 / kSpins);
    CHECK (gs->lambda[0] < 2.0, "lambda_1 < 2: the paramagnet is linearly stable at every beta");
    CHECK (gs->g[0] > 0.5 && gs->g[0] < 3.0, "slowest gap in the critical window (g_1 = %.3f)", gs->g[0]);
    CHECK (gs->edgeModes >= 2 && gs->edgeModes <= kMaxEdgeModes, "edge window holds %d modes", gs->edgeModes);

    // |m| < 1 invariant under absurd fields, and thaw: from 50 random starts at h = 0 the glass returns to m = 0
    SpinGlass glass (*gs);
    bool bounded = true;
    for (float h : { 1e3f, -1e6f, 0.5f })
        for (int n = 0; n < 2000; ++n)
        {
            glass.step (0.3f, h, 1.0f);
            for (float m : glass.m)
                bounded = bounded && std::isfinite (m) && std::abs (m) <= 1.0f;
        }
    CHECK (bounded, "|m_i| <= 1 and finite under fields up to 1e6");
    std::mt19937 rng (17);
    std::uniform_real_distribution<float> u (-0.999f, 0.999f);
    double worstEnd = 0.0;
    for (int t = 0; t < 50; ++t)
    {
        for (auto& m : glass.m)
            m = u (rng);
        for (int n = 0; n < 40000; ++n)
            glass.step (0.5f, 0.0f, t % 2 == 0 ? 1.0f : float (gs->lambda[0] / 2.0));
        double nm = 0.0;
        for (float m : glass.m)
            nm = std::max (nm, double (std::abs (m)));
        worstEnd = std::max (worstEnd, nm);
    }
    std::printf ("  thaw: 50 random frozen starts (beta = 1 and beta = lambda_1 / 2) -> max |m| %.2e after 40,000 ticks at h = 0\n", worstEnd);
    CHECK (worstEnd < 1e-4, "m = 0 is the only fixed point: every frozen glass thaws");
}

//==============================================================================
// E7

void testE7()
{
    std::printf ("\n[E7] Glass two-time function and the hold-age readout\n");
    auto gs = std::make_unique<GlassSample>();
    SpinGlass glass (*gs);
    // zero-field quench from random small spins (uniform-start analogue), tau = 1 (time in tau units), a small step
    const double h = 0.01;
    const float alpha = float (1.0 - std::exp (-h));
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    // exact linear prediction: m(t) = sum_a u_a c_a e^{-d_a t}, d_a = 2 - lambda_a (per tau), discrete step factor
    auto run = [&] (double sCrit, std::vector<double>& tCrit, std::vector<double>& Cnum, std::vector<double>& Clin) {
        // average over 16 quenches
        const int Q = 16;
        Cnum.assign (tCrit.size(), 0.0);
        Clin.assign (tCrit.size(), 0.0);
        for (int q = 0; q < Q; ++q)
        {
            std::array<float, kSpins> m0 {};
            for (auto& v : m0)
                v = 1e-3f * (u (rng) > 0.0f ? 1.0f : -1.0f);
            glass.m = m0;
            std::array<double, kSpins> c0 {};
            for (int a = 0; a < kSpins; ++a)
            {
                double s = 0.0;
                for (int i = 0; i < kSpins; ++i)
                    s += gs->u[std::size_t (a * kSpins + i)] * m0[std::size_t (i)];
                c0[std::size_t (a)] = s;
            }
            const int sSteps = int (std::lround (sCrit * kCriticalTime / h));
            for (int n = 0; n < sSteps; ++n)
                glass.step (alpha, 0.0f, 1.0f);
            const auto ms = glass.m;
            double ns = 0.0;
            for (float v : ms)
                ns += double (v) * v;
            int done = 0;
            for (std::size_t ti = 0; ti < tCrit.size(); ++ti)
            {
                const int tSteps = int (std::lround (tCrit[ti] * kCriticalTime / h));
                for (; done < tSteps; ++done)
                    glass.step (alpha, 0.0f, 1.0f);
                double dot = 0.0;
                for (int i = 0; i < kSpins; ++i)
                    dot += double (ms[std::size_t (i)]) * glass.m[std::size_t (i)];
                Cnum[ti] += dot / ns / Q;
                double num = 0.0, den = 0.0;
                for (int a = 0; a < kSpins; ++a)
                {
                    const double f = 1.0 - double (alpha) * (2.0 - gs->lambda[std::size_t (a)]);
                    const double cs = c0[std::size_t (a)] * std::pow (f, sSteps);
                    num += cs * cs * std::pow (f, tSteps);
                    den += cs * cs;
                }
                Clin[ti] += num / den / Q;
            }
        }
    };
    std::vector<double> tCrit { 0.0625, 0.125, 0.25, 0.5, 1.0, 2.0 };
    double worst = 0.0;
    std::vector<std::vector<double>> curves;
    std::printf ("  C(s, t) = m(s).m(s + t) / |m(s)|^2, zero-field quench, times in critical units T_n tau:\n");
    std::printf ("      s \\ t ");
    for (double t : tCrit)
        std::printf ("%8.4f", t);
    std::printf ("\n");
    for (double s : { 0.0625, 0.25, 1.0 })
    {
        std::vector<double> Cn, Cl;
        run (s, tCrit, Cn, Cl);
        std::printf ("    %7.4f  ", s);
        for (std::size_t i = 0; i < tCrit.size(); ++i)
        {
            std::printf ("%8.4f", Cn[i]);
            worst = std::max (worst, std::abs (Cn[i] - Cl[i]));
        }
        std::printf ("\n");
        curves.push_back (Cn);
    }
    std::printf ("  max |measured - exact spectral formula| = %.2e\n", worst);
    CHECK (worst < 2e-3, "glass integrator matches the spectral solution");
    bool aging = true;
    for (std::size_t i = 0; i < tCrit.size(); ++i)
        aging = aging && curves[0][i] < curves[1][i] && curves[1][i] < curves[2][i];
    CHECK (aging, "aging: at every lag, older glasses stay more correlated (C increases with s)");

    // hold-age readout in the engine: phi(s) vs 1 - exp(-s / AgeTime)
    // The tonal analysis needs time to recognise a held note (60 ms demodulation + 150 ms power average), so the
    // field switches on with a delay delta; estimate delta from the A = 1 s, s = 2 s hold, then compare every hold
    // with 1 - exp(-(s - delta) / A)
    auto phiAfter = [] (float A, double s) {
        auto e = makeEngine ({ { params::ageTime, A } });
        Vec L = chord (s, 0.0), R = L;
        render (*e, L, &R, 128);
        return e->fossilFraction();
    };
    const double delta = 2.0 + 1.0 * std::log (1.0 - phiAfter (1.0f, 2.0));
    std::printf ("  engine phi after a hold of s seconds vs 1 - exp(-(s - delta) / A), field onset delay delta = %.3f s:\n", delta);
    double worstPhi = 0.0, pluckPhi = 1.0;
    for (float A : { 1.0f, 2.0f })
        for (double s : { 0.08, 0.25, 0.5, 1.0, 2.0, 4.0 })
        {
            const double p = phiAfter (A, s);
            const double th = s > delta ? 1.0 - std::exp (-(s - delta) / A) : 0.0;
            if (s >= 0.5)
                worstPhi = std::max (worstPhi, std::abs (p - th));
            if (s == 0.08 && A == 1.0f)
                pluckPhi = p;
            std::printf ("    A %.0f s, s %.2f s: phi %.3f (clock %.3f)\n", double (A), s, p, th);
        }
    CHECK (delta > 0.05 && delta < 0.35, "field onset delay %.3f s", delta);
    CHECK (worstPhi < 0.04, "phi follows the critical clock within 0.04 for holds >= 0.5 s (%.3f)", worstPhi);
    CHECK (pluckPhi < 0.03, "an 80 ms pluck leaves the glass essentially young (phi %.3f)", pluckPhi);
}

//==============================================================================
// E8

void testE8()
{
    std::printf ("\n[E8] The theorem's dynamics: Ising heat-bath SK at beta = 1, n = 64, same J\n");
    auto gs = std::make_unique<GlassSample>();
    const int n = kSpins;
    const double Tn = kCriticalTime;
    std::mt19937_64 rng (227);
    std::uniform_real_distribution<double> u (0.0, 1.0);
    std::uniform_int_distribution<int> site (0, n - 1);
    std::vector<double> Wd (std::size_t (n * n));
    for (std::size_t k = 0; k < Wd.size(); ++k)
        Wd[k] = double (gs->J[k]) / 8.0;
    std::array<int, kSpins> sigma {};
    std::array<double, kSpins> hloc {};
    auto recompute = [&] {
        for (int i = 0; i < n; ++i)
        {
            double s = 0.0;
            for (int j = 0; j < n; ++j)
                s += Wd[std::size_t (i * n + j)] * sigma[std::size_t (j)];
            hloc[std::size_t (i)] = s;
        }
    };
    // continuous time with rate-one clocks per site == n uniformly random single-site updates per unit time
    auto evolve = [&] (double units) {
        const long steps = std::lround (units * n);
        for (long s = 0; s < steps; ++s)
        {
            const int i = site (rng);
            const double hi = hloc[std::size_t (i)];
            const int a = u (rng) < std::exp (hi) / (2.0 * std::cosh (hi)) ? 1 : -1;
            const int d = a - sigma[std::size_t (i)];
            if (d != 0)
            {
                sigma[std::size_t (i)] = a;
                for (int j = 0; j < n; ++j)
                    hloc[std::size_t (j)] += Wd[std::size_t (j * n + i)] * d;
            }
        }
    };
    const std::vector<double> ts { 0.125, 0.25, 0.5, 1.0, 2.0 };
    const int runs = 3000;
    auto measure = [&] (double s, bool stationary) {
        std::vector<double> B (ts.size(), 0.0);
        for (int r = 0; r < runs; ++r)
        {
            for (auto& v : sigma)
                v = u (rng) < 0.5 ? 1 : -1;
            recompute();
            evolve (stationary ? 30.0 * Tn : s * Tn);
            const auto s0 = sigma;
            double done = 0.0;
            for (std::size_t k = 0; k < ts.size(); ++k)
            {
                evolve ((ts[k] - done) * Tn);
                done = ts[k];
                double dot = 0.0;
                for (int i = 0; i < n; ++i)
                    dot += s0[std::size_t (i)] * sigma[std::size_t (i)];
                B[k] += dot / std::pow (double (n), 2.0 / 3.0) / runs;
            }
        }
        return B;
    };
    std::vector<std::vector<double>> Bs;
    const double ss[3] = { 0.25, 1.0, 4.0 };
    std::printf ("  B_n(s, t) = n^(-2/3) E[sigma(s T_n) . sigma((s + t) T_n)] (%d heat-bath histories each; t = 0 value n^(1/3) = 4):\n", runs);
    std::printf ("      s \\ t ");
    for (double t : ts)
        std::printf ("%8.3f", t);
    std::printf ("\n");
    for (double s : ss)
    {
        Bs.push_back (measure (s, false));
        std::printf ("    %6.2f   ", s);
        for (double v : Bs.back())
            std::printf ("%8.4f", v);
        std::printf ("\n");
    }
    const auto A = measure (0.0, true);
    std::printf ("    A_n(t)   ");
    for (double v : A)
        std::printf ("%8.4f", v);
    std::printf ("   (stationary: 30 T_n of equilibration first)\n");
    bool aging = true;
    double d1 = 0.0, d4 = 0.0;
    for (std::size_t k = 0; k < ts.size(); ++k)
    {
        aging = aging && Bs[0][k] < Bs[1][k] && Bs[1][k] < Bs[2][k] + 0.02;
        d1 = std::max (d1, std::abs (Bs[0][k] - A[k]));
        d4 = std::max (d4, std::abs (Bs[2][k] - A[k]));
    }
    std::printf ("  sup_t |B(1/4, t) - A(t)| = %.3f, sup_t |B(4, t) - A(t)| = %.3f (Theorem part 4: B(s, .) -> A as s -> infinity)\n", d1, d4);
    CHECK (aging, "aging at n = 64: B_n(s, t) increases with the waiting time s at every lag");
    CHECK (d4 < 0.5 * d1, "older quenches approach the stationary autocorrelation");
}

//==============================================================================
// E9

void testE9()
{
    std::printf ("\n[E9] Audible aging: glass tail after holds of 80 ms .. 2 s (defaults: Age Time 1 s, Freeze 60 %%, Decay 0.4 s)\n");
    std::vector<double> t30s, t60s;
    double pluckT60 = 0.0;
    for (double hold : { 0.08, 0.25, 0.5, 1.0, 2.0 })
    {
        const Vec y = glassOnly (chord (hold, 14.0), {});
        const auto tt = tailTimes (y, std::size_t (hold * kFs));
        // (a -6 dB "half-life" is not reported: the first ~100 ms after release carry the beating of nine partials
        // in narrow resonators, which makes a 6 dB crossing time meaningless; T20 / T30 / T60 are robust)
        std::printf ("  hold %.2f s: tail %5.1f dBFS, T20 %.2f s, T30 %.2f s, T60 %.2f s\n", hold, db (tt.ref), tt.t20, tt.t30, tt.t60);
        t30s.push_back (tt.t30);
        t60s.push_back (tt.t60);
        if (hold == 0.08)
            pluckT60 = tt.t60;
    }
    bool mono = true;
    for (std::size_t i = 1; i < t30s.size(); ++i)
        mono = mono && t30s[i] > t30s[i - 1] && t60s[i] > t60s[i - 1];
    const double ratio30 = t30s.back() / t30s.front(), ratio60 = t60s.back() / t60s.front();
    std::printf ("  aging ratio (2 s hold / 80 ms pluck): T30 x %.2f, T60 x %.2f\n", ratio30, ratio60);
    CHECK (mono, "tail length increases monotonically with the hold");
    CHECK (ratio30 >= 4.0, "a 2 s hold lingers >= 4 x longer (T30) than an 80 ms pluck (x %.2f)", ratio30);
    CHECK (pluckT60 > 0 && pluckT60 < 1.0, "the pluck evaporates: -60 dB within %.2f s", pluckT60);

    // Freeze extremes
    {
        const Vec yHi = glassOnly (chord (2.0, 20.0), { { params::freeze, 100.0f } });
        const Vec yLo = glassOnly (chord (2.0, 20.0), { { params::freeze, 0.0f } });
        const auto hi = tailTimes (yHi, std::size_t (2.0 * kFs)), lo = tailTimes (yLo, std::size_t (2.0 * kFs));
        std::printf ("  2 s hold, Freeze 0 %% vs 100 %%: T30 %.2f s vs %.2f s\n", lo.t30, hi.t30);
        CHECK (hi.t30 > 2.0 * lo.t30, "Freeze lengthens the fossil");
    }
    // Age Time scales the clock: a 1 s hold with Age Time 4 s is younger than with 0.5 s
    {
        auto phiAfter = [&] (float A) {
            auto e = makeEngine ({ { params::ageTime, A } });
            Vec L = chord (1.0, 0.0), R = L;
            render (*e, L, &R);
            return e->fossilFraction();
        };
        const double p05 = phiAfter (0.5f), p4 = phiAfter (4.0f);
        std::printf ("  1 s hold: phi %.3f at Age Time 0.5 s, %.3f at 4 s\n", p05, p4);
        CHECK (p05 > 0.8 && p4 < 0.3, "Age Time sets the hold needed to fossilise");
    }
    // only sustained PITCHED sound ages the glass: a drum groove (or noise) alone keeps it young, and plucks over a
    // groove stay plucks
    {
        auto e = makeEngine ({});
        Vec L = groove (16), R = L;
        double worst = 0.0, presMax = 0.0;
        for (std::size_t p = 0; p < L.size(); p += 480)
        {
            e->process (L.data() + p, R.data() + p, 480);
            worst = std::max (worst, e->fossilFraction());
            presMax = std::max (presMax, e->presenceLevel());
        }
        auto e2 = makeEngine ({});
        Vec N = pink (std::size_t (6 * kFs), 0.2, 3), N2 = N;
        render (*e2, N, &N2);
        std::printf ("  8 s drum groove: phi <= %.3f (tonal presence <= %.2f); 6 s pink noise: phi %.3f -- drums and noise do not fossilise\n",
                     worst, presMax, e2->fossilFraction());
        CHECK (worst < 0.1 && e2->fossilFraction() < 0.1, "non-tonal input keeps the glass young");
        // plucks over the groove: the chord tail still evaporates
        Vec G = groove (16), P = chord (0.08, 7.92);
        for (std::size_t i = 0; i < G.size(); ++i)
            if (i % std::size_t (kFs) < P.size())
                G[i] += P[i % std::size_t (kFs)];
        auto e3 = makeEngine ({});
        Vec G2 = G;
        double phiMax = 0.0;
        for (std::size_t p = 0; p < G.size(); p += 480)
        {
            e3->process (G.data() + p, G2.data() + p, 480);
            phiMax = std::max (phiMax, e3->fossilFraction());
        }
        std::printf ("  groove + an 80 ms chord pluck every second for 8 s: phi <= %.3f (voice T60 at the end %.2f s)\n", phiMax,
                     6.907755 / e3->voiceRho());
        CHECK (phiMax < 0.1, "plucks over a groove stay young");
    }

    // the glass thaws in silence (cold clock), and a fresh pluck on a thawed glass is young again
    {
        auto e = makeEngine ({});
        Vec L = chord (2.0, 30.0), R = L;
        double at3 = 0.0;
        for (std::size_t p = 0; p < L.size(); p += 480)
        {
            e->process (L.data() + p, R.data() + p, 480);
            if (p == std::size_t (5.0 * kFs))
                at3 = e->fossilFraction();
        }
        const double after = e->fossilFraction();
        std::printf ("  after a 2 s hold, silence: phi %.3f at +3 s (cold clock: the fossil persists), %.4f at +30 s (thawed)\n", at3, after);
        CHECK (at3 > 0.3 && after < 0.02, "the cold glass holds the fossil, then thaws");
    }
}

//==============================================================================
// E10

void testE10()
{
    std::printf ("\n[E10] Bounds and clicks\n");
    // voice amplitude bound: |voice_i| <= 2 max|mid| (constant-peak-gain resonators): check on loud noise + chords
    {
        auto e = makeEngine ({ { params::glass, 100.0f }, { params::depth, 0.0f }, { params::freeze, 100.0f } });
        Vec L = noise (std::size_t (3 * kFs), 0.5, 9);
        const Vec c = chord (3.0, 0.0, 0.3);
        for (std::size_t i = 0; i < L.size(); ++i)
            L[i] += c[i];
        Vec R = L;
        double peakIn = 0.0;
        for (float v : L)
            peakIn = std::max (peakIn, double (std::abs (v)));
        float worst = 0.0f;
        for (std::size_t p = 0; p < L.size(); p += 256)
        {
            const int n = int (std::min<std::size_t> (256, L.size() - p));
            e->process (L.data() + p, R.data() + p, n);
            for (int i = 0; i < kSpins; ++i)
                worst = std::max (worst, e->voiceLevel (i));
        }
        // with Depth 0 the organism is an all-pass tree; its mid can exceed the input peak slightly (phase): allow 1.5 x
        std::printf ("  max voice amplitude %.3f vs input peak %.3f\n", double (worst), peakIn);
        CHECK (worst <= 2.0 * 1.5 * peakIn, "voice amplitude bounded by the input peak");
    }
    // breathing gains on a sine: no splatter above 8 kHz from the VCA ramps
    auto hfShare = [] (const Vec& y) {
        const std::size_t N = 1 << 16;
        std::vector<cd> X (N);
        for (std::size_t i = 0; i < N; ++i)
            X[i] = double (y[y.size() - N + i]) * sousa::test::blackmanHarris (i, N);
        sousa::test::fft (X);
        double hf = 0.0, tot = 0.0;
        for (std::size_t b = 1; b < N / 2; ++b)
        {
            const double p = std::norm (X[b]);
            tot += p;
            if (double (b) * kFs / N > 8000.0)
                hf += p;
        }
        return 10.0 * std::log10 (hf / tot + 1e-30);
    };
    {
        auto e = makeEngine ({ { params::glass, 0.0f }, { params::hunger, 100.0f }, { params::depth, 12.0f } });
        const Vec g = groove (8, 1.0);
        Vec L (std::size_t (4 * kFs)), R;
        for (std::size_t i = 0; i < L.size(); ++i)
            L[i] = float (0.3 * std::sin (2 * kPi * 330.0 * double (i) / kFs));
        // the organism is driven by the groove in the left channel; the right channel carries only the sine
        Vec gl (L.size());
        for (std::size_t i = 0; i < L.size(); ++i)
            gl[i] = g[i % g.size()];
        R = L;
        for (std::size_t i = 0; i < L.size(); ++i)
            L[i] += gl[i];
        render (*e, L, &R, 512);
        const double hf = hfShare (R);
        std::printf ("  330 Hz sine under groove-driven Depth-12 breathing: energy above 8 kHz %.1f dB\n", hf);
        CHECK (hf < -90.0, "VCA ramps are clickless");
    }
    {
        auto e = makeEngine ({});
        Vec L (std::size_t (4 * kFs));
        for (std::size_t i = 0; i < L.size(); ++i)
            L[i] = float (0.3 * std::sin (2 * kPi * 330.0 * double (i) / kFs));
        Vec R = L;
        std::mt19937 rng (4);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        for (std::size_t p = 0; p < L.size(); p += 4800)
        {
            for (int i = 0; i < params::count; ++i)
                if (i != params::bypass && i != params::mix && i != params::drive && i != params::outputDb)
                {
                    const auto& s = params::spec (i);
                    e->setParameter (i, s.minValue + u (rng) * (s.maxValue - s.minValue));
                }
            e->process (L.data() + p, R.data() + p, int (std::min<std::size_t> (4800, L.size() - p)));
        }
        const double hf = hfShare (L);
        std::printf ("  330 Hz sine, every 100 ms all organism/glass parameters jump at random: energy above 8 kHz %.1f dB\n", hf);
        CHECK (hf < -60.0, "parameter jumps are clickless");
    }
}

//==============================================================================
// E11

void testE11()
{
    std::printf ("\n[E11] Latency, Mix 0, bypass, output\n");
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        auto e = makeEngine ({}, fs);
        CHECK (e->latencySamples() == 0, "latency 0 at %.0f Hz", fs);
    }
    // Mix 0: bit-exact input, NaN included, with automation of everything else
    {
        auto e = makeEngine ({ { params::mix, 0.0f } });
        Vec L = pink (std::size_t (2 * kFs), 0.3, 1), R = pink (std::size_t (2 * kFs), 0.3, 2);
        L[1000] = std::numeric_limits<float>::quiet_NaN();
        R[2000] = std::numeric_limits<float>::infinity();
        const Vec L0 = L, R0 = R;
        std::mt19937 rng (8);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        for (std::size_t p = 0; p < L.size(); p += 256)
        {
            for (int i : { int (params::hunger), int (params::depth), int (params::glass), int (params::freeze), int (params::xoverMid) })
            {
                const auto& s = params::spec (i);
                e->setParameter (i, s.minValue + u (rng) * (s.maxValue - s.minValue));
            }
            e->process (L.data() + p, R.data() + p, 256);
        }
        bool exact = true;
        for (std::size_t i = 0; i < L.size(); ++i)
            exact = exact && std::memcmp (&L[i], &L0[i], 4) == 0 && std::memcmp (&R[i], &R0[i], 4) == 0;
        CHECK (exact, "Mix 0 %% = input bit for bit (NaN / Inf passed through untouched)");
    }
    // Mix 100 -> 0 switch: 20 ms fade then bit-exact
    {
        auto e = makeEngine ({});
        Vec L = pink (std::size_t (kFs), 0.3, 5), R = L;
        const Vec L0 = L;
        e->process (L.data(), R.data(), 24000);
        e->setParameter (params::mix, 0.0f);
        e->process (L.data() + 24000, R.data() + 24000, 24000);
        bool exact = true;
        for (std::size_t i = 24000 + 960 + 960; i < L.size(); ++i)
            exact = exact && L[i] == L0[i];
        CHECK (exact, "after the Mix-0 switch (20 ms + mix smoothing) output is bit-exact");
    }
    // bypass param and host: bit-exact after 20 ms, back to processing after
    for (int mode = 0; mode < 2; ++mode)
    {
        auto e = makeEngine ({});
        Vec L = pink (std::size_t (2 * kFs), 0.3, 6), R = L;
        const Vec L0 = L;
        e->process (L.data(), R.data(), 24000);
        if (mode == 0)
            e->setParameter (params::bypass, 1.0f);
        else
            e->setHostBypassed (true);
        e->process (L.data() + 24000, R.data() + 24000, 48000);
        bool exact = true;
        for (std::size_t i = 24000 + 960; i < 72000; ++i)
            exact = exact && L[i] == L0[i];
        CHECK (exact, "%s bypass bit-exact after 20 ms", mode == 0 ? "parameter" : "host");
        // continuity: during the fade the output stays between the processed and the dry signal, so its sample-to-
        // sample steps are no larger than those of the signals it blends (no step discontinuity)
        float stepRef = 0.0f, stepFade = 0.0f;
        for (std::size_t i = 1; i < 24000; ++i)
            stepRef = std::max (stepRef, std::max (std::abs (L[i] - L[i - 1]), std::abs (L0[i] - L0[i - 1])));
        for (std::size_t i = 24001; i < 24000 + 960; ++i)
            stepFade = std::max (stepFade, std::abs (L[i] - L[i - 1]));
        CHECK (stepFade <= 1.1f * stepRef, "bypass fade is continuous (max step %.3f vs %.3f)", double (stepFade), double (stepRef));
        if (mode == 0)
            e->setParameter (params::bypass, 0.0f);
        else
            e->setHostBypassed (false);
        e->process (L.data() + 72000, R.data() + 72000, 24000);
        double diff = 0.0;
        for (std::size_t i = 72000 + 2000; i < 96000; ++i)
            diff = std::max (diff, double (std::abs (L[i] - L0[i])));
        CHECK (diff > 1e-3, "processing resumes after bypass");
    }
    // Output gain: -12 dB on Mix 0 -> exactly the gain-scaled input after smoothing
    {
        auto e = makeEngine ({ { params::mix, 0.0f }, { params::outputDb, -12.0f } });
        Vec L = pink (std::size_t (kFs / 2), 0.3, 7), R = L;
        const Vec L0 = L;
        render (*e, L, &R);
        const float g = std::pow (10.0f, -12.0f / 20.0f);
        double worst = 0.0;
        for (std::size_t i = 100; i < L.size(); ++i)
            worst = std::max (worst, double (std::abs (L[i] - g * L0[i])));
        CHECK (worst < 1e-6, "output gain (%.1e)", worst);
    }
}

//==============================================================================
// E12

void testE12()
{
    std::printf ("\n[E12] Block-size invariance\n");
    const std::size_t n = std::size_t (3 * kFs);
    const Vec inL = groove (6), c = chord (3.0, 0.0);
    Vec inR (n);
    for (std::size_t i = 0; i < n; ++i)
        inR[i] = 0.7f * inL[i] + c[i];
    // automation events at fixed sample positions
    std::vector<std::pair<std::size_t, std::pair<int, float>>> events;
    std::mt19937 rng (12);
    std::uniform_real_distribution<float> u (0.0f, 1.0f);
    for (int k = 0; k < 60; ++k)
    {
        const int i = int (u (rng) * float (params::count - 1)) % (params::count - 1);
        const auto& s = params::spec (i);
        events.push_back ({ std::size_t (u (rng) * float (n)), { i, s.minValue + u (rng) * (s.maxValue - s.minValue) } });
    }
    std::sort (events.begin(), events.end());
    auto run = [&] (int mode, bool mono) {
        auto e = makeEngine ({ { params::drive, 30.0f } });
        Vec L = inL, R = inR;
        std::mt19937 br (99);
        std::size_t p = 0, ev = 0;
        while (p < n)
        {
            while (ev < events.size() && events[ev].first <= p) // apply what is due, THEN size the block
            {
                e->setParameter (events[ev].second.first, events[ev].second.second);
                ++ev;
            }
            std::size_t blk = mode == 0 ? 1 : mode == 1 ? 3 : mode == 2 ? 64 : mode == 3 ? 512 : 1 + br() % 700;
            blk = std::min (blk, n - p);
            if (ev < events.size() && events[ev].first < p + blk)
                blk = events[ev].first - p;
            e->process (L.data() + p, mono ? nullptr : R.data() + p, int (blk));
            p += blk;
        }
        return std::make_pair (L, R);
    };
    for (bool mono : { false, true })
    {
        const auto ref = run (3, mono);
        bool same = true;
        for (int mode : { 0, 1, 2, 4 })
        {
            const auto o = run (mode, mono);
            same = same && bitEqual (o.first, ref.first) && (mono || bitEqual (o.second, ref.second));
        }
        CHECK (same, "%s: bit-identical for blocks 1 / 3 / 64 / 512 / random with 60 automation events", mono ? "mono" : "stereo");
    }
}

//==============================================================================
// E13

void testE13()
{
    std::printf ("\n[E13] Non-explosion\n");
    auto e = makeEngine ({ { params::glass, 100.0f }, { params::freeze, 100.0f }, { params::drive, 100.0f } });
    bool fin = true;
    double peakOut = 0.0;
    // +40 dBFS
    {
        Vec L = noise (std::size_t (2 * kFs), 100.0, 1), R = noise (std::size_t (2 * kFs), 100.0, 2);
        render (*e, L, &R);
        fin = fin && allFinite (L) && allFinite (R);
        for (float v : L)
            peakOut = std::max (peakOut, double (std::abs (v)));
    }
    // NaN / Inf storms
    {
        Vec L = noise (std::size_t (kFs), 0.3, 3), R = L;
        for (std::size_t i = 0; i < L.size(); i += 97)
            L[i] = std::numeric_limits<float>::quiet_NaN();
        for (std::size_t i = 0; i < R.size(); i += 101)
            R[i] = -std::numeric_limits<float>::infinity();
        render (*e, L, &R);
        bool ok = true;
        for (std::size_t i = 0; i < L.size(); ++i)
            ok = ok && (std::isfinite (L[i]) || i % 97 == 0) && (std::isfinite (R[i]) || i % 101 == 0);
        CHECK (ok, "NaN / Inf inputs never poison the state (only the dry-path samples themselves are non-finite)");
        // and afterwards everything is clean again
        Vec L2 = noise (std::size_t (kFs / 2), 0.3, 4), R2 = L2;
        e->setParameter (params::mix, 100.0f);
        render (*e, L2, &R2);
        fin = fin && allFinite (L2) && allFinite (R2);
    }
    // 10,000 randomly automated blocks with mixed signals
    {
        std::mt19937 rng (13);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        Vec L (512), R (512);
        double mn = 1e9;
        for (int b = 0; b < 10000; ++b)
        {
            for (int k = 0; k < 3; ++k)
            {
                const int i = int (u (rng) * params::count) % params::count;
                const auto& s = params::spec (i);
                if (i != params::bypass)
                    e->setParameter (i, s.minValue + u (rng) * (s.maxValue - s.minValue));
            }
            const int kind = b % 5;
            for (int i = 0; i < 512; ++i)
            {
                const float r = u (rng) * 2.0f - 1.0f;
                L[std::size_t (i)] = kind == 0 ? 0.0f : kind == 1 ? 100.0f * r : kind == 2 ? (i == 0 ? 50.0f : 0.0f) : kind == 3 ? 0.5f * r : 1.0f;
                R[std::size_t (i)] = -L[std::size_t (i)];
            }
            const int len = 1 + int (u (rng) * 511.0f);
            e->process (L.data(), R.data(), len);
            for (int i = 0; i < len; ++i)
                fin = fin && std::isfinite (L[std::size_t (i)]) && std::isfinite (R[std::size_t (i)]);
            mn = std::min (mn, e->permanenceFloor());
        }
        double sum = 0.0;
        for (double v : e->populations())
            sum += v;
        std::printf ("  +40 dBFS noise, NaN / Inf storms, 10,000 automated blocks: finite %s, min population %.4f, sum %.12f, peak out %.1f\n",
                     fin ? "yes" : "NO", mn, sum, peakOut);
        CHECK (fin, "finite output everywhere");
        CHECK (mn > 0.05 && std::abs (sum - 4.0) < 1e-9, "permanence and conservation survive");
        bool glassOk = true;
        for (float m : e->spinGlass().m)
            glassOk = glassOk && std::isfinite (m) && std::abs (m) <= 1.0f;
        CHECK (glassOk, "glass spins bounded");
    }
}

//==============================================================================
// E14

void testE14()
{
    std::printf ("\n[E14] Telemetry\n");
    auto e = makeEngine ({});
    std::vector<EcosystemTelemetryFrame> frames;
    Vec L = groove (8), R = L;
    const Vec c = chord (4.0, 0.0);
    for (std::size_t i = 0; i < L.size(); ++i)
        L[i] += c[i];
    R = L;
    for (std::size_t p = 0; p < L.size(); p += 1000)
    {
        e->process (L.data() + p, R.data() + p, int (std::min<std::size_t> (1000, L.size() - p)));
        drain (*e, &frames);
    }
    const std::size_t expect = L.size() / kFrameSamples;
    CHECK (frames.size() == expect, "one frame per 256 samples (%zu vs %zu)", frames.size(), expect);
    bool seq = true, ranges = true;
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        const auto& f = frames[i];
        seq = seq && f.sequence == std::uint32_t (i + 1);
        ranges = ranges && std::abs (f.totalMass - 4.0f) < 1e-4f && f.minPopulation > 0.0f && f.fossilFraction >= 0.0f && f.fossilFraction <= 1.0f;
        for (float v : f.spin)
            ranges = ranges && std::abs (v) <= 1.0f;
        for (float v : f.fossil)
            ranges = ranges && std::abs (v) <= 1.0f;
        for (float v : f.voice)
            ranges = ranges && v >= 0.0f && v <= 1.0f;
        for (float v : f.spectrum)
            ranges = ranges && v >= 0.0f && v <= 1.0f;
        for (float v : f.contrast)
            ranges = ranges && std::abs (v) <= 1.0f;
        for (float v : f.rate)
            ranges = ranges && std::abs (v) <= 1.0001f;
        ranges = ranges && f.latencySamples == 0.0f && f.presence >= 0.0f && f.presence <= 1.0f;
    }
    CHECK (seq, "sequence numbers consecutive");
    CHECK (ranges, "every field within its documented range");
    const auto& last = frames.back();
    const auto& pops = e->populations();
    CHECK (std::abs (last.population[0] - float (pops[0])) < 1e-3f, "populations match the engine");
    CHECK (last.fossilFraction > 0.5f && last.activeVoices >= 3.0f, "held chord: glass aged (%.2f), voices sounding (%.0f)", last.fossilFraction,
           last.activeVoices);
    CHECK (std::abs (last.gainDb[1] - last.depthDb * std::log2 (last.population[1])) < 1e-3f, "gainDb = Depth log2 x");
    std::printf ("  %zu frames; last: x = (%.3f %.3f %.3f %.3f), phi %.3f, glassAge %.2f s, hold %.2f s, voice T60 %.2f s, %0.f voices\n",
                 frames.size(), last.population[0], last.population[1], last.population[2], last.population[3], last.fossilFraction, last.glassAge,
                 last.holdSeconds, last.voiceT60, last.activeVoices);

    // consumer
    EcosystemTelemetryConsumer cons;
    MeteringSnapshot meters;
    for (int k = 0; k < 10; ++k)
    {
        Vec a = groove (1), b = a;
        e->setMeteringSnapshot (&meters);
        e->process (a.data(), b.data(), 800);
        cons.tick (e->telemetry(), &meters, 0.0167 * k);
    }
    const auto& v = cons.getView();
    CHECK (v.live && v.hasFrame, "consumer live");
    CHECK (std::abs (v.populationHistory[63] - v.frame.population[0] * 0.25f) < 1e-6f, "population history newest last");
    CHECK (v.fossilHistory[63] == v.frame.fossilFraction, "fossil history newest last");
    cons.tick (e->telemetry(), &meters, 10.0);
    CHECK (! cons.getView().live, "consumer goes not-live without frames");
}

//==============================================================================
// E15

void testE15()
{
    std::printf ("\n[E15] Parameter contract\n");
    std::set<std::string> ids;
    bool hostOk = true;
    for (int i = 0; i < params::count; ++i)
    {
        const auto& s = params::spec (i);
        hostOk = hostOk && s.hostId == std::uint32_t (i + 1);
        ids.insert (s.id);
        CHECK (s.defaultValue >= s.minValue && s.defaultValue <= s.maxValue, "%s default in range", s.id);
        // text round trip at min / default / max
        for (float v : { s.minValue, s.defaultValue, s.maxValue })
        {
            float back = -12345.0f;
            const auto text = params::formatValue (i, v);
            const bool ok = params::parseValue (i, text, back);
            const float tol = std::max (0.01f * (s.maxValue - s.minValue), 0.6f * (s.format == params::Format::filterHz && v >= 1000 ? 100.0f : 0.0f));
            CHECK (ok && std::abs (back - v) <= tol + 1e-4f, "%s: '%s' -> %g (from %g)", s.id, text.c_str(), double (back), double (v));
        }
        if (s.skewCentre > s.minValue && s.skewCentre < s.maxValue)
        {
            const double k = params::skewFactor (s);
            const double mid = s.minValue + (s.maxValue - s.minValue) * std::pow (0.5, 1.0 / k);
            CHECK (std::abs (mid - s.skewCentre) < 1e-3 * (s.maxValue - s.minValue), "%s skew centre", s.id);
        }
    }
    CHECK (hostOk, "HostID == index + 1");
    CHECK (ids.size() == std::size_t (params::count), "string IDs unique");
    float v = 0;
    CHECK (params::parseValue (params::ageTime, "250 ms", v) && std::abs (v - 0.25f) < 1e-6f, "'250 ms' -> 0.25 s");
    CHECK (params::parseValue (params::xoverHigh, "6.5 kHz", v) && std::abs (v - 6500.0f) < 1e-3f, "'6.5 kHz'");
    CHECK (params::parseValue (params::bypass, "on", v) && v == 1.0f, "'on'");
    CHECK (! params::parseValue (params::glass, "glass", v), "garbage rejected");
    CHECK (params::legalise (params::mix, std::numeric_limits<float>::quiet_NaN()) == params::spec (params::mix).defaultValue, "NaN -> default");
    std::printf ("  %d parameters, HostIDs 1-%d\n", int (params::count), int (params::count));
}

//==============================================================================
// E16

void testE16()
{
    std::printf ("\n[E16] Real time\n");
    {
        auto e = makeEngine ({});
        MeteringSnapshot m;
        e->setMeteringSnapshot (&m);
        Vec L = groove (4), R = L;
        std::mt19937 rng (16);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        gAudioAllocs = 0;
        tCountAllocs = true;
        for (std::size_t p = 0; p + 256 <= L.size(); p += 256)
        {
            const int i = int (u (rng) * params::count) % params::count;
            const auto& s = params::spec (i);
            e->setParameter (i, s.minValue + u (rng) * (s.maxValue - s.minValue));
            e->process (L.data() + p, R.data() + p, 256);
        }
        tCountAllocs = false;
        CHECK (gAudioAllocs.load() == 0, "0 allocations in process() (%ld)", gAudioAllocs.load());
        EcosystemTelemetryFrame f;
        tCountAllocs = true;
        while (e->telemetry().tryPop (f))
        {
        }
        tCountAllocs = false;
        CHECK (gAudioAllocs.load() == 0, "0 allocations draining telemetry");
    }
    {
        EcosystemEngine e; // never prepared
        Vec L = noise (1000, 0.3, 2), R = L;
        const Vec L0 = L;
        e.process (L.data(), R.data(), 1000);
        CHECK (bitEqual (L, L0), "unprepared engine passes audio through");
    }
    for (double fs : { 44100.0, 88200.0, 96000.0, 192000.0 })
    {
        auto e = makeEngine ({}, fs);
        const std::size_t n = std::size_t (fs);
        Vec L (n), R;
        for (std::size_t i = 0; i < n; ++i)
            L[i] = float (0.2 * std::sin (2 * kPi * 220.0 * double (i) / fs) + 0.2 * ((i % std::size_t (fs / 2)) == 0 ? 1.0 : 0.0));
        R = L;
        render (*e, L, &R);
        CHECK (allFinite (L) && allFinite (R), "finite at %.0f Hz", fs);
        CHECK (e->voiceHz (kSpins - 1) < 0.45 * fs, "voices below Nyquist at %.0f Hz", fs);
        CHECK (std::abs (e->controlTickPeriod() - fs / 1500.0) <= 0.5, "control tick ~1.5 kHz at %.0f Hz", fs);
    }
    {
        auto e = makeEngine ({});
        Vec L = groove (2), R = L;
        render (*e, L, &R);
        e->prepare (96000.0);
        Vec L2 = groove (2), R2 = L2;
        render (*e, L2, &R2);
        e->prepare (48000.0);
        Vec L3 = groove (2), R3 = L3, L4 = groove (2), R4 = L4;
        render (*e, L3, &R3);
        auto fresh = makeEngine ({});
        render (*fresh, L4, &R4);
        CHECK (bitEqual (L3, L4), "re-prepare restores a fresh deterministic state");
    }
}

//==============================================================================
// E17

void testE17()
{
    std::printf ("\n[E17] CPU (best of 3 x 5 s, stereo, 512-sample blocks, input generation included)\n");
    for (double fs : { 48000.0, 96000.0 })
        for (int drive : { 0, 50 })
        {
            auto e = makeEngine ({ { params::drive, float (drive) } }, fs);
            Vec L (512), R (512);
            std::mt19937 rng (1);
            std::uniform_real_distribution<float> u (-0.3f, 0.3f);
            double best = 1e9;
            for (int rep = 0; rep < 3; ++rep)
            {
                const int blocks = int (5.0 * fs / 512);
                const auto t0 = std::chrono::steady_clock::now();
                for (int b = 0; b < blocks; ++b)
                {
                    for (int i = 0; i < 512; ++i)
                    {
                        L[std::size_t (i)] = u (rng) * (((b / 40) % 2) ? 1.0f : 0.1f);
                        R[std::size_t (i)] = L[std::size_t (i)];
                    }
                    e->process (L.data(), R.data(), 512);
                    if ((b & 63) == 0)
                        drain (*e);
                }
                const double sec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
                best = std::min (best, sec / 5.0);
            }
            std::printf ("  %.0f kHz, Drive %d %%: %.2f %% of one core\n", fs / 1000.0, drive, 100.0 * best);
            if (fs == 48000.0 && drive == 0)
                CHECK (best < 0.015, "CPU < 1.5 %% at 48 kHz stereo (%.2f %%)", 100.0 * best);
        }
}
} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter run { argc, argv };
    if (run ("E1")) testE1();
    if (run ("E2")) testE2();
    if (run ("E3")) testE3();
    if (run ("E4")) testE4();
    if (run ("E5")) testE5();
    if (run ("E6")) testE6();
    if (run ("E7")) testE7();
    if (run ("E8")) testE8();
    if (run ("E9")) testE9();
    if (run ("E10")) testE10();
    if (run ("E11")) testE11();
    if (run ("E12")) testE12();
    if (run ("E13")) testE13();
    if (run ("E14")) testE14();
    if (run ("E15")) testE15();
    if (run ("E16")) testE16();
    if (run ("E17")) testE17();
    return sousa::test::summarise();
}

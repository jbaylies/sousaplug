// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-015 BLOOM MATRIX harness (framework-free: topology, tank, energy model, BloomEngine, BloomTelemetryConsumer,
// parameter contract). Sections:
//   B1  Ramanujan core graph C32(1, 4): perfect-matching 4-edge-colouring, spectrum == closed form, connected,
//       nonbipartite, max nontrivial |lambda| = 2 + sqrt 2 <= 2 sqrt 3
//   B2  Scattering U = G4 G3 G2 G1: orthogonal (float coefficients), weak detuning, sparsity, mixing, float == double
//   B3  Numerical radius machinery (known cases, w <= ||A|| <= 2w), Crouzeix/Berger power bound ||A^k|| <= 2 w^k,
//       the precomputed telemetry table recomputed independently
//   B4  The findings-doc proposal, tested as stated: A = (U + s N) / w(U + s N) gives no bloom; w(A) <= r < 1 does
//       NOT guarantee stability with unequal delays or under switching (both counterexamples diverge)
//   B5  Forward-time bloom: impulse-response crest 80-400 ms tracks Swell and the energy model; Bloom 0 is a hall
//   B6  RT60 calibration (Schroeder), HF damping, monotone Decay
//   B7  Non-explosion under extreme automation: 10,000+ random blocks, +40 dB bursts, NaN/Inf
//   B8  The stability certificate: weighted tank energy V never increases (zero input, gains re-randomised every
//       sample), while the unweighted energy does rise (the non-normal transient)
//   B9  Block-size invariance (bit-identical for 1 / 3 / 64 / 512 / random blocks, stereo + mono, with automation)
//   B10 Zero latency, Mix 0 bit-exact dry, bypass (parameter + host), Output gain, Width
//   B11 Telemetry: cadence, field ranges, model fields, swell share; consumer
//   B12 Parameter contract: HostIDs, IDs, text round trips, skew centres
//   B13 Real time: 0 allocations in process() under automation, unprepared pass-through, 44.1-192 kHz, re-prepare
//   B14 CPU benchmark (opt-in, label `benchmark`)
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/bloom_validation.cpp -o bloom_validation && ./bloom_validation

#include "plugins/bloom_matrix/dsp/bloom_analysis.h"
#include "plugins/bloom_matrix/dsp/bloom_engine.h"
#include "plugins/bloom_matrix/source/bloom_telemetry_consumer.h"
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
using namespace sousa::bloom;
namespace A = sousa::bloom::analysis;
using sousa::test::db;
using Vec = std::vector<float>;

namespace
{
constexpr double kPi = std::numbers::pi;

//==============================================================================
// helpers

void setAll (BloomEngine& e, std::initializer_list<std::pair<int, float>> values)
{
    for (const auto& [i, v] : values)
        e.setParameter (i, v);
}

/// Wet-only impulse-response settings: Mix 100, Low Cut 20 Hz, Damping 0 unless overridden.
void wetOnly (BloomEngine& e)
{
    setAll (e, { { params::mix, 100.0f }, { params::lowCutHz, 20.0f }, { params::damping, 0.0f }, { params::predelayMs, 0.0f } });
}

/// Mid of the stereo impulse response.
Vec impulseResponse (BloomEngine& e, double seconds)
{
    const std::size_t n = std::size_t (seconds * e.sampleRate());
    Vec L (n, 0.0f), R (n, 0.0f);
    L[0] = R[0] = 1.0f;
    for (std::size_t pos = 0; pos < n; pos += 512)
    {
        const int len = int (std::min<std::size_t> (512, n - pos)); // clamp the final partial block
        e.process (L.data() + pos, R.data() + pos, len);
    }
    Vec m (n);
    for (std::size_t i = 0; i < n; ++i)
        m[i] = 0.5f * (L[i] + R[i]);
    return m;
}

std::vector<double> rmsEnvelope (const Vec& h, double fs, double win)
{
    std::vector<double> e;
    const std::size_t w = std::size_t (win * fs);
    for (std::size_t k = 0; k + w <= h.size(); k += w)
    {
        double a = 0.0;
        for (std::size_t i = 0; i < w; ++i)
            a += double (h[k + i]) * h[k + i];
        e.push_back (std::sqrt (a / double (w)));
    }
    return e;
}

struct Bloom
{
    double crestMs = 0.0, depthDb = 0.0, firstMs = 0.0, peak = 0.0;
};

/// Energy envelope in dB on 5 ms hops (hop k centred at 5k + 2.5 ms), smoothed over +-halfHops hops.
std::vector<double> smoothedDb (const Vec& h, double fs, int halfHops)
{
    const auto hop = rmsEnvelope (h, fs, 0.005);
    std::vector<double> out (hop.size());
    for (std::size_t k = 0; k < hop.size(); ++k)
    {
        double e = 0.0;
        int cnt = 0;
        for (std::size_t q = k >= std::size_t (halfHops) ? k - std::size_t (halfHops) : 0; q <= std::min (k + std::size_t (halfHops), hop.size() - 1); ++q, ++cnt)
            e += hop[q] * hop[q];
        out[k] = 10.0 * std::log10 (e / cnt + 1e-30);
    }
    return out;
}

/// Crest time: argmax of the energy envelope smoothed over +-50 ms (the crest is a broad plateau, within ~1 dB over
/// 100-150 ms at long swells, so an unsmoothed argmax is decided by noise). Depth: peak 10 ms RMS over the louder of
/// the first two 10 ms windows of sound.
Bloom measureBloom (const Vec& h, double fs)
{
    const auto env = rmsEnvelope (h, fs, 0.010);
    std::size_t first = 0;
    while (first < env.size() && env[first] < 1.0e-7)
        ++first;
    const std::size_t peak = std::size_t (std::max_element (env.begin(), env.end()) - env.begin());
    const double early = std::max (env[first], env[std::min (first + 1, env.size() - 1)]);
    const auto sm = smoothedDb (h, fs, 10);
    const std::size_t crest = std::size_t (std::max_element (sm.begin(), sm.end()) - sm.begin());
    return { 5.0 * double (crest) + 2.5, 20.0 * std::log10 (env[peak] / early), 10.0 * double (first), env[peak] };
}

/// Schroeder T60 from the -5 .. -35 dB span of the backward-integrated energy decay curve.
double schroederT60 (const Vec& h, double fs)
{
    std::vector<double> edc (h.size());
    double acc = 0.0;
    for (std::size_t i = h.size(); i-- > 0;)
    {
        acc += double (h[i]) * h[i];
        edc[i] = acc;
    }
    const double e0 = edc[0];
    double t5 = -1.0, t35 = -1.0;
    for (std::size_t i = 0; i < edc.size(); ++i)
    {
        const double d = 10.0 * std::log10 (edc[i] / e0);
        if (t5 < 0.0 && d <= -5.0)
            t5 = double (i) / fs;
        if (t35 < 0.0 && d <= -35.0)
        {
            t35 = double (i) / fs;
            break;
        }
    }
    return t35 > 0.0 ? 2.0 * (t35 - t5) : -1.0;
}

/// RBJ band-pass (constant 0 dB peak), Q = 4.32 (1/3 octave), applied twice.
Vec bandpass (const Vec& in, double fs, double f0)
{
    Vec x = in;
    for (int pass = 0; pass < 2; ++pass)
        x = [&] (const Vec& v) {
            const double w = 2.0 * kPi * f0 / fs, alpha = std::sin (w) / (2.0 * 4.32);
            const double b0 = alpha, b2 = -alpha, a0 = 1.0 + alpha, a1 = -2.0 * std::cos (w), a2 = 1.0 - alpha;
            Vec y (v.size());
            double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
            for (std::size_t i = 0; i < v.size(); ++i)
            {
                const double o = (b0 * v[i] + b2 * x2 - a1 * y1 - a2 * y2) / a0;
                x2 = x1;
                x1 = v[i];
                y2 = y1;
                y1 = o;
                y[i] = float (o);
            }
            return y;
        }(x);
    return x;
}

[[maybe_unused]] Vec bandpassOctave (const Vec& x, double fs, double f0)
{
    const double w = 2.0 * kPi * f0 / fs, alpha = std::sin (w) / (2.0 * 1.41);
    const double b0 = alpha, b2 = -alpha, a0 = 1.0 + alpha, a1 = -2.0 * std::cos (w), a2 = 1.0 - alpha;
    Vec y (x.size());
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        const double v = (b0 * x[i] + b2 * x2 - a1 * y1 - a2 * y2) / a0;
        x2 = x1;
        x1 = x[i];
        y2 = y1;
        y1 = v;
        y[i] = float (v);
    }
    return y;
}

Vec noise (std::size_t n, double rms, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> g (0.0f, float (rms));
    Vec v (n);
    for (auto& s : v)
        s = g (rng);
    return v;
}

bool bitEqual (const Vec& a, const Vec& b)
{
    return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
}

//==============================================================================
// B1: graph

void testB1()
{
    std::printf ("\n[B1] Ramanujan core graph C32(%d, %d)\n", kGenA, kGenB);
    const int n = kCoreLines;
    A::Mat adj (std::size_t (n * n), 0.0);
    bool perfect = true, disjoint = true;
    std::set<std::pair<int, int>> edges;
    for (int L = 0; L < kLayers; ++L)
        for (int i = 0; i < n; ++i)
        {
            const int j = matchingPartner (L, i);
            perfect = perfect && j != i && matchingPartner (L, j) == i;
            const auto e = std::make_pair (std::min (i, j), std::max (i, j));
            if (i < j)
                disjoint = disjoint && edges.insert (e).second;
            adj[std::size_t (i * n + j)] = 1.0;
        }
    CHECK (perfect, "each of the 4 layers is a perfect matching (fixed-point-free involution)");
    CHECK (disjoint && edges.size() == 64, "the 4 matchings are disjoint: 64 edges (%zu)", edges.size());
    bool circulant = true, regular = true;
    for (int i = 0; i < n; ++i)
    {
        int deg = 0;
        for (int j = 0; j < n; ++j)
        {
            const int d = (j - i + n) % n;
            const bool should = d == kGenA || d == n - kGenA || d == kGenB || d == n - kGenB;
            circulant = circulant && ((adj[std::size_t (i * n + j)] != 0.0) == should);
            deg += adj[std::size_t (i * n + j)] != 0.0;
        }
        regular = regular && deg == 4;
    }
    CHECK (circulant && regular, "union of the matchings == C32(1, 4), 4-regular");

    auto spec = A::symmetricSpectrum (adj, n);
    std::vector<double> closed;
    for (int k = 0; k < n; ++k)
        closed.push_back (circulantEigenvalue (k));
    std::sort (closed.begin(), closed.end());
    double err = 0.0;
    for (int k = 0; k < n; ++k)
        err = std::max (err, std::abs (spec[std::size_t (k)] - closed[std::size_t (k)]));
    const double lam2 = spec[std::size_t (n - 2)], lamMin = spec[0];
    const double nontrivial = std::max (std::abs (lam2), std::abs (lamMin));
    std::printf ("  spectrum: max |numeric - closed form| = %.2e; lambda1 = %.6f, lambda2 = %.6f, lambda_min = %.6f\n", err, spec.back(), lam2, lamMin);
    std::printf ("  max nontrivial |lambda| = %.6f (2 + sqrt 2 = %.6f), Ramanujan bound 2 sqrt 3 = %.6f, spectral gap 4 - lambda2 = %.4f\n",
                 nontrivial, 2.0 + std::sqrt (2.0), 2.0 * std::sqrt (3.0), 4.0 - lam2);
    CHECK (err < 1.0e-9, "numeric spectrum matches lambda_k = 2cos(2 pi k/32) + 2cos(8 pi k/32)");
    CHECK (std::abs (spec.back() - 4.0) < 1.0e-9 && lam2 < 4.0 - 1.0e-6, "connected (lambda1 = 4 simple)");
    CHECK (lamMin > -4.0 + 1.0e-6, "nonbipartite (-4 is not an eigenvalue)");
    CHECK (std::abs (nontrivial - (2.0 + std::sqrt (2.0))) < 1.0e-9 && nontrivial <= 2.0 * std::sqrt (3.0), "Ramanujan: max nontrivial |lambda| = 2 + sqrt 2 <= 2 sqrt 3");

    // Other circulants on 32 vertices: how special is (1, 4)?
    int ram = 0, total = 0;
    for (int a = 1; a < 16; ++a)
        for (int b = a + 1; b < 16; ++b)
        {
            ++total;
            double mx = 0.0;
            for (int k = 1; k < n; ++k)
                mx = std::max (mx, std::abs (2.0 * std::cos (2 * kPi * a * k / n) + 2.0 * std::cos (2 * kPi * b * k / n)));
            const bool bip = (a % 2) && (b % 2);
            ram += (mx <= 2.0 * std::sqrt (3.0) + 1e-12 && ! bip) ? 1 : 0;
        }
    std::printf ("  %d of %d circulants C32(a, b) are nonbipartite Ramanujan (all with max |lambda| = 2 + sqrt 2)\n", ram, total);
}

//==============================================================================
// B2: scattering

void testB2()
{
    std::printf ("\n[B2] Scattering U = G4 G3 G2 G1 (Givens layers along the matchings)\n");
    const auto layers = makeScattering();
    double maxDetune = 0.0, maxNorm = 0.0;
    for (const auto& layer : layers)
        for (const auto& g : layer)
        {
            maxNorm = std::max (maxNorm, double (g.c) * g.c + double (g.s) * g.s);
            maxDetune = std::max (maxDetune, std::abs (std::atan2 (double (g.s), double (g.c)) - 0.25 * kPi));
        }
    CHECK (maxNorm <= 1.0, "every stored rotation has c^2 + s^2 <= 1 (%.17g)", maxNorm);
    CHECK (maxDetune <= kDetune + 1e-6 && maxDetune > 0.5 * kDetune, "angles = pi/4 + delta, max |delta| = %.4f rad (bound %.2f)", maxDetune, kDetune);

    const auto U = A::scatteringMatrix (layers);
    const auto UtU = A::multiply (A::transpose (U, kCoreLines), U, kCoreLines);
    double orth = 0.0;
    int nnz = 0;
    for (int i = 0; i < kCoreLines; ++i)
        for (int j = 0; j < kCoreLines; ++j)
        {
            orth = std::max (orth, std::abs (UtU[std::size_t (i * kCoreLines + j)] - (i == j ? 1.0 : 0.0)));
            nnz += std::abs (U[std::size_t (i * kCoreLines + j)]) > 1e-12;
        }
    std::printf ("  max |U^T U - I| = %.2e, %d nonzeros per row\n", orth, nnz / kCoreLines);
    CHECK (orth < 1.0e-6, "U orthogonal to float precision (%.2e; rotations are rounded DOWN to stay contractions)", orth);
    CHECK (nnz == 16 * kCoreLines, "U has 16 nonzeros per row (4 layers x 2)");
    CHECK (A::specNorm (U, kCoreLines) <= 1.0 + 1e-12, "||U|| <= 1 (contraction)");

    // Mixing: P = |U|^2 is doubly stochastic; second singular value; full spread after 2 passes
    A::Mat P (U.size());
    for (std::size_t i = 0; i < U.size(); ++i)
        P[i] = U[i] * U[i];
    const auto PtP = A::multiply (A::transpose (P, kCoreLines), P, kCoreLines);
    const double s2 = std::sqrt (A::symmetricEigenvalue (PtP, kCoreLines, kCoreLines - 2));
    const auto U2 = A::multiply (U, U, kCoreLines);
    int nnz2 = 0;
    for (double v : U2)
        nnz2 += std::abs (v) > 1e-9;
    std::printf ("  energy-mixing chain |U|^2: sigma2 = %.4f per pass; U^2 has %d / 1024 nonzeros\n", s2, nnz2);
    CHECK (s2 < 0.75, "one pass removes > 25 %% of any energy imbalance (sigma2 %.3f)", s2);
    CHECK (nnz2 == 1024, "an impulse on any line reaches all 32 lines within 2 passes");

    // float scatter() == double matrix
    std::mt19937 rng (3);
    std::normal_distribution<float> g;
    float x[kCoreLines];
    double xd[kCoreLines], err = 0.0;
    for (int i = 0; i < kCoreLines; ++i)
        xd[i] = x[i] = g (rng);
    scatter (layers, x);
    for (int i = 0; i < kCoreLines; ++i)
    {
        double ref = 0.0;
        for (int j = 0; j < kCoreLines; ++j)
            ref += U[std::size_t (i * kCoreLines + j)] * xd[j];
        err = std::max (err, std::abs (ref - x[i]));
    }
    CHECK (err < 1.0e-5, "float scatter() == U x (%.2e)", err);
}

//==============================================================================
// B3: numerical radius + Crouzeix power bound + table

A::Mat randomMatrix (int n, std::mt19937& rng, double nonNormal)
{
    std::normal_distribution<double> g;
    A::Mat a (std::size_t (n * n));
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            a[std::size_t (i * n + j)] = g (rng) * (j > i ? nonNormal : 1.0) / std::sqrt (double (n));
    return a;
}

void testB3()
{
    std::printf ("\n[B3] Numerical radius machinery and the Crouzeix power bound\n");
    const A::Mat jordan { 0, 1, 0, 0 };
    CHECK (std::abs (A::numericalRadius (jordan, 2) - 0.5) < 1e-9, "w([[0,1],[0,0]]) = 1/2");
    const double c = 0.9 * std::cos (0.7), s = 0.9 * std::sin (0.7);
    const A::Mat rot { c, -s, s, c };
    CHECK (std::abs (A::numericalRadius (rot, 2) - 0.9) < 1e-9, "w(normal) = spectral radius (0.9)");

    std::mt19937 rng (11);
    double worstRatio = 0.0, worstLower = 1e9;
    bool crouzeix = true;
    double worstPow = 0.0;
    for (int t = 0; t < 24; ++t)
    {
        const int n = t < 12 ? 6 : 16;
        auto M = randomMatrix (n, rng, t % 3 == 0 ? 6.0 : 1.0);
        const double w = A::numericalRadius (M, n);
        const double nrm = A::specNorm (M, n);
        worstRatio = std::max (worstRatio, nrm / w);
        worstLower = std::min (worstLower, nrm / w);
        for (auto& v : M)
            v *= 0.95 / w; // w = 0.95
        A::Mat P = M;
        for (int k = 1; k <= 40; ++k)
        {
            if (k > 1)
                P = A::multiply (M, P, n);
            const double ratio = A::specNorm (P, n) / (2.0 * std::pow (0.95, k));
            worstPow = std::max (worstPow, ratio);
            crouzeix = crouzeix && ratio <= 1.0 + 1e-9;
        }
    }
    std::printf ("  24 random matrices (6x6, 16x16, some strongly non-normal): ||A||/w in [%.3f, %.3f]; max ||A^k|| / (2 w^k) = %.3f\n",
                 worstLower, worstRatio, worstPow);
    CHECK (worstLower >= 1.0 - 1e-9 && worstRatio <= 2.0 + 1e-9, "w <= ||A|| <= 2 w");
    CHECK (crouzeix, "||A^k|| <= 2 w(A)^k for k <= 40 (power inequality + Crouzeix): holds for a FIXED matrix");

    // Telemetry table recomputed independently at grid points
    BloomTank tank;
    tank.prepare (48000.0, 20.0, 20.0);
    double err = 0.0;
    for (auto [i, j] : { std::pair { 0, 0 }, std::pair { 4, 5 }, std::pair { 6, 8 } })
    {
        const double ts = RadiusTable::kTsLo * std::pow (RadiusTable::kTsHi / RadiusTable::kTsLo, double (i) / (RadiusTable::kTs - 1));
        const double t60 = RadiusTable::kT60Lo * std::pow (RadiusTable::kT60Hi / RadiusTable::kT60Lo, double (j) / (RadiusTable::kT60 - 1));
        tank.setDecay (t60, ts, 1.0);
        const auto M = A::passMatrix (tank);
        const double w = A::numericalRadius (M, A::kPassN, 144), nrm = A::specNorm (M, A::kPassN);
        const auto look = RadiusTable::lookup (ts, t60);
        err = std::max ({ err, std::abs (w - RadiusTable::w[i][j]), std::abs (nrm - RadiusTable::norm[i][j]), std::abs (double (look.w) - RadiusTable::w[i][j]) });
        std::printf ("  Ts %.3f s, T60 %.2f s: w %.5f (table %.5f), ||A|| %.5f (table %.5f), max||A^k|| %.3f\n", ts, t60, w,
                     double (RadiusTable::w[i][j]), nrm, double (RadiusTable::norm[i][j]), double (RadiusTable::peak[i][j]));
    }
    CHECK (err < 2.0e-5, "telemetry table == independent recomputation (finer angle grid), lookup exact on grid (%.2e)", err);
    float wMin = 9.0f, wMax = 0.0f, pkMax = 0.0f;
    for (int i = 0; i < RadiusTable::kTs; ++i)
        for (int j = 0; j < RadiusTable::kT60; ++j)
        {
            wMin = std::min (wMin, RadiusTable::w[i][j]);
            wMax = std::max (wMax, RadiusTable::w[i][j]);
            pkMax = std::max (pkMax, RadiusTable::peak[i][j]);
        }
    std::printf ("  over the table: w(A) in [%.3f, %.3f], max_k ||A^k|| up to %.2f (%+.1f dB)\n", double (wMin), double (wMax), double (pkMax), db (pkMax));
    CHECK (wMax > 1.0, "the shipped (provably stable) loop has w(A) > 1: w <= r < 1 is not necessary for stability");
}

//==============================================================================
// B4: the findings-doc proposal, as stated

void testB4()
{
    std::printf ("\n[B4] Findings-doc proposal A = r (U + s N) / w(U + s N), tested as stated\n");
    const int n = kCoreLines;
    const auto U = A::scatteringMatrix (makeScattering());
    A::Mat N (std::size_t (n * n), 0.0);
    for (int i = 0; i + 1 < n; ++i)
        N[std::size_t ((i + 1) * n + i)] = 1.0; // nilpotent chain: line i (shorter) -> line i+1 (longer)

    double worstPeak = 0.0;
    for (double sigma : { 0.5, 1.0, 2.0, 4.0 })
    {
        A::Mat M = U;
        for (std::size_t k = 0; k < M.size(); ++k)
            M[k] += sigma * N[k];
        const double w = A::numericalRadius (M, n);
        for (auto& v : M)
            v /= w;
        int kPk = 0;
        const double pk = A::peakPowerNorm (M, n, 60, &kPk);
        worstPeak = std::max (worstPeak, pk);
        std::printf ("  sigma %.1f: w(U + sN) = %.3f, ||A|| = %.4f, max_k ||A^k|| = %.4f (k = %d)\n", sigma, w, A::specNorm (M, n), pk, kPk);
    }
    CHECK (worstPeak < 1.06, "w-normalised shear: transient growth <= %.3f (+%.2f dB): no pseudospectral bloom", worstPeak, db (worstPeak));

    // Literal FDN (all-lines readout, delays 4..80 ms, RT60 3 s at s = 2): the envelope never rises
    {
        A::Mat M = U;
        for (std::size_t k = 0; k < M.size(); ++k)
            M[k] += 2.0 * N[k];
        const double w = A::numericalRadius (M, n);
        for (auto& v : M)
            v /= w;
        const double fs = 48000.0;
        const std::size_t nz = static_cast<std::size_t> (n);
        std::vector<int> m (nz);
        for (int i = 0; i < n; ++i)
            m[std::size_t (i)] = int (std::lround (fs * 0.004 * std::pow (20.0, i / double (n - 1)))) | 1;
        std::vector<std::vector<double>> line (nz);
        std::vector<int> pos (nz, 0);
        for (int i = 0; i < n; ++i)
            line[std::size_t (i)].assign (std::size_t (m[std::size_t (i)]), 0.0);
        Vec h (std::size_t (fs * 1.0));
        std::vector<double> y (nz), g (nz);
        for (int i = 0; i < n; ++i)
            g[std::size_t (i)] = std::pow (10.0, -3.0 * m[std::size_t (i)] / (fs * 3.0));
        for (std::size_t t = 0; t < h.size(); ++t)
        {
            double o = 0.0;
            for (int i = 0; i < n; ++i)
            {
                y[std::size_t (i)] = line[std::size_t (i)][std::size_t (pos[std::size_t (i)])] * g[std::size_t (i)];
                o += y[std::size_t (i)];
            }
            for (int i = 0; i < n; ++i)
            {
                double s = (t == 0 && i < 8) ? 1.0 : 0.0;
                for (int j = 0; j < n; ++j)
                    s += M[std::size_t (i * n + j)] * y[std::size_t (j)];
                line[std::size_t (i)][std::size_t (pos[std::size_t (i)])] = s;
                pos[std::size_t (i)] = (pos[std::size_t (i)] + 1) % m[std::size_t (i)];
            }
            h[t] = float (o);
        }
        const auto b = measureBloom (h, fs);
        std::printf ("  literal FDN (s = 2, all-lines readout): crest at %.0f ms, %+.1f dB over the first 20 ms\n", b.crestMs, b.depthDb);
        CHECK (b.crestMs < 30.0 && b.depthDb < 1.0, "the literal design does not bloom forward in time");
    }

    // Counterexample 1: unequal delays. 2 x 2 real A with w(A) = 0.95.
    {
        A::Mat C { 0.9246, -1.0410, 0.8543, -0.8875 };
        const double w = A::numericalRadius (C, 2);
        for (auto& v : C)
            v *= 0.95 / w;
        auto run = [&C] (int m1, int m2) {
            std::vector<double> x1 (6000, 0.0), x2 (6000, 0.0);
            x1[0] = x2[0] = 1.0;
            double late = 0.0;
            for (int t = 1; t < 6000; ++t)
            {
                const double a = t >= m1 ? x1[std::size_t (t - m1)] : 0.0, b = t >= m2 ? x2[std::size_t (t - m2)] : 0.0;
                x1[std::size_t (t)] = C[0] * a + C[1] * b;
                x2[std::size_t (t)] = C[2] * a + C[3] * b;
            }
            for (int t = 5000; t < 6000; ++t)
                late = std::max (late, std::abs (x1[std::size_t (t)]) + std::abs (x2[std::size_t (t)]));
            return late;
        };
        const double equal = run (3, 3), unequal = run (1, 7);
        std::printf ("  counterexample 1: w(A) = %.3f, ||A|| = %.3f; |x| after 5000 samples: equal delays (3, 3) %.2e, delays (1, 7) %.2e\n",
                     A::numericalRadius (C, 2), A::specNorm (C, 2), equal, unequal);
        CHECK (equal < 1.0e-30, "equal delays: decays (Crouzeix applies: z^-m commutes with A)");
        CHECK (! (unequal < 1.0e6), "delays (1, 7): diverges although w(A) = 0.95 < 1");
    }

    // Counterexample 2: switching (automation). w(A1) = w(A2) = 0.9, A2 A1 = diag (3.24, 0).
    {
        const double r = 0.9;
        const A::Mat A1 { 0, 2 * r, 0, 0 }, A2 { 0, 0, 2 * r, 0 };
        double x[2] = { 1.0, 0.0 };
        for (int k = 0; k < 40; ++k)
        {
            const auto& M = (k & 1) ? A1 : A2;
            const double y0 = M[0] * x[0] + M[1] * x[1], y1 = M[2] * x[0] + M[3] * x[1];
            x[0] = y0;
            x[1] = y1;
        }
        const double mag = std::hypot (x[0], x[1]);
        std::printf ("  counterexample 2: w(A1) = %.3f, w(A2) = %.3f; alternating for 40 steps: |x| = %.3e\n", A::numericalRadius (A1, 2),
                     A::numericalRadius (A2, 2), mag);
        CHECK (mag > 1.0e9, "switching between two matrices with w = 0.9 diverges");
    }
}

//==============================================================================
// B5: bloom envelope

void testB5()
{
    std::printf ("\n[B5] Forward-time bloom (impulse response, Mix 100 %%, Damping 0, 48 kHz)\n");
    const double fs = 48000.0;
    BloomModel model;
    bool monotone = true;
    for (int j = 0; j < BloomModel::kT60Points; ++j)
        for (int i = 1; i < BloomModel::kTsPoints; ++i)
            monotone = monotone && model.crestSeconds (BloomModel::tsAt (i), BloomModel::t60At (j)) > model.crestSeconds (BloomModel::tsAt (i - 1), BloomModel::t60At (j));
    CHECK (monotone, "model: crest time strictly increases with the swell RT60 (the Swell inversion is well posed)");

    for (double decay : { 3.0, 6.0 })
    {
        double prevCrest = 0.0;
        bool increasing = true;
        for (double swell : { 80.0, 120.0, 160.0, 200.0, 250.0, 300.0, 350.0, 400.0 })
        {
            BloomEngine e;
            wetOnly (e);
            setAll (e, { { params::bloom, 100.0f }, { params::decayS, float (decay) }, { params::swellMs, float (swell) } });
            e.prepare (fs);
            const auto h = impulseResponse (e, 1.5);
            auto b = measureBloom (h, fs);
            const auto p = e.getModel().predict (1.0, e.swellRt(), decay);
            // Smoothing scaled to the swell (+-crest/8, 15..50 ms): a +-50 ms window drags short, asymmetric crests late.
            const int half = std::clamp (int (p.crestSeconds * 1000.0 / 40.0), 3, 10);
            {
                const auto s = smoothedDb (h, fs, half);
                b.crestMs = 5.0 * double (std::max_element (s.begin(), s.end()) - s.begin()) + 2.5;
            }
            const double achievable = 1000.0 * e.getModel().crestSeconds (e.swellRt(), decay);

            // shape: measured (+-25 ms smoothed) vs model E_out in dB, offset-aligned, from 20 ms after the first sound to 1 s
            const auto sm = smoothedDb (h, fs, 5), sm50 = smoothedDb (h, fs, half);
            const double a = BloomModel::rate (e.swellRt()), c = BloomModel::rate (decay), t0 = e.getModel().transportSeconds();
            std::vector<double> diff;
            for (std::size_t k = std::size_t ((b.firstMs + 20.0) / 5.0); k < 200; ++k)
                diff.push_back (sm[k] - 10.0 * std::log10 (BloomModel::coreEnergy (a, c, (5.0 * double (k) + 2.5) * 1e-3 - t0) + 1e-30));
            auto sorted = diff;
            std::sort (sorted.begin(), sorted.end());
            const double offset = sorted[sorted.size() / 2];
            double shapeErr = 0.0;
            for (double d : diff)
                shapeErr += (d - offset) * (d - offset);
            shapeErr = std::sqrt (shapeErr / double (diff.size()));
            const double crestMax = *std::max_element (sm50.begin(), sm50.end());
            const double atModel = sm50[std::min (sm50.size() - 1, std::size_t (p.crestSeconds * 1000.0 / 5.0))];

            std::printf ("  Decay %.0f s, Swell %3.0f ms -> Ts %.3f s | crest %4.0f ms (model %4.0f; level there %4.1f dB below max) | shape err %.2f dB |"
                         " depth %+5.1f dB (model %+5.1f)\n",
                         decay, swell, e.swellRt(), b.crestMs, 1000 * p.crestSeconds, crestMax - atModel, shapeErr, b.depthDb, p.depthDb);
            CHECK (crestMax - atModel < 1.0, "the model crest lies on the measured crest plateau (%.2f dB below its max)", crestMax - atModel);
            CHECK (std::abs (b.crestMs - 1000 * p.crestSeconds) <= std::max (40.0, 0.25 * 1000 * p.crestSeconds),
                   "smoothed crest %.0f ms within max(40 ms, 25 %%) of the model %.0f ms", b.crestMs, 1000 * p.crestSeconds);
            CHECK (shapeErr < 1.5, "envelope shape follows the energy model (RMS %.2f dB)", shapeErr);
            CHECK (std::abs (achievable - swell) < 2.0, "Swell %.0f ms is reachable at Decay %.0f s (model crest %.1f ms)", swell, decay, achievable);
            CHECK (b.crestMs >= 65.0 && b.crestMs <= 460.0, "crest in the 80-400 ms bloom range (+-15 %%): %.0f ms", b.crestMs);
            if (swell >= 150.0)
                CHECK (b.depthDb >= 6.0, "genuine swell: crest %+.1f dB over the first 20 ms (>= +6 dB)", b.depthDb);
            if (swell >= 250.0)
                CHECK (b.depthDb >= 11.0, "deep swell: %+.1f dB (>= +11 dB)", b.depthDb);
            CHECK (std::abs (b.depthDb - p.depthDb) < 4.0, "model depth within 4 dB (%+.1f vs %+.1f)", b.depthDb, p.depthDb);
            increasing = increasing && b.crestMs >= prevCrest - 10.0;
            prevCrest = b.crestMs;
        }
        CHECK (increasing, "Decay %.0f s: the crest follows Swell monotonically (to the 10 ms window)", decay);
    }

    // Bloom 0: a classic hall (no swell); Bloom 50: early splash + later swell plateau
    for (double bloom : { 0.0, 50.0 })
    {
        BloomEngine e;
        wetOnly (e);
        setAll (e, { { params::bloom, float (bloom) }, { params::decayS, 3.0f }, { params::swellMs, 300.0f } });
        e.prepare (fs);
        const auto b = measureBloom (impulseResponse (e, 1.5), fs);
        std::printf ("  Bloom %3.0f %%: crest %4.0f ms, %+5.1f dB over the first 20 ms\n", bloom, b.crestMs, b.depthDb);
        if (bloom == 0.0)
            CHECK (b.depthDb < 3.0 && b.crestMs < 80.0, "Bloom 0 is a hall: no swell (%+.1f dB at %.0f ms)", b.depthDb, b.crestMs);
    }

    // Short decay: Ts <= T60 caps the crest (documented), and the tail still follows Decay
    {
        BloomEngine e;
        wetOnly (e);
        setAll (e, { { params::bloom, 100.0f }, { params::decayS, 0.8f }, { params::swellMs, 400.0f } });
        e.prepare (fs);
        const auto h = impulseResponse (e, 2.0);
        const auto b = measureBloom (h, fs);
        const double cap = 1000.0 * e.getModel().crestSeconds (0.8, 0.8);
        std::printf ("  Decay 0.8 s, Swell 400 ms: Ts clamped to %.2f s, crest %.0f ms (cap %.0f ms)\n", e.swellRt(), b.crestMs, cap);
        CHECK (std::abs (e.swellRt() - 0.8) < 1e-6 && std::abs (b.crestMs - cap) <= 30.0, "a swell can't outlast the tail: Ts <= Decay");
    }
}

//==============================================================================
// B6: RT60 + damping

void testB6()
{
    std::printf ("\n[B6] RT60 calibration (Schroeder, Bloom 0) and HF damping\n");
    const double fs = 48000.0;
    double prev = 0.0;
    bool mono = true;
    for (double t60 : { 0.5, 1.0, 2.0, 4.0, 8.0 })
    {
        BloomEngine e;
        wetOnly (e);
        setAll (e, { { params::bloom, 0.0f }, { params::decayS, float (t60) } });
        e.prepare (fs);
        const auto h = impulseResponse (e, std::max (1.5, 1.2 * t60));
        const double meas = schroederT60 (h, fs);
        std::printf ("  Decay %.1f s: measured T60 %.3f s (%+.1f %%)\n", t60, meas, 100.0 * (meas / t60 - 1.0));
        CHECK (std::abs (meas / t60 - 1.0) < 0.10, "broadband T60 within 10 %%");
        mono = mono && meas > prev;
        prev = meas;
    }
    CHECK (mono, "measured T60 increases with Decay");

    for (double damp : { 0.0, 50.0, 100.0 })
    {
        BloomEngine e;
        wetOnly (e);
        setAll (e, { { params::bloom, 0.0f }, { params::decayS, 3.0f }, { params::damping, float (damp) } });
        e.prepare (fs);
        const auto h = impulseResponse (e, 4.0);
        const double lo = schroederT60 (bandpass (h, fs, 500.0), fs), hi = schroederT60 (bandpass (h, fs, 5000.0), fs);
        const double want = 1.0 - BloomEngine::kHfSpan * damp / 100.0;
        std::printf ("  Damping %3.0f %%: T60(500 Hz) %.2f s, T60(5 kHz) %.2f s, 5 kHz / Decay %.2f (target %.2f)\n", damp, lo, hi, hi / 3.0, want);
        // First-order damping: a strong 5 kHz cut also lowers the mids a little (documented)
        CHECK (lo / 3.0 > (damp <= 50.0 ? 0.88 : 0.75) && lo / 3.0 < 1.12, "500 Hz band keeps most of the Decay (%.2f s)", lo);
        CHECK (std::abs (hi / 3.0 - want) < 0.05 + 0.15 * want, "5 kHz T60 / Decay follows Damping (%.2f vs %.2f)", hi / 3.0, want);
    }
}

//==============================================================================
// B7: non-explosion under extreme automation

void testB7()
{
    std::printf ("\n[B7] Non-explosion: 12,000 random blocks of extreme automation and abusive input\n");
    for (double fs : { 48000.0, 96000.0 })
    {
        BloomEngine e;
        e.prepare (fs);
        std::mt19937 rng (fs > 50000 ? 99u : 7u);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        std::normal_distribution<float> g (0.0f, 1.0f);
        Vec L (512), R (512);
        bool finite = true;
        double maxOut = 0.0, maxInRms = 0.0;
        long samples = 0;
        for (int b = 0; b < 12000; ++b)
        {
            // every block: every parameter jumps anywhere in its range (Bloom, Swell, Decay, Damping at extremes often)
            for (int p = 0; p < params::count - 1; ++p)
            {
                const auto& s = params::spec (p);
                const float r = u (rng);
                const float v = r < 0.25f ? s.minValue : (r < 0.5f ? s.maxValue : s.minValue + u (rng) * (s.maxValue - s.minValue));
                e.setParameter (p, v);
            }
            e.setParameter (params::mix, 100.0f);
            e.setParameter (params::outputDb, 0.0f);
            e.setParameter (params::bypass, u (rng) < 0.02f ? 1.0f : 0.0f);
            const int n = 1 + int (u (rng) * 511.0f);
            const float level = u (rng) < 0.1f ? 100.0f : (u (rng) < 0.5f ? 1.0f : 0.01f); // +40 dB bursts
            for (int i = 0; i < n; ++i)
            {
                L[std::size_t (i)] = level * g (rng);
                R[std::size_t (i)] = level * g (rng);
            }
            maxInRms = std::max (maxInRms, double (level));
            const bool poison = u (rng) < 0.01f;
            if (poison)
            {
                L[0] = std::numeric_limits<float>::quiet_NaN();
                R[std::size_t (n - 1)] = std::numeric_limits<float>::infinity();
            }
            Vec inL (L.begin(), L.begin() + n), inR (R.begin(), R.begin() + n);
            e.process (L.data(), R.data(), n);
            for (int i = 0; i < n; ++i)
            {
                const bool inFinite = std::isfinite (inL[std::size_t (i)]) && std::isfinite (inR[std::size_t (i)]);
                if (! inFinite)
                    continue; // the dry path passes a non-finite input sample through (Mix < 100 / bypass); the tank never sees it
                finite = finite && std::isfinite (L[std::size_t (i)]) && std::isfinite (R[std::size_t (i)]);
                maxOut = std::max ({ maxOut, double (std::fabs (L[std::size_t (i)])), double (std::fabs (R[std::size_t (i)])) });
            }
            samples += n;
        }
        const auto en = e.getTank().stageEnergy();
        std::printf ("  %.0f kHz: %ld samples, max |out| %.1f (input RMS up to %.0f = +40 dBFS), tank energy at end %.3g\n", fs / 1000, samples, maxOut,
                     maxInRms, en.core + en.s0 + en.s1);
        CHECK (finite, "%.0f kHz: output finite for every finite input sample", fs / 1000);
        CHECK (maxOut < 4000.0, "%.0f kHz: output bounded (%.1f)", fs / 1000, maxOut);
    }

    // Sustained worst case: Decay 20 s, Swell 400 ms, Bloom swept 0 <-> 100 % every 5 ms, loud noise for 20 s
    {
        const double fs = 48000.0;
        BloomEngine e;
        setAll (e, { { params::decayS, 20.0f }, { params::swellMs, 400.0f }, { params::mix, 100.0f }, { params::damping, 0.0f } });
        e.prepare (fs);
        const int B = 240;
        Vec L, R;
        double maxOut = 0.0, lateRms = 0.0;
        long lateN = 0;
        for (int b = 0; b < int (20.0 * fs / B); ++b)
        {
            e.setParameter (params::bloom, (b & 1) ? 100.0f : 0.0f);
            L = noise (B, 0.25, unsigned (2 * b + 1));
            R = noise (B, 0.25, unsigned (2 * b + 2));
            e.process (L.data(), R.data(), B);
            for (int i = 0; i < B; ++i)
            {
                maxOut = std::max (maxOut, double (std::fabs (L[std::size_t (i)])));
                if (b > int (15.0 * fs / B))
                {
                    lateRms += double (L[std::size_t (i)]) * L[std::size_t (i)];
                    ++lateN;
                }
            }
        }
        lateRms = std::sqrt (lateRms / double (lateN));
        std::printf ("  Decay 20 s + Bloom toggled every 5 ms, 20 s of -12 dBFS noise: max |out| %.2f, wet RMS (15-20 s) %.3f\n", maxOut, lateRms);
        CHECK (maxOut < 20.0 && lateRms < 2.0, "sustained: wet settles at a bounded level (steady state, no runaway)");
    }
}

//==============================================================================
// B8: certificate

void testB8()
{
    std::printf ("\n[B8] Stability certificate: V = p0 E_S0 + p1 E_S1 + E_core + mu |s|^2 never increases (zero input)\n");
    for (double fs : { 44100.0, 192000.0 })
    {
        BloomTank tank;
        tank.prepare (fs, 20.0, 20.0);
        const auto& cert = tank.getCertificate();
        std::printf ("  %.1f kHz: g <= %.5f, a1 <= %.6f -> p1 %.1f, p0 %.4g, mu %.4f; worst-case core gain %.1f dB\n", fs / 1000, cert.gMax, cert.aMax,
                     cert.p1, cert.p0, cert.mu, cert.boundDb());
        std::mt19937 rng (5);
        std::uniform_real_distribution<double> u (0.0, 1.0);
        std::normal_distribution<float> g (0.0f, 1.0f);
        float oL, oR;
        tank.setDecay (20.0, 20.0, 1.0);
        for (int i = 0; i < int (0.5 * fs); ++i) // prime every stage with energy
            tank.tick (0.3f * g (rng), 0.3f * g (rng), g (rng), g (rng), oL, oR, false);

        const int stride = 16, steps = int (fs > 100000 ? 900 : 3000);
        double V = tank.lyapunov(), V0 = V;
        auto E = tank.stageEnergy();
        double Eprev = E.s0 + E.s1 + E.core;
        int vUp = 0, eUp = 0;
        double worstRise = 0.0;
        for (int s = 0; s < steps; ++s)
        {
            for (int k = 0; k < stride; ++k)
            {
                // every sample: re-randomise every gain inside the certified ranges (Decay 0.3..20 s, Ts <= Decay, damping 0..1)
                const double t60 = 0.3 * std::pow (20.0 / 0.3, u (rng));
                const double ts = std::min (t60, 0.03 * std::pow (20.0 / 0.03, u (rng)));
                tank.setDecay (t60, ts, 0.1 + 0.9 * u (rng));
                tank.tick (0.0f, 0.0f, 0.0f, 0.0f, oL, oR, false);
            }
            const double Vn = tank.lyapunov();
            const auto En = tank.stageEnergy();
            const double Etot = En.s0 + En.s1 + En.core;
            if (Vn > V * (1.0 + 1.0e-6))
            {
                ++vUp;
                worstRise = std::max (worstRise, Vn / V - 1.0);
            }
            eUp += Etot > Eprev ? 1 : 0;
            V = Vn;
            Eprev = Etot;
        }
        std::printf ("  %.1f kHz: %d x %d samples with gains re-randomised every sample: V rose %d times (worst %.2e), V / V0 = %.3g;"
                     " unweighted energy rose %d times\n", fs / 1000, steps, stride, vUp, worstRise, V / V0, eUp);
        CHECK (vUp == 0, "%.1f kHz: V never increases (worst relative rise %.2e)", fs / 1000, worstRise);
        CHECK (V < V0, "%.1f kHz: V strictly decreased overall", fs / 1000);
        CHECK (eUp > 0, "%.1f kHz: the unweighted energy does rise at times (non-normal transfer): the weights matter", fs / 1000);
    }
}

//==============================================================================
// B9: block-size invariance

struct Event
{
    long at;
    int index;
    float value;
};

Vec runBlocks (const Vec& inL, const Vec& inR, const std::vector<Event>& events, const std::vector<int>& pattern, bool mono, Vec* outR = nullptr)
{
    BloomEngine e;
    e.prepare (48000.0);
    Vec L = inL, R = inR;
    long pos = 0;
    std::size_t ev = 0, pi = 0;
    const long n = long (L.size());
    while (pos < n)
    {
        while (ev < events.size() && events[ev].at <= pos)
        {
            e.setParameter (events[ev].index, events[ev].value);
            ++ev;
        }
        long len = std::min<long> (pattern[pi++ % pattern.size()], n - pos);
        if (ev < events.size())
            len = std::min (len, events[ev].at - pos);
        e.process (L.data() + pos, mono ? nullptr : R.data() + pos, int (len));
        pos += len;
    }
    if (outR != nullptr)
        *outR = R;
    return L;
}

void testB9()
{
    std::printf ("\n[B9] Block-size invariance (bit-identical output)\n");
    const std::size_t n = 48000 * 3;
    Vec L = noise (n, 0.1, 1), R = noise (n, 0.1, 2);
    for (std::size_t i = 0; i < n; i += 9000)
        L[i] = R[i] = 0.9f;
    std::vector<Event> events { { 3000, params::bloom, 100.0f }, { 9000, params::swellMs, 380.0f }, { 20000, params::decayS, 12.0f },
                                { 30000, params::damping, 90.0f }, { 41000, params::predelayMs, 120.0f }, { 52000, params::lowCutHz, 600.0f },
                                { 60000, params::width, 0.0f }, { 70000, params::mix, 80.0f }, { 80000, params::outputDb, -6.0f },
                                { 90000, params::bypass, 1.0f }, { 95000, params::bypass, 0.0f }, { 110000, params::bloom, 0.0f },
                                { 120000, params::decayS, 0.3f } };
    std::mt19937 rng (4);
    std::vector<int> random;
    for (int i = 0; i < 4000; ++i)
        random.push_back (1 + int (rng() % 700));
    Vec refR;
    const Vec ref = runBlocks (L, R, events, { 512 }, false, &refR);
    bool same = true;
    for (const auto& pat : { std::vector<int> { 1 }, std::vector<int> { 3 }, std::vector<int> { 64 }, random })
    {
        Vec r;
        const Vec l = runBlocks (L, R, events, pat, false, &r);
        same = same && bitEqual (l, ref) && bitEqual (r, refR);
    }
    CHECK (same, "stereo: 1 / 3 / 64 / 512 / random blocks bit-identical under 13 automation events");
    const Vec m512 = runBlocks (L, R, events, { 512 }, true), m1 = runBlocks (L, R, events, { 1 }, true), mr = runBlocks (L, R, events, random, true);
    CHECK (bitEqual (m512, m1) && bitEqual (m512, mr), "mono: bit-identical across block sizes");
    double e = 0.0;
    for (std::size_t i = n / 2; i < n; ++i)
        e += double (ref[i]) * ref[i];
    CHECK (e > 1.0, "the reference run is not silent");
}

//==============================================================================
// B10: latency, mix, bypass, gain, width

void testB10()
{
    std::printf ("\n[B10] Zero latency, Mix 0, bypass, Output, Width\n");
    const double fs = 48000.0;
    BloomEngine probe;
    probe.prepare (fs);
    CHECK (probe.latencySamples() == 0, "latency 0 samples");

    // Mix 0: bit-exact dry, while every other parameter is automated
    {
        BloomEngine e;
        setAll (e, { { params::mix, 0.0f } });
        e.prepare (fs);
        const Vec inL = noise (48000, 0.2, 3), inR = noise (48000, 0.2, 4);
        Vec L = inL, R = inR;
        std::mt19937 rng (8);
        for (int b = 0; b < 48000 / 256; ++b)
        {
            e.setParameter (params::bloom, float (rng() % 101));
            e.setParameter (params::decayS, 0.3f + float (rng() % 1970) * 0.01f);
            e.setParameter (params::width, float (rng() % 151));
            e.process (L.data() + b * 256, R.data() + b * 256, 256);
        }
        CHECK (bitEqual (L, inL) && bitEqual (R, inR), "Mix 0 %% = the input, bit-exact (zero latency), under automation");
    }

    // Bypass: parameter and host; 20 ms linear crossfade then bit-exact input
    for (int host = 0; host < 2; ++host)
    {
        BloomEngine e;
        setAll (e, { { params::mix, 60.0f } });
        e.prepare (fs);
        Vec L = noise (48000, 0.2, 5), R = noise (48000, 0.2, 6);
        e.process (L.data(), R.data(), 24000);
        if (host)
            e.setHostBypassed (true);
        else
            e.setParameter (params::bypass, 1.0f);
        const Vec inL (L.begin() + 24000, L.end());
        e.process (L.data() + 24000, R.data() + 24000, 24000);
        const int fade = int (std::ceil (0.020 * fs));
        bool exact = true;
        for (int i = fade + 1; i < 24000; ++i)
            exact = exact && L[std::size_t (24000 + i)] == inL[std::size_t (i)];
        CHECK (exact, "%s bypass: bit-exact input after the 20 ms crossfade", host ? "host" : "parameter");
        // un-bypass: back to the wet mix (clickless ramp)
        if (host)
            e.setHostBypassed (false);
        else
            e.setParameter (params::bypass, 0.0f);
        // The tank kept running while bypassed, so the wet tail fades back in along the 20 ms ramp (no jump).
        Vec L2 (4800, 0.0f), R2 (4800, 0.0f);
        e.process (L2.data(), R2.data(), 4800);
        double first = 0.0, settled = 0.0;
        for (int i = 0; i < 48; ++i)
            first += double (L2[std::size_t (i)]) * L2[std::size_t (i)];
        for (int i = 1000; i < 2000; ++i)
            settled += double (L2[std::size_t (i)]) * L2[std::size_t (i)];
        const double ratio = std::sqrt (first / 48.0) / std::sqrt (settled / 1000.0);
        CHECK (ratio < 0.1 && settled > 0.0, "%s un-bypass: the wet ramps in (first 1 ms at %.3f of the settled level)", host ? "host" : "parameter", ratio);
    }

    // Output gain (exact at Mix 0), Width 0 = mono wet
    {
        BloomEngine e;
        setAll (e, { { params::mix, 0.0f }, { params::outputDb, -12.0f } });
        e.prepare (fs);
        Vec L (4800, 0.5f), R (4800, 0.5f);
        e.process (L.data(), R.data(), 4800);
        CHECK (std::abs (db (L[4799] / 0.5) + 12.0) < 1e-4, "Output -12 dB exact (%.5f dB)", db (L[4799] / 0.5));
    }
    {
        BloomEngine e;
        setAll (e, { { params::mix, 100.0f }, { params::width, 0.0f } });
        e.prepare (fs);
        Vec L = noise (24000, 0.2, 7), R = noise (24000, 0.2, 8);
        e.process (L.data(), R.data(), 24000);
        CHECK (bitEqual (L, R), "Width 0 %% at Mix 100 %%: L == R bit-exact");
    }
}

//==============================================================================
// B11: telemetry

void testB11()
{
    std::printf ("\n[B11] Telemetry\n");
    const double fs = 48000.0;
    BloomEngine e;
    MeteringSnapshot meters;
    e.setMeteringSnapshot (&meters);
    setAll (e, { { params::bloom, 100.0f }, { params::swellMs, 250.0f }, { params::decayS, 5.0f }, { params::mix, 50.0f } });
    e.prepare (fs);

    // impulse then silence, random blocks; collect every frame
    const std::size_t n = std::size_t (fs * 1.0);
    Vec L (n, 0.0f), R (n, 0.0f);
    L[0] = R[0] = 1.0f;
    std::mt19937 rng (2);
    std::vector<BloomTelemetryFrame> frames;
    std::size_t pos = 0;
    while (pos < n)
    {
        const int len = int (std::min<std::size_t> (1 + rng() % 900, n - pos));
        e.process (L.data() + pos, R.data() + pos, len);
        pos += std::size_t (len);
        BloomTelemetryFrame f;
        while (e.telemetry().tryPop (f))
            frames.push_back (f);
    }
    CHECK (frames.size() == n / kFrameSamples, "one frame per 256 samples for random blocks (%zu)", frames.size());
    bool seq = true, ranges = true;
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        const auto& f = frames[i];
        seq = seq && f.sequence == std::uint32_t (i + 1);
        for (float v : f.coreEnergy)
            ranges = ranges && v >= 0.0f && v <= 1.0f;
        for (float v : f.swellEnergy)
            ranges = ranges && v >= 0.0f && v <= 1.0f;
        float cmax = 0.0f;
        for (float v : f.bloomCurve)
        {
            ranges = ranges && v >= 0.0f && v <= 1.0f;
            cmax = std::max (cmax, v);
        }
        ranges = ranges && cmax > 0.99f && f.loopGain > 0.0f && f.loopGain < 1.0f && f.swellShare >= 0.0f && f.swellShare <= 1.0f
                 && std::isfinite (f.guaranteeDb) && f.guaranteeDb > 0.0f && f.numericalRadius > 0.5f && f.numericalRadius < 2.0f
                 && f.matrixNorm >= f.numericalRadius - 1e-4f && f.matrixNorm <= 2.0f * f.numericalRadius + 1e-4f;
    }
    CHECK (seq, "sequence numbers are 1, 2, 3, ...");
    CHECK (ranges, "every field in range (energies, curve max 1, loopGain < 1, w <= ||A|| <= 2w, share 0..1)");
    const auto& last = frames.back();
    const auto p = e.getModel().predict (1.0, e.swellRt(), 5.0);
    std::printf ("  crestMs %.1f (model %.1f), swellCrestMs %.1f, depth %+.1f dB, Ts %.3f s, w %.4f, ||A|| %.4f, transient %+.1f dB, loop %.5f, bound %.1f dB\n",
                 double (last.crestMs), 1000 * p.crestSeconds, double (last.swellCrestMs), double (last.swellDepthDb), double (last.swellRtS),
                 double (last.numericalRadius), double (last.matrixNorm), double (last.transientGainDb), double (last.loopGain), double (last.guaranteeDb));
    CHECK (std::abs (last.crestMs - 1000 * p.crestSeconds) < 0.5 && std::abs (last.swellCrestMs - 250.0f) < 3.0f, "crest fields match the model and the Swell target");
    // "inhale": the swell stages hold most of the energy just after the hit, the core later
    const float early = frames[2].swellShare, late = frames[frames.size() - 1].swellShare;
    std::printf ("  swellShare: %.2f at %.0f ms, %.2f at %.0f ms\n", double (early), 3 * 256 / 48.0, double (late), frames.size() * 256 / 48.0);
    CHECK (early > 0.5 && late < 0.2, "swellShare tracks the inhale (%.2f -> %.2f)", double (early), double (late));

    // Bloom 0: crest at 0, depth ~0
    {
        BloomEngine h;
        setAll (h, { { params::bloom, 0.0f } });
        h.prepare (fs);
        Vec a (2048, 0.0f), b (2048, 0.0f);
        h.process (a.data(), b.data(), 2048);
        BloomTelemetryFrame f {};
        while (h.telemetry().tryPop (f))
        {
        }
        CHECK (f.crestMs == 0.0f && std::abs (f.swellDepthDb) < 0.5f, "Bloom 0: crestMs 0, depth ~0 dB (hall; %+.2f dB)", double (f.swellDepthDb));
    }

    // consumer
    BloomTelemetryConsumer c;
    Vec a = noise (4096, 0.3, 9), b = noise (4096, 0.3, 10);
    a[100] = 0.99f;
    e.process (a.data(), b.data(), 4096);
    const int popped = c.tick (e.telemetry(), &meters, 1.0);
    const auto& v = c.getView();
    CHECK (popped == 16 && v.live && v.hasFrame, "consumer drains 16 frames, live");
    CHECK (v.frame.inputPeak >= 0.99f && v.inputPeakL >= 0.99f, "peaks max-accumulate over the drained frames + metering");
    CHECK (v.wetHistory.back() > 0.0f && v.activeVoiceOrModeCount > 0, "wet history + active nodes (%u)", v.activeVoiceOrModeCount);
    c.tick (e.telemetry(), &meters, 1.3);
    CHECK (! c.getView().live && c.getView().frame.inputPeak == 0.0f, "not live 250 ms after the last frame; peaks cleared");
    for (int i = 0; i < 60; ++i)
        c.tick (e.telemetry(), &meters, 1.3 + i / 60.0);
    float lit = 0.0f;
    for (float x : c.getView().frame.coreEnergy)
        lit = std::max (lit, x);
    CHECK (lit == 0.0f, "node energies fade to 0 when not live");
    e.process (a.data(), b.data(), 1024);
    c.discardPending (e.telemetry());
    BloomTelemetryFrame f;
    CHECK (! e.telemetry().tryPop (f) && ! c.getView().hasFrame, "discardPending empties the ring");
}

//==============================================================================
// B12: contract

void testB12()
{
    std::printf ("\n[B12] Parameter contract\n");
    std::set<std::string> ids;
    bool hostIds = true;
    for (int i = 0; i < params::count; ++i)
    {
        hostIds = hostIds && params::spec (i).hostId == std::uint32_t (i + 1);
        ids.insert (params::spec (i).id);
        const auto& s = params::spec (i);
        hostIds = hostIds && s.defaultValue >= s.minValue && s.defaultValue <= s.maxValue;
    }
    CHECK (hostIds && params::count == 10, "HostID == index + 1 for 10 parameters, defaults in range");
    CHECK (ids.size() == std::size_t (params::count), "string IDs unique");
    CHECK (std::string (params::spec (params::bypass).id) == "bypass" && params::bypass == params::count - 1, "bypass is the last parameter");

    float v = 0.0f;
    CHECK (params::parseValue (params::swellMs, "0.25 s", v) && v == 250.0f, "Swell parses \"0.25 s\" -> 250");
    CHECK (params::parseValue (params::decayS, "1500 ms", v) && std::abs (v - 1.5f) < 1e-6f, "Decay parses \"1500 ms\" -> 1.5");
    CHECK (params::parseValue (params::lowCutHz, "1 kHz", v) && v == 1000.0f, "Low Cut parses \"1 kHz\"");
    CHECK (params::parseValue (params::bloom, "hall", v) && v == 0.0f && params::parseValue (params::bloom, "Bloom", v) && v == 100.0f, "Bloom parses hall / bloom");
    CHECK (params::parseValue (params::bloom, "250", v) && v == 100.0f, "clamps to the range");
    CHECK (! params::parseValue (params::mix, "abc", v), "unreadable text is rejected");
    CHECK (params::legalise (params::decayS, std::numeric_limits<float>::quiet_NaN()) == params::spec (params::decayS).defaultValue, "NaN -> default");
    CHECK (params::formatValue (params::decayS, 4.0f) == "4.00 s" && params::formatValue (params::decayS, 12.5f) == "12.5 s", "Decay text");
    CHECK (params::formatValue (params::swellMs, 180.0f) == "180 ms" && params::formatValue (params::bypass, 1.0f) == "On", "Swell / bypass text");
    for (int i : { params::swellMs, params::decayS, params::predelayMs, params::lowCutHz })
    {
        const auto& s = params::spec (i);
        const double k = params::skewFactor (s);
        const double mid = s.minValue + (s.maxValue - s.minValue) * std::pow (0.5, 1.0 / k);
        CHECK (std::abs (mid - s.skewCentre) < 1e-3 * s.skewCentre, "%s skew puts %.0f at mid travel (skew %.4f)", s.name, double (s.skewCentre), k);
    }
}

//==============================================================================
// B13: real time

void testB13()
{
    std::printf ("\n[B13] Real time\n");
    {
        BloomEngine e;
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
        BloomEngine e;
        Vec L = noise (256, 0.2, 4), R = noise (256, 0.2, 5);
        const Vec l0 = L, r0 = R;
        e.process (L.data(), R.data(), 256);
        CHECK (bitEqual (L, l0) && bitEqual (R, r0), "unprepared engine passes audio through untouched");
    }
    {
        bool finite = true;
        for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            BloomEngine e;
            setAll (e, { { params::decayS, 20.0f }, { params::bloom, 100.0f }, { params::swellMs, 400.0f }, { params::mix, 100.0f } });
            e.prepare (fs);
            Vec L = noise (std::size_t (fs), 100.0, 6), R = noise (std::size_t (fs), 100.0, 7);
            e.process (L.data(), R.data(), int (L.size()));
            for (std::size_t i = 0; i < L.size(); ++i)
                finite = finite && std::isfinite (L[i]) && std::isfinite (R[i]);
        }
        CHECK (finite, "44.1-192 kHz at +40 dBFS, Decay 20 s, Bloom 100 %%: finite");
    }
    {
        BloomEngine e;
        bool ok = true;
        for (double fs : { 44100.0, 96000.0, 48000.0 })
        {
            e.prepare (fs);
            Vec L = noise (4096, 0.2, 8), R = noise (4096, 0.2, 9);
            e.process (L.data(), R.data(), 4096);
            for (float x : L)
                ok = ok && std::isfinite (x);
            ok = ok && e.getTank().getDelays().maxCore() == designDelays (fs).maxCore();
        }
        CHECK (ok, "re-prepare 44.1 -> 96 -> 48 kHz");
    }
}

//==============================================================================
// B14: CPU

void testB14()
{
    std::printf ("\n[B14] CPU (best of 3 x 5 s, stereo, 512-sample blocks, input generation included)\n");
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        BloomEngine e;
        setAll (e, { { params::mix, 50.0f }, { params::bloom, 70.0f } });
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
        std::printf ("  %5.1f kHz: %.2f %%\n", rate / 1000, pct);
        CHECK (rate > 50000.0 || pct < 1.0, "under 1 %% of one core at %.1f kHz (%.2f %%)", rate / 1000, pct);
    }
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter run { argc, argv };
    if (run ("B1")) testB1();
    if (run ("B2")) testB2();
    if (run ("B3")) testB3();
    if (run ("B4")) testB4();
    if (run ("B5")) testB5();
    if (run ("B6")) testB6();
    if (run ("B7")) testB7();
    if (run ("B8")) testB8();
    if (run ("B9")) testB9();
    if (run ("B10")) testB10();
    if (run ("B11")) testB11();
    if (run ("B12")) testB12();
    if (run ("B13")) testB13();
    if (run ("B14")) testB14();
    return sousa::test::summarise();
}

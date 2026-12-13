// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-019 VELVET TORUS & THORP BUTTERFLY harness (framework-free: torus map, butterfly, VelvetEngine,
// VelvetTelemetryConsumer, parameter contract). Sections:
//   W1  Thorp butterfly: ||B v|| <= ||v|| in float (10^6 draws, ramps included); {0, pi/2} angles = exactly the Thorp
//       switch layers (signed permutation); one sweep sends one card to all 32 positions; pi/4 spreads one line's
//       energy to exactly 1/32 everywhere after d = 5 stages (and to only 2^s lines after s < 5)
//   W2  T^3 map: exact lattice bijection (inverse), integer sine accuracy, bit-exact reference trajectory; the
//       Lyapunov / spectrum tradeoff (K = 0.2: lambda 0, LFO-like lines; K = 2: chaotic, flat); engine modulation
//       psi(t): C^2-smooth, spike-free vs a sine LFO, non-repeating
//   W3  Zero pitch warble: the shuffled path's response is e^{-iwD} x REAL at any frequency / time (pure AM theorem);
//       strobe tuner (axis phase) at 110 / 440 / 1760 / 7040 Hz, 100 % wet vs a classic delay-modulated chorus;
//       long-term pitch; Mix 50 and Cloud measured as bounded PM (not exact, reported)
//   W4  Piano-like chord (3 notes x 8 inharmonic partials), 100 % wet: every resolvable partial pitch-locked
//   W5  Constant-power shuffling on broadband input; stereo decorrelation; Width 0 -> mono; AM depth on a sine (reported)
//   W6  Passivity: storage function non-increasing sample block by block under random automation (Cloud 100); Cloud RT60
//       vs prediction; Size jumps + everything automated: bounded and finite; butterflyGain <= 1
//   W7  Latency 0; Mix 0 bit-exact under automation; dry aligned at n = 0; wet starts at D - max offset
//   W8  Block-size invariance (bit-identical for 1 / 3 / 64 / 512 / random blocks, stereo + mono, with automation)
//   W9  Bypass (parameter + host), Output gain
//   W10 Non-explosion: +40 dBFS, NaN / Inf, 10,000 randomly automated blocks; Size sweeps add no clicks
//   W11 Telemetry: cadence, ranges, lock flags, torus / trail / taps / probes; consumer
//   W12 Parameter contract: HostIDs, IDs, text round trips, skew centres
//   W13 Real time: 0 allocations in process() under automation, unprepared pass-through, 44.1-192 kHz, re-prepare
//   W14 CPU benchmark (opt-in, label `benchmark`)
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/velvet_validation.cpp -o velvet_validation && ./velvet_validation

#include "plugins/velvet_torus/dsp/velvet_engine.h"
#include "plugins/velvet_torus/source/velvet_telemetry_consumer.h"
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
using namespace sousa::velvet;
using sousa::test::db;
using Vec = std::vector<float>;
using cd = std::complex<double>;

namespace
{
constexpr double kPi = std::numbers::pi;

//==============================================================================
// helpers

void setAll (VelvetEngine& e, std::initializer_list<std::pair<int, float>> values)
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

Vec sine (std::size_t n, double hz, double amp, double fs, double phase = 0.0)
{
    Vec v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = float (amp * std::sin (2.0 * kPi * hz * double (i) / fs + phase));
    return v;
}

/// Processes in clamped blocks of `block` samples (the final partial block is clamped, never overrun).
void render (VelvetEngine& e, Vec& L, Vec* R, int block = 512)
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

void drain (VelvetEngine& e, std::vector<VelvetTelemetryFrame>* out = nullptr)
{
    VelvetTelemetryFrame f;
    while (e.telemetry().tryPop (f))
        if (out != nullptr)
            out->push_back (f);
}

/// Strobe-tuner reading against f0: Hann-windowed complex demodulation (window `win` s, hop 5 ms). The AXIS phase
/// arg(z^2) / 2 is what a strobe shows: a real AM gain crossing zero (a sign flip at zero amplitude) is not a pitch.
struct Tuner
{
    double meanCents = 0.0;    ///< long-term pitch from the axis phase drift
    double p99Cents = 0.0;     ///< 99th percentile |cents| among windows above `gate` x the median level (-20 dB)
    double rmsCents = 0.0;     ///< level^2-weighted RMS cents
    double maxPhase = 0.0;     ///< max |axis phase - linear fit| (rad)
    double levelRangeDb = 0.0; ///< p99 / p1 window level (the AM depth)
};

Tuner tune (const Vec& y, double f0, double fs, double win, double skip, double gate = 0.1)
{
    const std::size_t W = std::size_t (win * fs), hop = std::size_t (0.005 * fs), start = std::size_t (skip * fs);
    std::vector<double> win0 (W);
    for (std::size_t i = 0; i < W; ++i)
        win0[i] = 0.5 - 0.5 * std::cos (2.0 * kPi * double (i) / double (W));
    std::vector<double> ax, amp;
    const double w0 = 2.0 * kPi * f0 / fs;
    for (std::size_t s = start; s + W <= y.size(); s += hop)
    {
        double re = 0.0, im = 0.0;
        for (std::size_t i = 0; i < W; ++i)
        {
            const double ph = w0 * double (s + i);
            const double v = win0[i] * double (y[s + i]);
            re += v * std::cos (ph);
            im -= v * std::sin (ph);
        }
        const cd z (re, im);
        ax.push_back (std::arg (z * z));
        amp.push_back (std::abs (z));
    }
    for (std::size_t i = 1; i < ax.size(); ++i)
    {
        double d = ax[i] - ax[i - 1];
        while (d > kPi)
            d -= 2.0 * kPi;
        while (d < -kPi)
            d += 2.0 * kPi;
        ax[i] = ax[i - 1] + d;
    }
    Tuner r;
    const double dt = double (hop) / fs, T = dt * double (ax.size() - 1);
    auto cents = [f0] (double hz) { return 1200.0 * std::log2 (1.0 + hz / f0); };
    r.meanCents = cents (0.5 * (ax.back() - ax.front()) / (2.0 * kPi * T));
    std::vector<double> sorted = amp;
    std::sort (sorted.begin(), sorted.end());
    const double med = sorted[sorted.size() / 2];
    std::vector<double> c;
    double wsum = 0.0, csum = 0.0;
    for (std::size_t i = 1; i < ax.size(); ++i)
    {
        const double cc = cents (0.5 * (ax[i] - ax[i - 1]) / (2.0 * kPi * dt));
        const double a = 0.5 * (amp[i] + amp[i - 1]);
        wsum += a * a;
        csum += a * a * cc * cc;
        if (a > gate * med)
            c.push_back (std::abs (cc));
    }
    r.rmsCents = std::sqrt (csum / std::max (wsum, 1e-300));
    std::sort (c.begin(), c.end());
    r.p99Cents = c.empty() ? 0.0 : c[std::size_t (0.99 * double (c.size() - 1))];
    const double slope = (ax.back() - ax.front()) / double (ax.size() - 1);
    for (std::size_t i = 0; i < ax.size(); ++i)
        r.maxPhase = std::max (r.maxPhase, 0.5 * std::abs (ax[i] - ax.front() - slope * double (i)));
    r.levelRangeDb = db (sorted[std::size_t (0.99 * double (sorted.size() - 1))] / std::max (1e-300, sorted[std::size_t (0.01 * double (sorted.size() - 1))]));
    return r;
}

/// A classic chorus voice: x(t - tau(t)), tau = 12 ms + depth sin(2 pi rate t), evaluated exactly (ideal interpolation:
/// only the Doppler term remains), mixed with `dry` x(t).
Vec classicChorus (double f0, double fs, double secs, double rate, double depthMs, double dry)
{
    const std::size_t n = std::size_t (secs * fs);
    Vec y (n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = double (i) / fs;
        const double tau = 0.012 + depthMs * 1.0e-3 * std::sin (2.0 * kPi * rate * t);
        y[i] = float (0.5 * (dry * std::sin (2.0 * kPi * f0 * t) + std::sqrt (1.0 - dry * dry) * std::sin (2.0 * kPi * f0 * (t - tau))));
    }
    return y;
}

Vec runSine (double f0, double fs, double secs, std::initializer_list<std::pair<int, float>> values, bool rightOut = false)
{
    VelvetEngine e;
    setAll (e, values);
    e.prepare (fs);
    Vec L = sine (std::size_t (secs * fs), f0, 0.5, fs), R = L;
    render (e, L, &R);
    return rightOut ? R : L;
}

/// Welch PSD (Hann, 50 % overlap, mean removed per segment).
std::vector<double> welch (const std::vector<double>& x, std::size_t nfft)
{
    std::vector<double> psd (nfft / 2 + 1, 0.0);
    int segs = 0;
    for (std::size_t start = 0; start + nfft <= x.size(); start += nfft / 2)
    {
        std::vector<cd> a (nfft);
        double mean = 0.0;
        for (std::size_t i = 0; i < nfft; ++i)
            mean += x[start + i];
        mean /= double (nfft);
        for (std::size_t i = 0; i < nfft; ++i)
            a[i] = (x[start + i] - mean) * (0.5 - 0.5 * std::cos (2.0 * kPi * double (i) / double (nfft)));
        sousa::test::fft (a);
        for (std::size_t k = 0; k <= nfft / 2; ++k)
            psd[k] += std::norm (a[k]);
        ++segs;
    }
    for (auto& p : psd)
        p /= double (std::max (1, segs));
    return psd;
}

/// Flatness (geo / arith) and peak / median of psd[lo, hi).
void spectralShape (const std::vector<double>& psd, std::size_t lo, std::size_t hi, double& flat, double& peakOverMedian)
{
    std::vector<double> b (psd.begin() + std::ptrdiff_t (lo), psd.begin() + std::ptrdiff_t (hi));
    double lg = 0.0, ar = 0.0;
    for (double v : b)
    {
        lg += std::log (v + 1e-300);
        ar += v;
    }
    flat = std::exp (lg / double (b.size())) / (ar / double (b.size()));
    std::sort (b.begin(), b.end());
    peakOverMedian = b.back() / std::max (1e-300, b[b.size() / 2]);
}

//==============================================================================
// W1

void testW1()
{
    std::printf ("\n[W1] Continuous Thorp butterfly (N = 32, d = 5, 80 Givens rotations)\n");
    std::mt19937 rng (11);
    std::uniform_real_distribution<float> ang (-3.2f, 3.2f), val (-1.0f, 1.0f);

    // (a) passivity of the computed result, static and ramped coefficients
    double worst = 0.0, lowest = 2.0;
    for (int trial = 0; trial < 20000; ++trial)
    {
        Butterfly b;
        float psi[kRotations], psi2[kRotations];
        for (int k = 0; k < kRotations; ++k)
        {
            psi[k] = ang (rng);
            psi2[k] = ang (rng);
        }
        b.jumpTo (psi);
        b.rampTo (psi2, 32); // large jumps: chords deep inside the circle -> strongest test of the bound
        for (int s = 0; s < 50; ++s)
        {
            float v[kLines];
            double n0 = 0.0, n1 = 0.0;
            for (float& x : v)
            {
                x = val (rng);
                n0 += double (x) * x;
            }
            b.apply (v);
            for (float x : v)
                n1 += double (x) * x;
            worst = std::max (worst, std::sqrt (n1 / n0));
            if (s == 0)
                lowest = std::min (lowest, std::sqrt (n1 / n0));
            if (s < 31)
                b.advance();
        }
    }
    std::printf ("  10^6 random (v, psi, ramp) draws: max ||Bv|| / ||v|| = %.9f; static min = %.9f\n", worst, lowest);
    CHECK (worst <= 1.0, "||B v||_2 <= ||v||_2 for every computed result (%.9f)", worst);
    CHECK (lowest >= 0.99992, "static sweep is unitary up to the deliberate kappa margin (%.9f >= 0.99992)", lowest);

    // (b) {0, pi/2}: exactly the Thorp switch layers (cyclic-coordinate frame): a signed permutation
    {
        bool perm = true, matches = true;
        for (int trial = 0; trial < 2000; ++trial)
        {
            std::uint32_t coins[kStages];
            float psi[kRotations];
            for (int s = 0; s < kStages; ++s)
            {
                coins[s] = std::uint32_t (rng()) & 0xFFFFu;
                for (int p = 0; p < kPairsPerStage; ++p)
                    psi[s * kPairsPerStage + p] = ((coins[s] >> p) & 1u) ? float (kPi / 2) : 0.0f;
            }
            Butterfly b;
            b.jumpTo (psi);
            for (int card = 0; card < kLines; ++card)
            {
                float v[kLines] {};
                v[card] = 1.0f;
                b.apply (v);
                int where = -1, count = 0;
                for (int j = 0; j < kLines; ++j)
                    if (std::abs (v[j]) > 0.5f)
                    {
                        where = j;
                        ++count;
                        perm = perm && std::abs (std::abs (v[j]) - kRotationKappa * kRotationKappa * kRotationKappa * kRotationKappa * kRotationKappa) < 1e-6f;
                    }
                    else
                        perm = perm && std::abs (v[j]) < 1e-6f;
                perm = perm && count == 1;
                // reference: the card meets one switch per stage; a set coin flips coordinate s
                int x = card;
                for (int s = 0; s < kStages; ++s)
                {
                    const int lo = x & ~(1 << s);
                    const int p = ((lo >> (s + 1)) << s) | (lo & ((1 << s) - 1)); // pair index of lo in stage s
                    if ((coins[s] >> p) & 1u)
                        x ^= 1 << s;
                }
                matches = matches && x == where;
            }
        }
        CHECK (perm, "angles in {0, pi/2}: every column is +-kappa^5 e_j (a signed permutation)");
        CHECK (matches, "and the permutation is exactly the Thorp sweep in the cyclic-coordinate frame (2000 coin draws)");
    }

    // (c) one sweep: each card reaches all 32 positions over its 32 coin paths (one-card uniformity after d shuffles)
    {
        std::set<int> reached;
        for (int path = 0; path < 32; ++path)
        {
            int x = 5;
            for (int s = 0; s < kStages; ++s)
                if ((path >> s) & 1)
                    x ^= 1 << s;
            reached.insert (x);
        }
        CHECK (reached.size() == 32, "one sweep (d = 5 switches): the 32 coin paths of one card end on 32 distinct positions");
    }

    // (d) psi = pi/4: one line's energy is spread to exactly 1/32 on every line after 5 stages; 2^s lines after s stages
    {
        bool uniform = true, partial = true;
        for (int stages = 1; stages <= kStages; ++stages)
        {
            float psi[kRotations];
            for (int k = 0; k < kRotations; ++k)
                psi[k] = (k / kPairsPerStage) < stages ? float (kPi / 4) : 0.0f;
            Butterfly b;
            b.jumpTo (psi);
            for (int card = 0; card < kLines; ++card)
            {
                float v[kLines] {};
                v[card] = 1.0f;
                b.apply (v);
                int lit = 0;
                for (float x : v)
                    lit += x * x > 1e-9f ? 1 : 0;
                if (stages == kStages)
                    for (float x : v)
                        uniform = uniform && std::abs (x * x - 1.0f / 32.0f) < 1e-5f;
                partial = partial && lit == (1 << stages);
            }
        }
        CHECK (uniform, "psi = pi/4 on all 5 stages: |B_ij|^2 = 1/32 exactly (doubly stochastic uniform)");
        CHECK (partial, "with only s < 5 stages active a line reaches exactly 2^s lines: all d = log2 N stages are needed");
    }

    // (e) the output projections are orthonormal and zero-sum per side
    double nl = 0.0, nr = 0.0, dot = 0.0, sl = 0.0, sr = 0.0;
    for (int j = 0; j < kLines; ++j)
    {
        nl += double (kOutL[std::size_t (j)]) * kOutL[std::size_t (j)];
        nr += double (kOutR[std::size_t (j)]) * kOutR[std::size_t (j)];
        dot += double (kOutL[std::size_t (j)]) * kOutR[std::size_t (j)];
        sl += kOutL[std::size_t (j)];
        sr += kOutR[std::size_t (j)];
    }
    CHECK (std::abs (nl - 1.0) < 1e-12 && std::abs (nr - 1.0) < 1e-12 && dot == 0.0 && sl == 0.0 && sr == 0.0,
           "c_L, c_R orthonormal, zero sum");
}

//==============================================================================
// W2

void testW2()
{
    std::printf ("\n[W2] T^3 twist-and-jitter map and the engine's modulation\n");
    const TorusMap map;
    std::mt19937 rng (21);

    // (a) exact bijection of the 2^96 lattice
    bool inv = true;
    for (int i = 0; i < 1000000; ++i)
    {
        TorusPoint p { std::uint32_t (rng()), std::uint32_t (rng()), std::uint32_t (rng()) };
        const TorusPoint q = p;
        map.step (p);
        map.inverse (p);
        inv = inv && p.theta == q.theta && p.u == q.u && p.a == q.a;
    }
    CHECK (inv, "inverse(step(p)) == p for 10^6 random lattice points: every shear is an exact bijection (volume preserved exactly)");

    // (b) integer sine table
    double err = 0.0;
    for (int i = 0; i < 100000; ++i)
    {
        const std::uint32_t x = std::uint32_t (rng());
        err = std::max (err, std::abs (double (sineQ30 (x)) / 1073741824.0 - std::sin (2.0 * kPi * double (x) / 4294967296.0)));
    }
    CHECK (err < 3e-5, "sineQ30 within 3e-5 of sin (%.2e)", err);

    // (c) bit-exact reference trajectory (integer arithmetic only: identical on every compiler / CPU)
    {
        TorusPoint p = startPoint (0);
        std::uint64_t h = 1469598103934665603ull;
        for (int i = 0; i < 100000; ++i)
        {
            map.step (p);
            for (std::uint32_t w : { p.theta, p.u, p.a })
            {
                h ^= w;
                h *= 1099511628211ull;
            }
        }
        std::printf ("  trajectory hash (10^5 steps from startPoint(0)): %016llx\n", (unsigned long long) h);
        CHECK (h == 0x62b6abfd6c0dc41full, "reference trajectory hash matches the recorded constant (integer-only map)");
    }

    // (d) the tradeoff: zero exponent <=> line spectrum; flat spectrum <=> chaos
    auto measure = [] (double K, double& lam, double& flat, double& pom)
    {
        TorusMapReal real;
        real.K = K;
        lam = 0.0;
        for (int m = 0; m < 4; ++m)
        {
            const auto p = startPoint (m);
            lam += real.lyapunov (TorusPoint::toUnit (p.theta), TorusPoint::toUnit (p.u), TorusPoint::toUnit (p.a), 100000) / 4.0;
        }
        const TorusMap mp (K, TorusMap::kEps);
        std::vector<double> sum;
        for (int m = 0; m < kTrajectories; ++m)
        {
            auto p = startPoint (m);
            std::vector<double> x (32768);
            for (auto& v : x)
            {
                mp.step (p);
                v = observe (p, 2);
            }
            auto psd = welch (x, 512);
            if (sum.empty())
                sum.assign (psd.size(), 0.0);
            for (std::size_t k = 0; k < psd.size(); ++k)
                sum[k] += psd[k];
        }
        spectralShape (sum, 1, sum.size() - 1, flat, pom);
    };
    double lam0, flat0, pom0, lam1, flat1, pom1;
    measure (0.2, lam0, flat0, pom0);
    measure (TorusMap::kK, lam1, flat1, pom1);
    std::printf ("  K = 0.2: lambda %.4f / step, flatness %.4f, peak/median %.3g\n", lam0, flat0, pom0);
    std::printf ("  K = %.1f: lambda %.4f / step, flatness %.4f, peak/median %.3g (shipped)\n", TorusMap::kK, lam1, flat1, pom1);
    CHECK (lam0 < 0.01 && pom0 > 1e4, "near-integrable (K = 0.2): zero Lyapunov exponent AND a spiky line spectrum");
    CHECK (lam1 > 0.3 && lam1 < 0.8 && flat1 > 0.9 && pom1 < 4.0,
           "shipped K: flat spectrum (flatness %.3f, peak/median %.2f) requires a positive exponent (%.3f)", flat1, pom1, lam1);

    // (e) engine modulation psi(t): smooth, spike-free, non-repeating (Rate 2 Hz, Depth 100, Diffusion 50)
    {
        VelvetEngine e;
        setAll (e, { { params::rate, 2.0f }, { params::depth, 100.0f }, { params::diffusion, 50.0f }, { params::mix, 100.0f } });
        const double fs = 48000.0;
        e.prepare (fs);
        const int hop = 1024; // 46.875 Hz modulation sample rate
        const int seconds = 300;
        std::vector<double> psi;
        Vec L (std::size_t (hop), 0.0f), R (std::size_t (hop), 0.0f);
        double maxD2 = 0.0, maxD1 = 0.0;
        float prev = e.angle (37), prev2 = prev;
        long tick = 0;
        for (int b = 0; b < seconds * 48000 / hop; ++b)
        {
            for (int s = 0; s < hop; s += 32, ++tick)
            {
                e.process (L.data() + s, R.data() + s, 32);
                const float a = e.angle (37);
                if (tick >= 1)
                    maxD1 = std::max (maxD1, double (std::abs (a - prev)));
                if (tick >= 2)
                    maxD2 = std::max (maxD2, double (std::abs (a - 2.0f * prev + prev2)));
                prev2 = prev;
                prev = a;
            }
            psi.push_back (double (e.angle (37)));
        }
        std::printf ("  psi_37(t) at control rate: max |d psi| %.2e rad, max |d^2 psi| %.2e rad per 32 samples\n", maxD1, maxD2);
        // Cubic B-spline bounds: |psi'| <= amp * 2 * h, |psi''| <= amp * 4 * h^2 per control period, h = tickHz * 32 / fs.
        const double h = 2.0 / VelvetEngine::kBandwidthPerTick * 32.0 / 48000.0, amp = kPi / 4;
        std::printf ("  (cubic B-spline bounds: %.2e, %.2e)\n", amp * 2.0 * h, amp * 4.0 * h * h);
        CHECK (maxD1 <= amp * 2.0 * h * 1.01 && maxD2 <= amp * 4.0 * h * h * 1.05 + 1e-6,
               "C^2-smooth angle trajectory: first / second differences within the spline's analytic bounds (no steps, no kinks)");

        auto psd = welch (psi, 2048); // 0.0229 Hz bins
        const double binHz = 46.875 / 2048.0;
        double flat, pom;
        spectralShape (psd, 1, std::size_t (2.0 / binHz), flat, pom);
        std::vector<double> lfo (psi.size());
        for (std::size_t i = 0; i < lfo.size(); ++i)
            lfo[i] = std::sin (2.0 * kPi * 1.0 * double (i) / 46.875);
        double flatL, pomL;
        spectralShape (welch (lfo, 2048), 1, std::size_t (2.0 / binHz), flatL, pomL);
        std::printf ("  modulation band 0..Rate: T^3 flatness %.3f peak/median %.2f | sine LFO flatness %.2e peak/median %.3g\n", flat, pom,
                     flatL, pomL);
        CHECK (pom < 12.0 && pomL > 1e4, "no LFO line in the modulation spectrum (T^3 peak/median %.1f vs sine %.2g)", pom, pomL);

        // autocorrelation: nothing repeats over 5 .. 120 s
        double mean = 0.0;
        for (double x : psi)
            mean += x;
        mean /= double (psi.size());
        double var = 0.0;
        for (double x : psi)
            var += (x - mean) * (x - mean);
        double worstAc = 0.0;
        for (std::size_t lag = std::size_t (5 * 46.875); lag < std::size_t (120 * 46.875); lag += 7)
        {
            double ac = 0.0;
            for (std::size_t i = 0; i + lag < psi.size(); ++i)
                ac += (psi[i] - mean) * (psi[i + lag] - mean);
            worstAc = std::max (worstAc, std::abs (ac / var) * double (psi.size()) / double (psi.size() - lag));
        }
        std::printf ("  max |autocorrelation| over lags 5 .. 120 s: %.3f\n", worstAc);
        CHECK (worstAc < 0.15, "non-repeating: |autocorrelation| < 0.15 at every lag 5 .. 120 s (%.3f)", worstAc);
    }
}

//==============================================================================
// W3

void testW3()
{
    std::printf ("\n[W3] Zero pitch warble\n");
    const double fs = 48000.0;

    // (a) the theorem, checked on the live coefficients: H(w, t) e^{iwD} is real at every frequency and time
    {
        VelvetEngine e;
        setAll (e, { { params::rate, 3.0f }, { params::depth, 100.0f }, { params::diffusion, 60.0f }, { params::mix, 100.0f } });
        e.prepare (fs);
        Vec L = noise (4800, 0.1, 1), R = L;
        std::mt19937 rng (31);
        double worst = 0.0;
        for (int b = 0; b < 400; ++b)
        {
            e.process (L.data(), R.data(), 4800);
            for (int k = 0; k < 16; ++k)
            {
                const double hz = 20.0 * std::pow (1000.0, double (rng() % 10000) / 10000.0);
                const auto h = e.probeResponse (hz);
                worst = std::max (worst, std::abs (h.imag()) / std::max (1e-9, std::abs (h)));
            }
        }
        std::printf ("  6400 (frequency, time) probes 20 Hz .. 20 kHz: max |Im(H e^{iwD})| / |H| = %.2e\n", worst);
        CHECK (worst < 1e-9, "the shuffled path is e^{-iwD} x real: pure AM at every frequency, every instant");
    }

    // (b) strobe tuner, 100 % wet, Bass Lock Off, defaults otherwise; vs a classic chorus
    std::printf ("  strobe tuner (axis phase, 100 ms Hann, 5 ms hop, 30 s):\n");
    for (double f0 : { 110.0, 440.0, 1760.0, 7040.0 })
    {
        const auto v = tune (runSine (f0, fs, 30.0, { { params::mix, 100.0f }, { params::bassLockHz, 20.0f } }), f0, fs, 0.1, 1.0);
        const auto c = tune (classicChorus (f0, fs, 30.0, 0.5, 1.7, 0.0), f0, fs, 0.1, 1.0);
        std::printf ("    %5.0f Hz  VELVET p99 %.5f c rms %.5f c mean %+.6f c dev %.4f rad AM %4.1f dB | classic p99 %.3f c rms %.3f c\n", f0,
                     v.p99Cents, v.rmsCents, v.meanCents, v.maxPhase, v.levelRangeDb, c.p99Cents, c.rmsCents);
        CHECK (v.p99Cents < 0.02 && v.maxPhase < 0.05, "%.0f Hz, 100 %% wet: pitch-locked (p99 %.4f c, phase dev %.4f rad)", f0, v.p99Cents, v.maxPhase);
        CHECK (std::abs (v.meanCents) < 0.002, "%.0f Hz: long-term pitch exact (%+.5f c)", f0, v.meanCents);
        CHECK (c.p99Cents > 5.0, "%.0f Hz: the classic chorus reference warbles (%.2f c)", f0, c.p99Cents);
    }

    // (c) honest PM cases (bounded, not zero): Mix 50 with the undelayed dry; Cloud recirculation
    {
        const auto m = tune (runSine (440.0, fs, 30.0, {}), 440.0, fs, 0.1, 1.0); // defaults: Mix 50, Bass Lock 90
        const auto cm = tune (classicChorus (440.0, fs, 30.0, 0.5, 1.7, 0.70710678), 440.0, fs, 0.1, 1.0);
        const auto cl = tune (runSine (440.0, fs, 30.0, { { params::mix, 100.0f }, { params::bassLockHz, 20.0f }, { params::cloud, 60.0f } }), 440.0, fs, 0.1, 2.0);
        std::printf ("  440 Hz defaults (Mix 50): p99 %.3f c rms %.3f c, AM %.1f dB | classic 50/50: p99 %.3f c rms %.3f c, AM %.1f dB\n", m.p99Cents,
                     m.rmsCents, m.levelRangeDb, cm.p99Cents, cm.rmsCents, cm.levelRangeDb);
        std::printf ("  440 Hz 100 %% wet + Cloud 60: p99 %.3f c rms %.3f c mean %+.4f c\n", cl.p99Cents, cl.rmsCents, cl.meanCents);
        CHECK (m.p99Cents < 0.5 * cm.p99Cents && m.levelRangeDb < cm.levelRangeDb,
               "Mix 50: dry/wet interference PM well below a classic 50/50 chorus, with less AM");
        CHECK (cl.p99Cents < 5.0 && std::abs (cl.meanCents) < 0.05, "Cloud 60: bounded PM, no long-term drift");
    }
}

//==============================================================================
// W4

void testW4()
{
    std::printf ("\n[W4] Piano-like chord (C4 E4 G4, 8 inharmonic partials each), 100 %% wet\n");
    const double fs = 48000.0, secs = 20.0;
    const double notes[3] = { 261.63, 329.63, 392.00 };
    const double B = 0.0004; // string inharmonicity
    std::vector<double> partials;
    for (double f : notes)
        for (int h = 1; h <= 8; ++h)
            partials.push_back (f * h * std::sqrt (1.0 + B * h * h));
    const std::size_t n = std::size_t (secs * fs);
    Vec L (n, 0.0f);
    for (std::size_t k = 0; k < partials.size(); ++k)
    {
        const double a = 0.08 / (1.0 + 0.4 * double (k % 8));
        const double ph = 0.7 * double (k);
        for (std::size_t i = 0; i < n; ++i)
            L[i] += float (a * std::sin (2.0 * kPi * partials[k] * double (i) / fs + ph));
    }
    Vec R = L;
    VelvetEngine e;
    setAll (e, { { params::mix, 100.0f }, { params::bassLockHz, 20.0f } });
    e.prepare (fs);
    render (e, L, &R);

    int measured = 0;
    double worst = 0.0;
    for (double f : partials)
    {
        double gap = 1e9;
        for (double g : partials)
            if (g != f)
                gap = std::min (gap, std::abs (g - f));
        if (gap < 40.0)
            continue; // not resolvable with a 400 ms window
        // gate -10 dB: in a deep AM fade of the measured partial, the window's leakage from its louder neighbours
        // dominates the demodulated phase (a measurement artifact: W3 (a) proves each partial's path is exactly real).
        const auto t = tune (L, f, fs, 0.4, 1.0, 0.316);
        worst = std::max (worst, t.p99Cents);
        ++measured;
    }
    std::printf ("  %d resolvable partials: worst p99 %.4f c\n", measured, worst);
    CHECK (measured >= 10 && worst < 0.05, "every resolvable partial pitch-locked (%d partials, worst p99 %.4f c)", measured, worst);
}

//==============================================================================
// W5

void testW5()
{
    std::printf ("\n[W5] Constant-power shuffling, stereo\n");
    const double fs = 48000.0;
    {
        VelvetEngine e;
        setAll (e, { { params::mix, 100.0f }, { params::bassLockHz, 20.0f }, { params::depth, 100.0f }, { params::rate, 4.0f },
                     { params::toneHz, 20000.0f } });
        e.prepare (fs);
        Vec L = noise (std::size_t (20 * fs), 0.2, 3), R = noise (std::size_t (20 * fs), 0.2, 4);
        const Vec l0 = L, r0 = R;
        render (e, L, &R);
        double lo = 1e9, hi = 0.0;
        const std::size_t W = std::size_t (0.5 * fs);
        for (std::size_t s = std::size_t (fs); s + W <= L.size(); s += W)
        {
            const double pin = rms (l0, s, s + W) * rms (l0, s, s + W) + rms (r0, s, s + W) * rms (r0, s, s + W);
            const double pout = rms (L, s, s + W) * rms (L, s, s + W) + rms (R, s, s + W) * rms (R, s, s + W);
            lo = std::min (lo, db (std::sqrt (pout / pin)));
            hi = std::max (hi, db (std::sqrt (pout / pin)));
        }
        double c = 0.0, a = 0.0, b = 0.0;
        for (std::size_t i = std::size_t (fs); i < L.size(); ++i)
        {
            c += double (L[i]) * R[i];
            a += double (L[i]) * L[i];
            b += double (R[i]) * R[i];
        }
        std::printf ("  white noise, Depth 100, Rate 4, Tone Open: wet/in power over 0.5 s windows %.2f .. %+.2f dB; L/R correlation %.3f\n", lo, hi,
                     c / std::sqrt (a * b));
        CHECK (lo > -0.6 && hi < 0.6, "broadband wet power == input power at every instant (+-0.6 dB windows)");
        CHECK (std::abs (c / std::sqrt (a * b)) < 0.1, "decorrelated stereo");
    }
    {
        VelvetEngine e;
        setAll (e, { { params::mix, 100.0f }, { params::width, 0.0f }, { params::bassLockHz, 20.0f } });
        e.prepare (fs);
        Vec L = noise (48000, 0.2, 5), R = noise (48000, 0.2, 6);
        render (e, L, &R);
        CHECK (bitEqual (L, R), "Width 0: L == R bit-exact");
    }
    {
        VelvetEngine e;
        setAll (e, { { params::mix, 100.0f }, { params::bassLockHz, 20.0f } });
        e.prepare (fs);
        Vec L = noise (48000, 0.2, 7), R = L;
        render (e, L, &R);
        double c = 0.0, a = 0.0, b = 0.0;
        for (std::size_t i = 4800; i < L.size(); ++i)
        {
            c += double (L[i]) * R[i];
            a += double (L[i]) * L[i];
            b += double (R[i]) * R[i];
        }
        std::printf ("  mono-compatible source (L == R in): output L/R correlation %.3f (stereo from a mono source)\n", c / std::sqrt (a * b));
        CHECK (std::abs (c / std::sqrt (a * b)) < 0.3, "a mono source comes out wide");
    }
    // the AM tradeoff, reported
    for (auto [rate, depth] : { std::pair { 0.5f, 50.0f }, std::pair { 0.2f, 30.0f } })
    {
        const auto t = tune (runSine (440.0, fs, 30.0, { { params::mix, 100.0f }, { params::rate, rate }, { params::depth, depth } }), 440.0, fs, 0.1, 1.0);
        std::printf ("  AM depth on a steady 440 Hz sine, 100 %% wet, Rate %.1f Depth %.0f: level range (p1..p99) %.1f dB\n", double (rate),
                     double (depth), t.levelRangeDb);
    }
}

//==============================================================================
// W6

void testW6()
{
    std::printf ("\n[W6] Passivity under arbitrary automation\n");
    const double fs = 48000.0;
    // (a) storage function: zero input after a burst, everything but Size randomly automated every 64 samples
    {
        VelvetEngine e;
        setAll (e, { { params::cloud, 100.0f }, { params::toneHz, 20000.0f } });
        e.prepare (fs);
        Vec L = noise (24000, 0.5, 8), R = noise (24000, 0.5, 9);
        render (e, L, &R, 64);
        std::mt19937 rng (41);
        double S = e.storageEnergy();
        const double S0 = S;
        double worstRise = 0.0;
        Vec zl (64, 0.0f), zr (64, 0.0f);
        for (int b = 0; b < 1500; ++b)
        {
            for (int p : { int (params::rate), int (params::depth), int (params::diffusion), int (params::cloud), int (params::toneHz),
                           int (params::width), int (params::bassLockHz) })
            {
                const auto& s = params::spec (p);
                e.setParameter (p, s.minValue + float (rng() % 1001) * 0.001f * (s.maxValue - s.minValue));
            }
            std::fill (zl.begin(), zl.end(), 0.0f);
            std::fill (zr.begin(), zr.end(), 0.0f);
            e.process (zl.data(), zr.data(), 64);
            const double S1 = e.storageEnergy();
            worstRise = std::max (worstRise, (S1 - S) / S0);
            S = S1;
        }
        std::printf ("  storage S over 1500 automated 64-sample blocks, zero input: S0 %.3f -> %.3e, worst rise %.2e x S0\n", S0, S, worstRise);
        CHECK (worstRise <= 1e-7 && S < S0, "S(t) is non-increasing under any automation (Lyapunov certificate)");
    }
    // (b) RT60 at Cloud 100 vs prediction (Tone Open, Size 50)
    {
        VelvetEngine e;
        setAll (e, { { params::cloud, 100.0f }, { params::toneHz, 20000.0f }, { params::size, 50.0f }, { params::mix, 100.0f },
                     { params::bassLockHz, 20.0f } });
        e.prepare (fs);
        const std::size_t n = std::size_t (12 * fs);
        Vec L (n, 0.0f), R (n, 0.0f);
        L[0] = R[0] = 1.0f;
        render (e, L, &R);
        // Schroeder backward integration
        std::vector<double> sch (n + 1, 0.0);
        for (std::size_t i = n; i-- > 0;)
            sch[i] = sch[i + 1] + double (L[i]) * L[i] + double (R[i]) * R[i];
        auto at = [&] (double dB)
        {
            for (std::size_t i = 0; i < n; ++i)
                if (10.0 * std::log10 (sch[i] / sch[0]) <= dB)
                    return double (i) / fs;
            return double (n) / fs;
        };
        const double t30 = 2.0 * (at (-35.0) - at (-5.0));
        const double pred = e.predictedRt60();
        std::printf ("  Cloud 100, Size 50: measured RT60 (T30) %.2f s, predicted %.2f s\n", t30, pred);
        CHECK (std::abs (t30 / pred - 1.0) < 0.2, "RT60 within 20 %% of 3 mean(far) / -log10 g");
    }
    // (c) everything automated, Size jumps included: bounded, finite, butterflyGain <= 1
    {
        VelvetEngine e;
        e.setParameter (params::cloud, 100.0f);
        e.prepare (fs);
        std::mt19937 rng (43);
        double peakIn = 0.0, peakOut = 0.0;
        bool finite = true;
        float maxBf = 0.0f, minKappa = 1.0f;
        for (int b = 0; b < 3000; ++b)
        {
            for (int p = 0; p < params::count - 1; ++p)
            {
                if (p == params::mix || p == params::outputDb)
                    continue;
                const auto& s = params::spec (p);
                if (rng() % 3 == 0)
                    e.setParameter (p, s.minValue + float (rng() % 1001) * 0.001f * (s.maxValue - s.minValue));
            }
            e.setParameter (params::cloud, 100.0f);
            const int len = 1 + int (rng() % 512);
            Vec L = noise (std::size_t (len), b < 1500 ? 0.3 : 0.0, unsigned (b)), R = noise (std::size_t (len), b < 1500 ? 0.3 : 0.0, unsigned (b + 7));
            for (float x : L)
                peakIn = std::max (peakIn, double (std::abs (x)));
            e.process (L.data(), R.data(), len);
            minKappa = std::min (minKappa, e.feedbackKappa());
            for (std::size_t i = 0; i < L.size(); ++i)
            {
                finite = finite && std::isfinite (L[i]) && std::isfinite (R[i]);
                peakOut = std::max (peakOut, double (std::max (std::abs (L[i]), std::abs (R[i]))));
            }
            std::vector<VelvetTelemetryFrame> fr;
            drain (e, &fr);
            for (const auto& f : fr)
                maxBf = std::max (maxBf, f.butterflyGain);
        }
        std::printf ("  3000 automated blocks, Cloud 100, Size jumps: peak in %.2f, peak out %.2f, min Size-fade kappa %.3f, max butterflyGain %.7f\n",
                     peakIn, peakOut, double (minKappa), double (maxBf));
        CHECK (finite && peakOut < 4.0 * peakIn, "bounded and finite");
        CHECK (maxBf <= 1.0f && minKappa >= 0.93f, "telemetry passivity meter <= 1; fade kappa >= sqrt(7/8)");
    }
}

//==============================================================================
// W7

void testW7()
{
    std::printf ("\n[W7] Latency, dry path\n");
    const double fs = 48000.0;
    VelvetEngine e;
    CHECK (e.latencySamples() == 0, "latency 0");
    {
        setAll (e, { { params::mix, 0.0f } });
        e.prepare (fs);
        std::mt19937 rng (51);
        Vec L = noise (96000, 0.3, 10), R = noise (96000, 0.3, 11);
        L[500] = std::numeric_limits<float>::quiet_NaN();
        const Vec l0 = L, r0 = R;
        for (std::size_t pos = 0; pos < L.size(); pos += 480)
        {
            for (int p : { int (params::rate), int (params::depth), int (params::size), int (params::cloud), int (params::width) })
            {
                const auto& s = params::spec (p);
                e.setParameter (p, s.minValue + float (rng() % 1001) * 0.001f * (s.maxValue - s.minValue));
            }
            e.process (L.data() + pos, R.data() + pos, int (std::min<std::size_t> (480, L.size() - pos)));
        }
        bool same = std::isnan (L[500]);
        for (std::size_t i = 0; i < L.size(); ++i)
            if (i != 500)
                same = same && L[i] == l0[i] && R[i] == r0[i];
        CHECK (same, "Mix 0 %%: output is the input bit-exactly (NaN included) while everything else is automated");
    }
    {
        VelvetEngine m;
        setAll (m, { { params::mix, 50.0f }, { params::bassLockHz, 20.0f } });
        m.prepare (fs);
        Vec L (4800, 0.0f), R (4800, 0.0f);
        L[0] = R[0] = 1.0f;
        render (m, L, &R);
        const auto& g = m.geometry();
        int omax = 0;
        for (int o : g.offset)
            omax = std::max (omax, o);
        const int first = g.centre - omax;
        bool quiet = true;
        for (int i = 1; i < first; ++i)
            quiet = quiet && L[std::size_t (i)] == 0.0f;
        std::printf ("  impulse, Mix 50, Bass Lock Off: out[0] = %.6f, wet starts at %d samples (%.2f ms = D - max offset)\n", double (L[0]), first,
                     1000.0 * first / fs);
        CHECK (std::abs (L[0] - 0.70710678f) < 1e-5f && quiet && std::abs (L[std::size_t (first)]) > 1e-4f,
               "dry at n = 0 (equal-power 0.707), nothing until the earliest fixed tap");
    }
}

//==============================================================================
// W8

void testW8()
{
    std::printf ("\n[W8] Block-size invariance\n");
    const double fs = 48000.0;
    auto run = [&] (int mode, bool mono)
    {
        VelvetEngine e;
        setAll (e, { { params::cloud, 40.0f }, { params::depth, 80.0f }, { params::rate, 2.0f } });
        e.prepare (fs);
        Vec L = noise (60000, 0.3, 12), R = noise (60000, 0.3, 13);
        std::mt19937 rng (61);
        std::size_t pos = 0;
        int ev = 0;
        while (pos < L.size())
        {
            int len = mode == 0 ? 1 : mode == 1 ? 3 : mode == 2 ? 64 : mode == 3 ? 512 : 1 + int (rng() % 700);
            len = int (std::min<std::size_t> (std::size_t (len), L.size() - pos));
            // automation events at fixed sample positions (every 1000 samples), independent of the block size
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
// W9

void testW9()
{
    std::printf ("\n[W9] Bypass, output gain\n");
    const double fs = 48000.0;
    for (bool host : { false, true })
    {
        VelvetEngine e;
        setAll (e, { { params::cloud, 50.0f } });
        e.prepare (fs);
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
            exact = exact && L[i] == l0[i] && R[i] == r0[i];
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
            back = back || L[i] != l0[i];
        CHECK (exact && back, "%s bypass: input bit-exactly after 20 ms, and back", host ? "host" : "parameter");
        CHECK (step < 0.3f * 6.0f, "crossfade has no added step (max %.3f)", double (step));
    }
    {
        VelvetEngine e;
        setAll (e, { { params::mix, 0.0f }, { params::outputDb, -6.0f } });
        e.prepare (fs);
        Vec L = sine (9600, 1000.0, 0.5, fs), R = L;
        render (e, L, &R);
        const double g = rms (L, 4800) / (0.5 / std::sqrt (2.0));
        CHECK (std::abs (db (g) + 6.0) < 0.01, "Output -6 dB -> %.3f dB", db (g));
    }
}

//==============================================================================
// W10

void testW10()
{
    std::printf ("\n[W10] Non-explosion, clicks\n");
    const double fs = 48000.0;
    {
        VelvetEngine e;
        setAll (e, { { params::cloud, 100.0f }, { params::mix, 100.0f } });
        e.prepare (fs);
        Vec L = noise (96000, 100.0, 16), R = noise (96000, 100.0, 17);
        L[100] = std::numeric_limits<float>::quiet_NaN();
        R[200] = std::numeric_limits<float>::infinity();
        L[300] = -std::numeric_limits<float>::infinity();
        render (e, L, &R);
        bool ok = true;
        for (std::size_t i = 0; i < L.size(); ++i)
            if (i != 100 && i != 300)
                ok = ok && std::isfinite (L[i]) && std::isfinite (R[i]);
        CHECK (ok, "+40 dBFS noise with NaN / +-Inf at Cloud 100: finite (NaN / Inf never enter the lines)");
    }
    {
        VelvetEngine e;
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
        // Size swept 0 <-> 100 at 1 Hz on a 220 Hz sine, Mix 100: no read pointer moves, only crossfades between fixed
        // taps. A click is broadband: measure the output energy above 3 kHz relative to the total.
        auto splatter = [&] (bool sweep)
        {
            VelvetEngine e;
            setAll (e, { { params::mix, 100.0f }, { params::depth, 0.0f }, { params::bassLockHz, 20.0f } });
            e.prepare (fs);
            Vec L = sine (std::size_t (7 * fs), 220.0, 0.5, fs), R = L;
            for (std::size_t pos = 0; pos < L.size(); pos += 64)
            {
                if (sweep)
                    e.setParameter (params::size, float (50.0 + 50.0 * std::sin (2.0 * kPi * double (pos) / fs)));
                e.process (L.data() + pos, R.data() + pos, 64);
            }
            const std::size_t N = std::size_t (1) << 18;
            std::vector<cd> a (N);
            for (std::size_t i = 0; i < N; ++i)
                a[i] = double (L[std::size_t (fs) + i]) * sousa::test::blackmanHarris (i, N);
            sousa::test::fft (a);
            double hi = 0.0, all = 0.0;
            for (std::size_t k = 1; k < N / 2; ++k)
            {
                all += std::norm (a[k]);
                if (double (k) * fs / double (N) > 3000.0)
                    hi += std::norm (a[k]);
            }
            return 10.0 * std::log10 (hi / all + 1e-30);
        };
        const double a = splatter (false), b = splatter (true);
        std::printf ("  220 Hz sine, energy above 3 kHz: %.1f dB static vs %.1f dB with Size swept 0..100 at 1 Hz\n", a, b);
        CHECK (b < -80.0, "Size sweeps add no clicks (no broadband splatter: %.1f dB)", b);
    }
}

//==============================================================================
// W11

void testW11()
{
    std::printf ("\n[W11] Telemetry\n");
    const double fs = 48000.0;
    VelvetEngine e;
    MeteringSnapshot meters;
    e.setMeteringSnapshot (&meters);
    setAll (e, { { params::mix, 100.0f }, { params::depth, 60.0f }, { params::diffusion, 70.0f } });
    e.prepare (fs);
    Vec L = noise (96000, 0.3, 18), R = noise (96000, 0.3, 19);
    std::vector<VelvetTelemetryFrame> frames;
    for (std::size_t pos = 0; pos < L.size(); pos += 4800)
    {
        e.process (L.data() + pos, R.data() + pos, 4800);
        drain (e, &frames);
    }
    CHECK (frames.size() == 375, "375 frames in 2 s (%zu)", frames.size());
    bool seq = true, ranges = true;
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        const auto& f = frames[i];
        seq = seq && f.sequence == std::uint32_t (i + 1);
        double n = 0.0;
        for (float w : f.tapL)
            n += double (w) * w;
        ranges = ranges && f.butterflyGain <= 1.0f && f.spreadLines >= 1.0f && f.spreadLines <= 32.0f && std::abs (n - 1.0) < 1e-3
                 && f.phaseError < 1e-6f && f.pitchLock == kLockExact && f.latencySamples == 0.0f;
        for (float a : f.angles)
            ranges = ranges && std::abs (a * float (kPi / 2) - 0.7f * float (kPi / 4)) <= 0.6f * float (kPi / 4) + 1e-4f;
        for (float v : f.torusTheta)
            ranges = ranges && v >= 0.0f && v < 1.0f;
        for (float v : f.spectrum)
            ranges = ranges && v >= 0.0f && v <= 1.0f;
    }
    CHECK (seq && ranges, "sequence; unit-norm taps; butterflyGain <= 1; angles within Diffusion +- Depth; phaseError 0; pitchLock exact");
    const auto& f = frames.back();
    const auto& pts = e.torusPoints();
    CHECK (f.torusTheta[0] == float (TorusPoint::toUnit (pts[0].theta)) && f.trailTheta[kTrail - 1] == f.torusTheta[0]
               && f.trailU[kTrail - 1] == f.torusU[0],
           "torus points / trail (newest last) match the engine's trajectory");
    CHECK (std::abs (f.probeAmp[3] - float (e.probeResponse (440.0).real())) < 1e-5f, "probeAmp = real AM gain at 440 Hz");
    std::printf ("  steps %.0f, spread %.1f lines, stage swap [%.2f %.2f %.2f %.2f %.2f], centre %.2f ms, span %.2f..%.2f ms, corr %.3f\n",
                 double (f.mapSteps), double (f.spreadLines), double (f.stageSwap[0]), double (f.stageSwap[1]), double (f.stageSwap[2]),
                 double (f.stageSwap[3]), double (f.stageSwap[4]), double (f.centreMs), double (f.spanLoMs), double (f.spanHiMs),
                 double (f.wetCorrelation));

    // lock flags
    {
        VelvetEngine m;
        m.prepare (fs);
        Vec a = noise (4096, 0.1, 20), b = a;
        m.process (a.data(), b.data(), 4096);
        std::vector<VelvetTelemetryFrame> fr;
        drain (m, &fr);
        m.setParameter (params::cloud, 30.0f);
        m.process (a.data(), b.data(), 4096);
        std::vector<VelvetTelemetryFrame> fc;
        drain (m, &fc);
        CHECK (fr.back().pitchLock == kLockWet && fc.back().pitchLock == kLockNone && fc.back().rt60 > 0.0f && fc.back().loopGain > 0.0f,
               "pitchLock: wet-exact at Mix 50, none with Cloud; rt60 / loopGain published");
    }

    // consumer
    VelvetTelemetryConsumer c;
    Vec a = noise (4096, 0.3, 21), b = noise (4096, 0.3, 22);
    a[100] = 0.99f;
    e.process (a.data(), b.data(), 4096);
    const int popped = c.tick (e.telemetry(), &meters, 1.0);
    const auto& v = c.getView();
    CHECK (popped == 16 && v.live && v.hasFrame, "consumer drains 16 frames, live");
    CHECK (v.frame.inputPeak >= 0.99f && v.inputPeakL >= 0.99f && v.activeVoiceOrModeCount == 32, "peaks max-accumulate; 32 lines");
    CHECK (v.ampHistory.back() == v.frame.probeAmp[3] && v.wetHistory.back() > 0.0f, "amp / wet history newest last");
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
    VelvetTelemetryFrame tmp;
    CHECK (! e.telemetry().tryPop (tmp) && ! c.getView().hasFrame, "discardPending empties the ring");
}

//==============================================================================
// W12

void testW12()
{
    std::printf ("\n[W12] Parameter contract\n");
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
    CHECK (params::parseValue (params::rate, "0.8", v) && std::abs (v - 0.8f) < 1e-6f && params::parseValue (params::rate, "20", v) && v == 8.0f,
           "Rate parses / clamps");
    CHECK (params::parseValue (params::toneHz, "4.5 kHz", v) && v == 4500.0f && params::parseValue (params::toneHz, "open", v) && v == 20000.0f,
           "Tone parses kHz / open");
    CHECK (params::parseValue (params::bassLockHz, "off", v) && v == 20.0f && params::parseValue (params::bassLockHz, "150 Hz", v) && v == 150.0f,
           "Bass Lock parses off / Hz");
    CHECK (params::parseValue (params::outputDb, "-6 dB", v) && v == -6.0f && ! params::parseValue (params::mix, "abc", v), "Output parses; junk rejected");
    CHECK (params::legalise (params::depth, std::numeric_limits<float>::quiet_NaN()) == params::spec (params::depth).defaultValue, "NaN -> default");
    CHECK (params::formatValue (params::rate, 0.5f) == "0.50 Hz" && params::formatValue (params::toneHz, 20000.0f) == "Open"
               && params::formatValue (params::toneHz, 12000.0f) == "12.0 kHz" && params::formatValue (params::bassLockHz, 20.0f) == "Off"
               && params::formatValue (params::bassLockHz, 90.0f) == "90 Hz" && params::formatValue (params::bypass, 1.0f) == "On",
           "display text");
    for (int i : { params::rate, params::toneHz, params::bassLockHz })
    {
        const auto& s = params::spec (i);
        const double k = params::skewFactor (s);
        const double mid = s.minValue + (s.maxValue - s.minValue) * std::pow (0.5, 1.0 / k);
        CHECK (std::abs (mid - s.skewCentre) < 1e-3 * s.skewCentre, "%s skew puts %.2f at mid travel (skew %.4f)", s.name, double (s.skewCentre), k);
    }
}

//==============================================================================
// W13

void testW13()
{
    std::printf ("\n[W13] Real time\n");
    {
        VelvetEngine e;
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
        VelvetEngine e;
        Vec L = noise (256, 0.2, 4), R = noise (256, 0.2, 5);
        const Vec l0 = L, r0 = R;
        e.process (L.data(), R.data(), 256);
        CHECK (bitEqual (L, l0) && bitEqual (R, r0), "unprepared engine passes audio through untouched");
    }
    {
        bool finite = true;
        for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            VelvetEngine e;
            setAll (e, { { params::cloud, 100.0f }, { params::size, 100.0f }, { params::depth, 100.0f }, { params::rate, 8.0f } });
            e.prepare (fs);
            Vec L = noise (std::size_t (fs), 100.0, 6), R = noise (std::size_t (fs), 100.0, 7);
            render (e, L, &R);
            finite = finite && allFinite (L) && allFinite (R);
        }
        CHECK (finite, "44.1-192 kHz at +40 dBFS, Cloud / Size / Depth 100, Rate 8: finite");
    }
    {
        VelvetEngine e;
        bool ok = true;
        for (double fs : { 44100.0, 96000.0, 192000.0, 48000.0 })
        {
            e.prepare (fs);
            Vec L = noise (4096, 0.2, 8), R = noise (4096, 0.2, 9);
            render (e, L, &R);
            ok = ok && allFinite (L) && e.latencySamples() == 0;
        }
        CHECK (ok, "re-prepare 44.1 -> 96 -> 192 -> 48 kHz");
    }
}

//==============================================================================
// W14

void testW14()
{
    std::printf ("\n[W14] CPU (best of 3 x 5 s, stereo, 512-sample blocks, input generation included)\n");
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (float cloud : { 0.0f, 60.0f })
        {
            VelvetEngine e;
            setAll (e, { { params::cloud, cloud }, { params::mix, 50.0f } });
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
            std::printf ("  %5.1f kHz, Cloud %2.0f (%d rotations / sample): %.2f %%\n", rate / 1000, double (cloud), cloud > 0.0f ? 160 : 80, pct);
            CHECK (pct < 3.0, "under 3 %% of one core at %.1f kHz (%.2f %%)", rate / 1000, pct);
        }
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter run { argc, argv };
    if (run ("W1")) testW1();
    if (run ("W2")) testW2();
    if (run ("W3")) testW3();
    if (run ("W4")) testW4();
    if (run ("W5")) testW5();
    if (run ("W6")) testW6();
    if (run ("W7")) testW7();
    if (run ("W8")) testW8();
    if (run ("W9")) testW9();
    if (run ("W10")) testW10();
    if (run ("W11")) testW11();
    if (run ("W12")) testW12();
    if (run ("W13")) testW13();
    if (run ("W14")) testW14();
    return sousa::test::summarise();
}

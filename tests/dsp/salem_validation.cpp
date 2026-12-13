// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-017 SALEM FRACTALIZER harness (framework-free: landmarks, SalemEngine, SalemTelemetryConsumer, parameter
// contract). Sections:
//   F1  Quartic Salem catalogue: exhaustive scan -> exactly two in (1, 2); landmark polynomials; trace identity;
//       exact beta-expansions of 1 (both detents are Parry numbers); the reciprocal-quartic reading
//   F2  The findings-doc claims, tested as stated: |nu^| at audio fold depths is smooth across the detents; the
//       paper's mechanism exists only at xi = A_k beta^n >~ 1e9; the literal engine shows no signature at the detents
//   F3  What the shipped engine does: the folded Galois choir locks (combination-tone lines collapse) at 3:2, golden,
//       sqrt 3 -- and does NOT lock at the two quartic Salem detents (rank 5 -> 4 only)
//   F4  Detent magnet: identity / continuity / monotonicity / exact capture; engine glide onto the landmark
//   F5  Clean silence: digital silence -> exactly 0; release -> exactly 0; no fixed noise floor (bit-exact homogeneity)
//   F6  Alias control: 4x halfband + residual ADAA vs a naive 1x fold
//   F7  Latency (38 / 31 / 0 samples, <= 2 ms), transparent path, Mix 0 bit-exact latency-aligned dry
//   F8  DC removal, stereo (Spread 0 -> L == R bit-exact; Spread 100 decorrelates), mono == stereo-left
//   F9  Non-explosion: +40 dBFS, NaN / Inf, 10,000 randomly automated blocks, fast beta sweeps (no clicks)
//   F10 Block-size invariance (bit-identical for 1 / 3 / 64 / 512 / random blocks, stereo + mono, with automation)
//   F11 Bypass (parameter + host), Output gain
//   F12 Telemetry: cadence, constellation, landmark fields, bits / histogram / spectrum / fold curve; consumer
//   F13 Parameter contract: HostIDs, IDs, text round trips, notes, skew centres
//   F14 Real time: 0 allocations in process() under automation, unprepared pass-through, 44.1-192 kHz, re-prepare
//   F15 CPU benchmark (opt-in, label `benchmark`)
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/salem_validation.cpp -o salem_validation && ./salem_validation

#include "plugins/salem_fractalizer/dsp/salem_engine.h"
#include "plugins/salem_fractalizer/source/salem_telemetry_consumer.h"
#include "tests/dsp/dsp_test_util.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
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
using namespace sousa::salem;
using sousa::test::db;
using Vec = std::vector<float>;
using cd = std::complex<double>;

namespace
{
constexpr double kPi = std::numbers::pi;

//==============================================================================
// helpers

void setAll (SalemEngine& e, std::initializer_list<std::pair<int, float>> values)
{
    for (const auto& [i, v] : values)
        e.setParameter (i, v);
}

Vec noise (std::size_t n, double amp, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<double> g (0.0, 1.0);
    Vec v (n);
    double lp = 0.0;
    for (auto& x : v)
    {
        lp += 0.3 * (g (rng) - lp); // gently lowpassed: music-like spectral tilt
        x = float (amp * lp * 1.4);
    }
    return v;
}

Vec sine (std::size_t n, double hz, double amp, double fs)
{
    Vec v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = float (amp * std::sin (2.0 * kPi * hz * double (i) / fs));
    return v;
}

/// Processes in clamped blocks of `block` samples (the final partial block is clamped, never overrun).
void render (SalemEngine& e, Vec& L, Vec* R, int block = 512)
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

float peakAbs (const Vec& v, std::size_t from = 0, std::size_t to = std::size_t (-1))
{
    float m = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        m = std::max (m, std::fabs (v[i]));
    return m;
}

void drain (SalemEngine& e, std::vector<SalemTelemetryFrame>* keep = nullptr)
{
    SalemTelemetryFrame f;
    while (e.telemetry().tryPop (f))
        if (keep != nullptr)
            keep->push_back (f);
}

/// Spectral lines in [lo, hi] Hz within `rangeDb` of the strongest (Blackman-Harris, last 2^17 samples).
int lineCount (const Vec& x, double fs, double lo, double hi, double rangeDb = 30.0)
{
    const std::size_t N = std::size_t (1) << 17;
    std::vector<cd> b (N);
    const std::size_t off = x.size() - N;
    for (std::size_t i = 0; i < N; ++i)
        b[i] = double (x[off + i]) * sousa::test::blackmanHarris (i, N);
    sousa::test::fft (b);
    const std::size_t k0 = std::size_t (lo * double (N) / fs), k1 = std::size_t (hi * double (N) / fs);
    double mx = 0.0;
    for (std::size_t k = k0; k <= k1; ++k)
        mx = std::max (mx, std::norm (b[k]));
    const double thr = mx * std::pow (10.0, -rangeDb / 10.0);
    int lines = 0;
    for (std::size_t k = k0; k <= k1; ++k)
    {
        const double p = std::norm (b[k]);
        if (p > thr && p > std::norm (b[k - 1]) && p >= std::norm (b[k + 1]))
            ++lines;
    }
    return lines;
}

// ---- exact arithmetic in Z[beta] for a reciprocal quartic --------------------------------------------------
struct Zb
{
    std::array<long long, 4> c {}; // c0 + c1 b + c2 b^2 + c3 b^3
    bool operator< (const Zb& o) const { return c < o.c; }
};

Zb timesBeta (const Zb& x, int a, int b)
{
    // beta^4 = a beta^3 - b beta^2 + a beta - 1
    Zb r;
    const long long t = x.c[3];
    r.c[3] = x.c[2] + t * a;
    r.c[2] = x.c[1] - t * b;
    r.c[1] = x.c[0] + t * a;
    r.c[0] = -t;
    return r;
}

long double evalZb (const Zb& x, long double beta)
{
    return (long double) x.c[0] + beta * ((long double) x.c[1] + beta * ((long double) x.c[2] + beta * (long double) x.c[3]));
}

/// Greedy beta-expansion of 1, exact orbit of T(x) = beta x mod 1 in Z[beta]. Returns (pre-period, period), period 0
/// = finite, -1 = not periodic within maxSteps.
std::pair<int, int> expansionOfOne (int a, int b, long double beta, std::string& digits, int maxSteps = 500)
{
    std::map<Zb, int> seen;
    Zb x;
    x.c[0] = 1;
    for (int n = 0; n < maxSteps; ++n)
    {
        Zb bx = timesBeta (x, a, b);
        const int d = int (std::floor (evalZb (bx, beta)));
        digits += char ('0' + d);
        bx.c[0] -= d;
        x = bx;
        if (std::abs (evalZb (x, beta)) < 1e-15L)
            return { n + 1, 0 };
        if (auto it = seen.find (x); it != seen.end())
            return { it->second + 1, n - it->second };
        seen[x] = n;
    }
    return { -1, -1 };
}

double nuHat (double xi, double beta)
{
    double p = 1.0, s = 1.0;
    for (int j = 0; j < 2000 && xi * s > 1e-12; ++j)
    {
        p *= std::cos (kPi * xi * s);
        s /= beta;
    }
    return std::abs (p);
}

//==============================================================================
// F1

void testF1()
{
    std::printf ("\n[F1] Quartic Salem numbers in (1, 2), landmarks, traces, beta-expansions\n");

    struct Found
    {
        int a, b;
        double beta, cosTheta;
    };
    std::vector<Found> found;
    for (int a = -10; a <= 10; ++a)
        for (int b = -30; b <= 30; ++b)
        {
            const double D = double (a) * a - 4.0 * (b - 2.0);
            if (D <= 0.0)
                continue;
            const int s = int (std::lround (std::sqrt (D)));
            if (s * s == int (D))
                continue; // y-quadratic reducible: roots of unity / quadratic units, not degree 4
            const double y1 = 0.5 * (a + std::sqrt (D)), y2 = 0.5 * (a - std::sqrt (D));
            if (! (y1 > 2.0 && y2 > -2.0 && y2 < 2.0))
                continue;
            const double beta = 0.5 * (y1 + std::sqrt (y1 * y1 - 4.0));
            if (beta < 2.0)
                found.push_back ({ a, b, beta, 0.5 * y2 });
        }
    for (const auto& f : found)
        std::printf ("  a=%d b=%d beta=%.10f cos(theta)=%.10f theta/pi=%.8f\n", f.a, f.b, f.beta, f.cosTheta, std::acos (f.cosTheta) / kPi);
    CHECK (found.size() == 2, "exactly two quartic Salem numbers in (1, 2) (a in [-10, 10], b in [-30, 30]; found %zu)", found.size());
    CHECK (found.size() == 2 && found[0].a == 1 && found[0].b == -1 && found[1].a == 2 && found[1].b == 1,
           "they are x^4 - x^3 - x^2 - x + 1 and x^4 - 2x^3 + x^2 - 2x + 1 (Family 153 Corollary)");
    CHECK (std::abs (kSalem1 - 1.7220838057390) < 1e-12 && std::abs (kSalem2 - 1.8832035059135) < 1e-12, "landmark constants match (%.13f, %.13f)",
           kSalem1, kSalem2);

    // Findings-doc cos formula (1 - beta - 1/beta) / 2 vs the general (a - beta - 1/beta) / 2.
    const double docCos2 = 0.5 * (1.0 - kSalem2 - 1.0 / kSalem2);
    CHECK (std::abs (docCos2 - found[1].cosTheta) > 0.4, "findings-doc cos(theta) formula is the a = 1 case only (beta2: %.4f vs %.4f)", docCos2,
           found[1].cosTheta);

    // Trace identity tr(beta^n) = beta^n + beta^-n + 2 cos(n theta) in Z (n <= 30), both detents.
    for (const auto& f : found)
    {
        const double th = std::acos (f.cosTheta);
        double worst = 0.0;
        for (int n = 1; n <= 30; ++n)
        {
            const double T = std::pow (f.beta, n) + std::pow (f.beta, -n) + 2.0 * std::cos (n * th);
            worst = std::max (worst, std::abs (T - std::round (T)) / std::max (1.0, std::abs (T)));
        }
        CHECK (worst < 1e-13, "trace identity: tr(beta^n) integer for n <= 30 (a=%d, worst relative error %.1e)", f.a, worst);
    }

    // Every landmark satisfies its minimal polynomial; strictly increasing; classes as documented.
    bool polys = true, sorted = true;
    for (int i = 0; i < kNumLandmarks; ++i)
    {
        const auto& L = kLandmarks[std::size_t (i)];
        double p = 0.0, scale = 0.0;
        for (int k = 0; k <= L.degree; ++k)
        {
            p = p * L.beta + L.coeffs[std::size_t (k)];
            scale = scale * L.beta + std::abs (L.coeffs[std::size_t (k)]);
        }
        polys = polys && std::abs (p) < 1e-14 * scale;
        sorted = sorted && (i == 0 || L.beta > kLandmarks[std::size_t (i - 1)].beta) && L.beta > 1.05 - 1e-9 && L.beta <= 2.0;
    }
    CHECK (polys, "every landmark is a root of its listed minimal polynomial (|P| < 1e-14 x scale)");
    CHECK (sorted, "landmarks strictly increasing inside the Beta range [1.05, 2]");
    int s4 = 0;
    for (const auto& L : kLandmarks)
        s4 += L.kind == LandmarkClass::salem4 ? 1 : 0;
    CHECK (s4 == 2 && kLandmarks[10].kind == LandmarkClass::salem4 && kLandmarks[13].kind == LandmarkClass::salem4, "two Salem-4 landmarks");

    // Exact beta-expansions of 1: eventually periodic (Parry numbers, Boyd 1989 for all quartic Salem numbers).
    for (const auto& f : found)
    {
        std::string digits;
        const auto [pre, per] = expansionOfOne (f.a, f.b, (long double) f.beta, digits);
        std::printf ("  beta=%.7f: d(1) = %s... pre-period %d, period %d\n", f.beta, digits.substr (0, 16).c_str(), pre, per);
        CHECK (per > 0, "beta-expansion of 1 is eventually periodic (a=%d)", f.a);
    }

    // Reciprocal-quartic reading: integer (a, b) exactly at the detents, not elsewhere.
    const auto q1 = reciprocalQuartic (kSalem1), q2 = reciprocalQuartic (kSalem2);
    CHECK (q1.residual < 1e-9 && q2.residual < 1e-9 && std::abs (q1.b + 1) < 1e-9 && std::abs (q2.b - 1) < 1e-9,
           "reciprocal quartic is integral at beta1 (b=%.9f) and beta2 (b=%.9f)", q1.b, q2.b);
    double minRes = 1.0;
    for (double be = 1.05; be <= 2.0; be += 0.0007)
        if (std::abs (be - kSalem1) > 2e-3 && std::abs (be - kSalem2) > 2e-3)
        {
            const auto q = reciprocalQuartic (be);
            // a is integral below beta1 / above beta2, so the residual is b's distance to Z; b(beta) = 2 + y1 (a - y1)
            // crosses integers only at Salem roots or at reducible (non-Salem) points.
            const double r = q.residual;
            if (r < 1e-3)
            {
                const double yb = be + 1.0 / be;
                const double D = q.a * q.a - 4.0 * (std::round (q.b) - 2.0);
                const bool square = std::abs (std::sqrt (std::max (0.0, D)) - std::round (std::sqrt (std::max (0.0, D)))) < 1e-6;
                if (! square)
                    minRes = std::min (minRes, r + 0.0 * yb);
            }
        }
    CHECK (minRes > 1e-6, "away from the detents the quartic is never an integral irreducible (Salem) polynomial");
    const auto qc = reciprocalQuartic (1.5);
    CHECK (std::abs (qc.cosTheta) <= 1.0 && std::abs (std::cos (qc.theta) - qc.cosTheta) < 1e-12, "unit-circle pair well defined (beta 1.5: cos %.4f)",
           qc.cosTheta);
}

//==============================================================================
// F2

struct LiteralFeat
{
    double flatness;
};

/// The findings-doc engine verbatim: 1-bit error-feedback sign encoder at 192 kHz, beta^-1 accumulator and the
/// unit-circle resonator, folded through sin(pi A (y + 2 g Re w)). Spectral flatness of 20 Hz-20 kHz.
LiteralFeat literalEngine (double beta, int a)
{
    const double fs = 192000.0;
    const int N = 1 << 16;
    const double lambda = 1.0 / beta;
    const double th = std::acos (std::clamp (0.5 * (a - beta - 1.0 / beta), -1.0, 1.0));
    const cd rot = std::polar (0.999, th);
    std::mt19937 rng (7);
    std::normal_distribution<double> nd (0.0, 0.3);
    double e = 0.0, yr = 0.0, lp = 0.0;
    cd w = 0.0;
    std::vector<cd> buf (static_cast<std::size_t> (N));
    for (int n = 0; n < N + 4096; ++n)
    {
        lp += 0.05 * (nd (rng) - lp);
        const double x = 3.0 * lp;
        const double v = x - e;
        const double eps = v >= 0 ? 1.0 : -1.0;
        e = eps - v;
        yr = lambda * yr + eps;
        w = rot * w + eps;
        const double out = std::sin (kPi * (yr + 2.0 * 0.5 * w.real()));
        if (n >= 4096)
            buf[std::size_t (n - 4096)] = out * sousa::test::blackmanHarris (std::size_t (n - 4096), std::size_t (N));
    }
    sousa::test::fft (buf);
    const int k0 = int (20.0 * N / fs), k1 = int (20000.0 * N / fs);
    double sumLog = 0, sum = 0;
    for (int k = k0; k <= k1; ++k)
    {
        const double p = std::norm (buf[std::size_t (k)]) + 1e-30;
        sumLog += std::log (p);
        sum += p;
    }
    const int M = k1 - k0 + 1;
    return { std::exp (sumLog / M) / (sum / M) };
}

void testF2()
{
    std::printf ("\n[F2] Findings-doc claims, tested as stated\n");

    // (a) audio-scale fold depths: |nu^(xi)| is a smooth function of beta through the detents
    for (double centre : { kSalem1, kSalem2 })
    {
        double worstAt = 0.0, worstGeneric = 0.0;
        for (double xi = 0.5; xi <= 16.0; xi += 0.01)
        {
            const double h = 1e-5;
            auto d2 = [&] (double b) { return std::abs (nuHat (xi, b) - 0.5 * (nuHat (xi, b - h) + nuHat (xi, b + h))); };
            worstAt = std::max (worstAt, d2 (centre));
            worstGeneric = std::max (worstGeneric, d2 (centre - 0.0123));
        }
        std::printf ("  beta %.7f: max second difference over xi <= 16 at the detent %.2e, at a generic beta %.2e\n", centre, worstAt, worstGeneric);
        CHECK (worstAt < 1e-7 && worstAt < 20.0 * worstGeneric + 1e-9, "|nu^| is smooth through the detent at fold depths xi <= 16");
    }

    // (b) the paper's mechanism: xi = A_k beta^n with A_k = beta^k - beta^-k, ||k theta / pi|| small (k = 11 for beta1)
    {
        const double b = kSalem1;
        const int k = 11;
        auto at = [&] (double be, int n) { return nuHat ((std::pow (be, k) - std::pow (be, -k)) * std::pow (be, n), be); };
        const double xi30 = (std::pow (b, k) - std::pow (b, -k)) * std::pow (b, 30);
        const double s = at (b, 30), lo = at (b - 1e-3, 30), hi = at (b + 1e-3, 30), gen = at (1.70, 30);
        std::printf ("  beta1, k=11, n=30 (xi = %.3g): |nu^| Salem %.2e, beta -+ 1e-3: %.2e / %.2e, 1.70: %.2e; at n=0 (xi=%.0f): %.2e\n", xi30, s, lo,
                     hi, gen, std::pow (b, k) - std::pow (b, -k), at (b, 0));
        CHECK (s > 100.0 * std::max ({ lo, hi, gen }), "the arithmetic non-decay is real at xi ~ %.1e (>= 100x the neighbours)", xi30);
        CHECK (at (b, 0) < 0.01, "but even at the paper's smallest multiplier (xi = 395) |nu^| < 1 %% (%.1e): far beyond audible fold depths",
               at (b, 0));
    }

    // (c) the literal engine: no spectral signature at the detents
    for (double centre : { kSalem1, kSalem2 })
    {
        const int a = centre < 1.8 ? 1 : 2;
        const double at = literalEngine (centre, a).flatness;
        std::vector<double> nb;
        for (double o : { -0.006, -0.004, -0.002, 0.002, 0.004, 0.006 })
            nb.push_back (literalEngine (centre + o, a).flatness);
        double m = 0, s2 = 0;
        for (double v : nb)
            m += v / double (nb.size());
        for (double v : nb)
            s2 += (v - m) * (v - m) / double (nb.size() - 1);
        const double sd = std::sqrt (s2);
        std::printf ("  literal engine at %.7f: flatness %.4f, neighbours %.4f +- %.4f\n", centre, at, m, sd);
        CHECK (std::abs (at - m) < 3.0 * sd + 0.01, "literal findings-doc engine: no flatness signature at the detent (|z| < 3)");
    }
}

//==============================================================================
// F3

int choirLines (double beta)
{
    const double fs = 48000.0;
    SalemEngine e;
    setAll (e, { { params::beta, float (beta) }, { params::detent, 0.0f }, { params::crystal, 100.0f }, { params::fold, 60.0f },
                 { params::crush, 70.0f }, { params::ringMs, 2000.0f }, { params::rootHz, 220.0f }, { params::mix, 100.0f } });
    e.prepare (fs);
    Vec L = sine (std::size_t (5.0 * fs), 220.0, 0.5, fs), R = L;
    render (e, L, &R);
    return lineCount (L, fs, 40.0, 4000.0, 30.0);
}

void testF3()
{
    std::printf ("\n[F3] Shipped engine: crystallisation of the folded Galois choir (sine on the Root, lines within 30 dB, 40 Hz-4 kHz)\n");
    struct Case
    {
        int landmark;
        bool locks;
    };
    for (const Case c : { Case { 7, true }, Case { 8, true }, Case { 11, true }, Case { 10, false }, Case { 13, false } })
    {
        const auto& L = kLandmarks[std::size_t (c.landmark)];
        const int on = choirLines (L.beta);
        const int lo = choirLines (L.beta - 0.003), hi = choirLines (L.beta + 0.003);
        const double ratio = double (on) / double (std::min (lo, hi));
        std::printf ("  %-10s %.7f: %4d lines on the landmark, %4d / %4d at -+0.003  (ratio %.2f)\n", L.name, L.beta, on, lo, hi, ratio);
        if (c.locks)
            CHECK (ratio < 0.75, "%s locks: the combination-tone lattice collapses (ratio %.2f < 0.75)", L.name, ratio);
        else
            CHECK (ratio > 0.85, "%s (degree-4 Salem): no measurable lock (ratio %.2f > 0.85) -- reported, not hidden", L.name, ratio);
    }
}

//==============================================================================
// F4

void testF4()
{
    std::printf ("\n[F4] Detent magnet\n");
    std::mt19937 rng (5);
    std::uniform_real_distribution<double> u (1.05, 2.0);
    bool identity = true;
    for (int i = 0; i < 20000; ++i)
    {
        const double b = u (rng);
        identity = identity && applyDetent (b, 0.0) == b;
    }
    CHECK (identity, "strength 0 is the identity");

    for (double s : { 0.25, 0.5, 1.0 })
    {
        bool mono = true, outside = true;
        double maxJump = 0.0, prev = applyDetent (1.05, s);
        for (double b = 1.05 + 1e-6; b <= 2.0; b += 1e-6)
        {
            const double m = applyDetent (b, s);
            mono = mono && m >= prev - 1e-15;
            maxJump = std::max (maxJump, m - prev);
            prev = m;
            const int i = nearestLandmark (b);
            if (std::abs (b - kLandmarks[std::size_t (i)].beta) >= captureRadius (i))
                outside = outside && m == b;
        }
        CHECK (mono && outside, "strength %.2f: monotone, identity outside every capture window", s);
        CHECK (maxJump < 1e-6 / (1.0 - kDeadZoneShare * s) + 1e-12, "strength %.2f: continuous (max step %.2e for 1e-6 input steps)", s, maxJump);
    }
    bool exact = true;
    for (int i = 0; i < kNumLandmarks; ++i)
    {
        const double l = kLandmarks[std::size_t (i)].beta, r = captureRadius (i);
        for (double f : { -0.59, -0.3, 0.0, 0.3, 0.59 })
            exact = exact && applyDetent (l + f * r, 1.0) == l;
    }
    CHECK (exact, "strength 1: the inner 60 %% of every capture window lands exactly on the landmark");

    // Engine: a knob 0.002 off Salem I glides onto it exactly with Detent 100 %
    SalemEngine e;
    setAll (e, { { params::beta, float (kSalem1 + 0.002) }, { params::detent, 100.0f } });
    e.prepare (48000.0);
    Vec L = noise (48000, 0.2, 1), R = noise (48000, 0.2, 2);
    render (e, L, &R);
    std::vector<SalemTelemetryFrame> fr;
    drain (e, &fr);
    CHECK (std::abs (e.currentBeta() - kSalem1) < 1e-9 && ! fr.empty() && fr.back().captured == 1.0f && fr.back().landmarkIndex == 10.0f,
           "engine: knob beta1 + 0.002, Detent 100 %% -> plays beta1 (|err| %.1e), captured", std::abs (e.currentBeta() - kSalem1));
    e.setParameter (params::detent, 0.0f);
    L = noise (48000, 0.2, 3);
    R = noise (48000, 0.2, 4);
    render (e, L, &R);
    CHECK (std::abs (e.currentBeta() - (kSalem1 + 0.002)) < 1e-6, "Detent 0 %%: the knob value itself (%.7f)", e.currentBeta());
}

//==============================================================================
// F5

void testF5()
{
    std::printf ("\n[F5] Clean silence\n");
    const double fs = 48000.0;
    bool zero = true;
    for (float beta : { 1.05f, 1.5f, float (kSalem1), 2.0f })
        for (int cfg = 0; cfg < 3; ++cfg)
        {
            SalemEngine e;
            setAll (e, { { params::beta, beta } });
            if (cfg == 1)
                setAll (e, { { params::crush, 100.0f }, { params::fold, 100.0f }, { params::crystal, 100.0f }, { params::ringMs, 4000.0f } });
            if (cfg == 2)
                setAll (e, { { params::crush, 0.0f }, { params::fold, 0.0f }, { params::crystal, 100.0f }, { params::spread, 100.0f } });
            e.prepare (fs);
            Vec L (std::size_t (fs), 0.0f), R (std::size_t (fs), 0.0f);
            render (e, L, &R);
            zero = zero && peakAbs (L) == 0.0f && peakAbs (R) == 0.0f;
        }
    CHECK (zero, "digital silence in -> exactly 0.0 out (4 betas x 3 settings, incl. Crush / Fold / Crystal 100 %%)");

    // Release: 1 s of noise, then silence.
    {
        SalemEngine e;
        setAll (e, { { params::crush, 100.0f }, { params::crystal, 100.0f }, { params::fold, 60.0f } });
        e.prepare (fs);
        const std::size_t n = std::size_t (8.0 * fs), on = std::size_t (fs);
        Vec L (n, 0.0f), R (n, 0.0f);
        const Vec a = noise (on, 0.3, 11), b = noise (on, 0.3, 12);
        std::copy (a.begin(), a.end(), L.begin());
        std::copy (b.begin(), b.end(), R.begin());
        render (e, L, &R);
        const auto at = [&] (double s) { return std::size_t (s * fs); };
        // The choir rings out with T60 = Ring (by design); 3 x Ring after the stop it must be below -120 dBFS.
        const float p1 = std::max (peakAbs (L, at (3.4), at (3.8)), peakAbs (R, at (3.4), at (3.8)));
        std::size_t firstZero = n;
        for (std::size_t i = n; i-- > on;)
            if (L[i] != 0.0f || R[i] != 0.0f)
            {
                firstZero = i + 1;
                break;
            }
        std::printf ("  after 1 s of noise (Ring 800 ms): peak %.1f dBFS at 2.4-2.8 s after the stop; exactly 0 from %.2f s after the stop\n",
                     db (p1), double (firstZero - on) / fs);
        CHECK (db (p1) < -120.0, "below -120 dBFS 3 x Ring after the input stops (%.1f dBFS)", db (p1));
        CHECK (firstZero < n, "the output reaches exact digital silence (%.2f s after the stop)", double (firstZero - on) / fs);
    }

    // No fixed noise floor: scaling the input by 2^-14 (-84 dB) scales the output by exactly 2^-14 (Fold 0: the encoder,
    // choir envelope, halfbands, DC blocker and mix are all positively homogeneous; power-of-two scaling is exact).
    {
        const float s = 1.0f / 16384.0f;
        auto run = [&] (float scale) {
            SalemEngine e;
            setAll (e, { { params::fold, 0.0f }, { params::crush, 100.0f }, { params::crystal, 100.0f }, { params::mix, 70.0f } });
            e.prepare (fs);
            Vec L = noise (24000, 0.4, 21), R = noise (24000, 0.4, 22);
            for (auto& x : L)
                x *= scale;
            for (auto& x : R)
                x *= scale;
            render (e, L, &R);
            return std::make_pair (L, R);
        };
        const auto big = run (1.0f), small = run (s);
        bool exact = true;
        for (std::size_t i = 0; i < big.first.size(); ++i)
            exact = exact && small.first[i] == big.first[i] * s && small.second[i] == big.second[i] * s;
        CHECK (exact, "no fixed noise floor: input x 2^-14 -> output x 2^-14 bit-exactly (1-bit dust and choir scale with the signal)");
    }
}

//==============================================================================
// F6

void testF6()
{
    std::printf ("\n[F6] Alias control (Fold 100 %%, A = 3, Crush 0, Crystal 0, sine 0.5 at ~4.1 kHz)\n");
    const double fs = 48000.0;
    const std::size_t N = std::size_t (1) << 16;
    const std::size_t bin = 5591; // 4095.2 Hz, exact bin
    const double f0 = double (bin) * fs / double (N);
    auto analyse = [&] (const Vec& y, std::size_t off) {
        std::vector<cd> b (N);
        for (std::size_t i = 0; i < N; ++i)
            b[i] = double (y[off + i]) * sousa::test::blackmanHarris (i, N);
        sousa::test::fft (b);
        const double fund = std::norm (b[bin]);
        double worst = 0.0;
        for (std::size_t k = 40; k < N / 2 - 8; ++k)
        {
            // harmonic bins (and their +-6 bin skirts) are signal, everything else alias
            const std::size_t h = (k + bin / 2) / bin;
            if (h >= 1 && (h * bin > k ? h * bin - k : k - h * bin) <= 6)
                continue;
            worst = std::max (worst, std::norm (b[k]));
        }
        return 10.0 * std::log10 (worst / fund);
    };

    SalemEngine e;
    setAll (e, { { params::fold, 100.0f }, { params::crush, 0.0f }, { params::crystal, 0.0f }, { params::mix, 100.0f } });
    e.prepare (fs);
    Vec L = sine (N + 8192, f0, 0.5, fs), R = L;
    render (e, L, &R);
    const double engineDb = analyse (L, 8192);

    Vec naive = sine (N + 8192, f0, 0.5, fs);
    for (auto& x : naive)
        x = float (SalemEngine::foldShape (double (x), 3.0));
    const double naiveDb = analyse (naive, 8192);
    std::printf ("  worst non-harmonic component: engine %.1f dBc, naive 1x fold %.1f dBc\n", engineDb, naiveDb);
    CHECK (engineDb < -80.0, "4x halfband + residual ADAA: aliases below -80 dBc (%.1f dBc)", engineDb);
    CHECK (engineDb < naiveDb - 30.0, "at least 30 dB better than a naive 1x fold (%.1f dB)", naiveDb - engineDb);
}

//==============================================================================
// F7

void testF7()
{
    std::printf ("\n[F7] Latency, transparent path, Mix 0\n");
    bool rates = true;
    for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        SalemEngine e;
        e.prepare (fs);
        const int expect = fs < 64000.0 ? 38 : (fs < 128000.0 ? 31 : 0);
        std::printf ("  %6.1f kHz: oversampling %dx, latency %d samples (%.3f ms)\n", fs / 1000, e.oversampling(), e.latencySamples(),
                     1000.0 * e.latencySamples() / fs);
        rates = rates && e.latencySamples() == expect && 1000.0 * e.latencySamples() / fs <= 2.0;
    }
    CHECK (rates, "latency 38 / 31 / 0 samples (4x / 2x / 1x oversampling), <= 2 ms everywhere (<= 0.87 ms)");

    for (double fs : { 48000.0, 96000.0 })
    {
        SalemEngine e;
        setAll (e, { { params::crush, 0.0f }, { params::crystal, 0.0f }, { params::fold, 0.0f }, { params::mix, 100.0f } });
        e.prepare (fs);
        Vec L (4096, 0.0f), R (4096, 0.0f);
        L[100] = R[100] = 1.0f;
        render (e, L, &R);
        std::size_t pk = 0;
        for (std::size_t i = 0; i < L.size(); ++i)
            if (std::fabs (L[i]) > std::fabs (L[pk]))
                pk = i;
        CHECK (int (pk) - 100 == e.latencySamples() && L[pk] > 0.95f && std::fabs (L[pk - 1] - L[pk + 1]) < 1e-3f, "%.0f kHz: transparent-path impulse peak at exactly the latency (%d, %.4f)",
               fs / 1000, int (pk) - 100, double (L[pk]));

        // 5 kHz sine: wet == latency-aligned input (halfband passband, 5 Hz DC blocker)
        SalemEngine g;
        setAll (g, { { params::crush, 0.0f }, { params::crystal, 0.0f }, { params::fold, 0.0f }, { params::mix, 100.0f } });
        g.prepare (fs);
        Vec x = sine (std::size_t (fs), 5000.0, 0.5, fs), y = x, yr = x;
        render (g, y, &yr);
        double err = 0, ref = 0;
        const int lat = g.latencySamples();
        for (std::size_t i = std::size_t (fs / 2); i < x.size(); ++i)
        {
            err += std::pow (double (y[i]) - x[i - std::size_t (lat)], 2.0);
            ref += double (x[i]) * x[i];
        }
        CHECK (10.0 * std::log10 (err / ref) < -50.0, "%.0f kHz: transparent path == delayed input at 5 kHz (residual %.1f dB)", fs / 1000,
               10.0 * std::log10 (err / ref));
    }

    SalemEngine e;
    setAll (e, { { params::mix, 0.0f }, { params::crush, 100.0f }, { params::fold, 100.0f }, { params::crystal, 100.0f } });
    e.prepare (48000.0);
    const Vec x = noise (20000, 0.5, 31), xr = noise (20000, 0.5, 32);
    Vec L = x, R = xr;
    render (e, L, &R, 333);
    bool exact = true;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        const float dl = i >= 38 ? x[i - 38] : 0.0f, dr = i >= 38 ? xr[i - 38] : 0.0f;
        exact = exact && L[i] == dl && R[i] == dr;
    }
    CHECK (exact, "Mix 0 %%: bit-exact input delayed by the reported latency (38 samples)");
}

//==============================================================================
// F8

void testF8()
{
    std::printf ("\n[F8] DC removal, stereo, mono\n");
    const double fs = 48000.0;
    {
        SalemEngine e;
        setAll (e, { { params::crush, 100.0f }, { params::fold, 70.0f }, { params::crystal, 0.0f } });
        e.prepare (fs);
        Vec L = sine (std::size_t (3 * fs), 300.0, 0.3, fs), R = L;
        for (auto& v : L)
            v += 0.4f; // +0.4 DC offset
        for (auto& v : R)
            v += 0.4f;
        render (e, L, &R);
        double m = 0;
        const std::size_t from = std::size_t (2 * fs);
        for (std::size_t i = from; i < L.size(); ++i)
            m += L[i] / double (L.size() - from);
        CHECK (std::abs (m) < 1e-3, "DC input (+0.4) is removed from the output (mean %.1e)", m);
    }
    auto stereo = [&] (float spread, Vec& L, Vec& R) {
        SalemEngine e;
        setAll (e, { { params::spread, spread }, { params::crystal, 100.0f } });
        e.prepare (fs);
        L = noise (std::size_t (fs), 0.3, 41);
        R = L;
        render (e, L, &R);
    };
    Vec L, R;
    stereo (0.0f, L, R);
    CHECK (bitEqual (L, R), "identical L/R input, Spread 0: L == R bit-exact");
    const Vec stereoLeft = L;
    stereo (100.0f, L, R);
    double sl = 0, sr = 0, slr = 0;
    for (std::size_t i = 4800; i < L.size(); ++i)
    {
        sl += double (L[i]) * L[i];
        sr += double (R[i]) * R[i];
        slr += double (L[i]) * R[i];
    }
    const double corr = slr / std::sqrt (sl * sr);
    std::printf ("  Spread 100 %%: L/R correlation %.3f, level L %.1f dB R %.1f dB\n", corr, 10 * std::log10 (sl), 10 * std::log10 (sr));
    CHECK (corr < 0.98 && corr > 0.2 && std::abs (10 * std::log10 (sl / sr)) < 1.0, "Spread 100 %%: conjugate-phase stereo (decorrelated, balanced)");

    SalemEngine m;
    setAll (m, { { params::spread, 0.0f }, { params::crystal, 100.0f } });
    m.prepare (fs);
    Vec M = noise (std::size_t (fs), 0.3, 41);
    render (m, M, nullptr);
    CHECK (bitEqual (M, stereoLeft), "mono (right == nullptr) == stereo left at Spread 0, bit-exact");
}

//==============================================================================
// F9

void testF9()
{
    std::printf ("\n[F9] Non-explosion and automation\n");
    const double fs = 48000.0;
    std::mt19937 rng (77);
    {
        SalemEngine e;
        e.prepare (fs);
        bool finite = true;
        float worstRatio = 0.0f;
        double hold = 0.0; // input peak hold, 1 s time constant (longer than every internal release except Ring)
        Vec L (512), R (512);
        std::normal_distribution<float> g (0.0f, 1.0f);
        for (int b = 0; b < 10000; ++b)
        {
            for (int p = 0; p < params::bypass; ++p)
                if (rng() % 4 == 0)
                    e.setParameter (p, params::spec (p).minValue + float (rng() % 10001) * 1e-4f * (params::spec (p).maxValue - params::spec (p).minValue));
            const float amp = (b % 97 == 0) ? 100.0f : 0.3f; // +40 dBFS bursts
            const int len = 1 + int (rng() % 512);
            hold *= std::exp (-double (len) / fs);
            for (int i = 0; i < len; ++i)
            {
                L[std::size_t (i)] = amp * g (rng);
                R[std::size_t (i)] = amp * g (rng);
                hold = std::max ({ hold, double (std::fabs (L[std::size_t (i)])), double (std::fabs (R[std::size_t (i)])) });
            }
            e.process (L.data(), R.data(), len);
            for (int i = 0; i < len; ++i)
            {
                finite = finite && std::isfinite (L[std::size_t (i)]) && std::isfinite (R[std::size_t (i)]);
                worstRatio = std::max (worstRatio, float (std::max (std::fabs (L[std::size_t (i)]), std::fabs (R[std::size_t (i)])) / std::max (hold, 1.0)));
            }
        }
        std::printf ("  10,000 random blocks: worst |out| / max(1, input peak hold) = %.1f\n", double (worstRatio));
        CHECK (finite, "10,000 randomly automated blocks incl. +40 dBFS bursts: always finite");
        CHECK (worstRatio < 64.0f, "bounded: |out| < 64 x recent input peak (+12 dB output x Crush step 4 x choir / halfband headroom)");
    }
    {
        SalemEngine e;
        setAll (e, { { params::mix, 100.0f }, { params::crystal, 100.0f }, { params::crush, 100.0f } });
        e.prepare (fs);
        Vec L = noise (48000, 0.3, 51), R = noise (48000, 0.3, 52);
        for (std::size_t i = 0; i < L.size(); i += 101)
        {
            L[i] = std::numeric_limits<float>::quiet_NaN();
            R[i] = (i % 2) ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
        }
        render (e, L, &R);
        bool finite = true;
        for (std::size_t i = 0; i < L.size(); ++i)
            finite = finite && std::isfinite (L[i]) && std::isfinite (R[i]);
        CHECK (finite, "NaN / +-Inf input never reaches the wet path (Mix 100 %%: output finite)");
    }
    {
        // Fast beta automation: a full-range sweep every 100 ms on a steady sine; no clicks beyond the static jump.
        auto maxJump = [&] (bool automate) {
            SalemEngine e;
            setAll (e, { { params::crush, 0.0f }, { params::fold, 40.0f }, { params::crystal, 100.0f }, { params::detent, 100.0f } });
            e.prepare (fs);
            Vec L = sine (std::size_t (2 * fs), 330.0, 0.5, fs), R = L;
            float jump = 0.0f, prev = 0.0f;
            for (std::size_t pos = 0; pos < L.size(); pos += 32)
            {
                if (automate)
                {
                    const double ph = double (pos) / (0.1 * fs);
                    e.setParameter (params::beta, float (1.05 + 0.95 * (0.5 - 0.5 * std::cos (2 * kPi * ph))));
                }
                const std::size_t len = std::min<std::size_t> (32, L.size() - pos); // clamp the final partial block
                e.process (L.data() + pos, R.data() + pos, int (len));
                for (std::size_t i = pos; i < pos + len; ++i)
                {
                    if (i > std::size_t (0.25 * fs))
                        jump = std::max (jump, std::fabs (L[i] - prev));
                    prev = L[i];
                }
            }
            return jump;
        };
        const float st = maxJump (false), au = maxJump (true);
        std::printf ("  max sample-to-sample step: static beta %.4f, beta swept 1.05 <-> 2 at 10 Hz %.4f\n", double (st), double (au));
        CHECK (au < 2.0f * st + 0.05f, "fast beta automation (detent glides included) adds no clicks");
    }
}

//==============================================================================
// F10

struct Event
{
    std::size_t at;
    int param;
    float value;
};

Vec renderWithEvents (const std::vector<Event>& ev, const Vec& inL, const Vec* inR, int blockMode, unsigned seed, Vec* outR)
{
    SalemEngine e;
    e.prepare (48000.0);
    Vec L = inL, R = inR != nullptr ? *inR : Vec();
    std::mt19937 rng (seed);
    std::size_t pos = 0, k = 0;
    while (pos < L.size())
    {
        while (k < ev.size() && ev[k].at <= pos)
        {
            e.setParameter (ev[k].param, ev[k].value);
            ++k;
        }
        std::size_t len = blockMode > 0 ? std::size_t (blockMode) : std::size_t (1 + rng() % 700);
        len = std::min (len, L.size() - pos);
        if (k < ev.size())
            len = std::min (len, ev[k].at - pos);
        e.process (L.data() + pos, inR != nullptr ? R.data() + pos : nullptr, int (len));
        pos += len;
    }
    if (outR != nullptr)
        *outR = R;
    return L;
}

void testF10()
{
    std::printf ("\n[F10] Block-size invariance\n");
    std::vector<Event> ev;
    std::mt19937 rng (9);
    for (int i = 0; i < 60; ++i)
    {
        const int p = int (rng() % params::bypass);
        ev.push_back ({ std::size_t (rng() % 96000), p,
                        params::spec (p).minValue + float (rng() % 1001) * 1e-3f * (params::spec (p).maxValue - params::spec (p).minValue) });
    }
    std::sort (ev.begin(), ev.end(), [] (const Event& a, const Event& b) { return a.at < b.at; });
    const Vec inL = noise (96000, 0.3, 61), inR = noise (96000, 0.3, 62);
    Vec refR;
    const Vec ref = renderWithEvents (ev, inL, &inR, 512, 0, &refR);
    bool same = true;
    for (int mode : { 1, 3, 64, 0 })
    {
        Vec r;
        const Vec l = renderWithEvents (ev, inL, &inR, mode, unsigned (mode + 5), &r);
        same = same && bitEqual (l, ref) && bitEqual (r, refR);
    }
    CHECK (same, "stereo: bit-identical for block sizes 1 / 3 / 64 / 512 / random with 60 automation events");
    const Vec mref = renderWithEvents (ev, inL, nullptr, 512, 0, nullptr);
    const Vec m1 = renderWithEvents (ev, inL, nullptr, 1, 0, nullptr), mr = renderWithEvents (ev, inL, nullptr, 0, 3, nullptr);
    CHECK (bitEqual (mref, m1) && bitEqual (mref, mr), "mono: bit-identical for block sizes 1 / 512 / random");
}

//==============================================================================
// F11

void testF11()
{
    std::printf ("\n[F11] Bypass, Output gain\n");
    const double fs = 48000.0;
    for (int host = 0; host < 2; ++host)
    {
        SalemEngine e;
        e.prepare (fs);
        const Vec x = noise (48000, 0.3, 71), xr = noise (48000, 0.3, 72);
        Vec L = x, R = xr;
        constexpr std::size_t kOn = 47 * 256; // 12032: a block boundary
        for (std::size_t pos = 0; pos < L.size(); pos += 256)
        {
            if (pos == kOn)
            {
                if (host)
                    e.setHostBypassed (true);
                else
                    e.setParameter (params::bypass, 1.0f);
            }
            e.process (L.data() + pos, R.data() + pos, int (std::min<std::size_t> (256, L.size() - pos))); // clamp the final partial block
        }
        // The crushed wet has large sample steps of its own: the crossfade must not add to them.
        float wetStep = 0.0f, fadeStep = 0.0f;
        for (std::size_t i = 6000; i < kOn; ++i)
            wetStep = std::max (wetStep, std::fabs (L[i] - L[i - 1]));
        for (std::size_t i = kOn; i < kOn + 1100; ++i)
            fadeStep = std::max (fadeStep, std::fabs (L[i] - L[i - 1]));
        bool exact = true;
        for (std::size_t i = kOn + 961; i < L.size(); ++i)
            exact = exact && L[i] == x[i - 38] && R[i] == xr[i - 38];
        CHECK (exact, "%s bypass: bit-exact latency-aligned dry after the 20 ms crossfade", host ? "host" : "parameter");
        CHECK (fadeStep <= wetStep + 0.02f, "%s bypass crossfade adds no step (max |delta| %.3f, wet alone %.3f)", host ? "host" : "parameter",
               double (fadeStep), double (wetStep));
        // and back
        if (host)
            e.setHostBypassed (false);
        else
            e.setParameter (params::bypass, 0.0f);
        Vec L2 = noise (4800, 0.3, 73), R2 = L2;
        render (e, L2, &R2, 256);
        CHECK (! bitEqual (L2, noise (4800, 0.3, 73)) && peakAbs (L2) < 10.0f, "%s un-bypass returns to the wet", host ? "host" : "parameter");
    }
    auto rms = [&] (float outDb) {
        SalemEngine e;
        setAll (e, { { params::outputDb, outDb } });
        e.prepare (fs);
        Vec L = noise (48000, 0.3, 81), R = noise (48000, 0.3, 82);
        render (e, L, &R);
        double s = 0;
        for (std::size_t i = 24000; i < L.size(); ++i)
            s += double (L[i]) * L[i];
        return std::sqrt (s / 24000.0);
    };
    const double g = db (rms (-6.0f) / rms (0.0f));
    CHECK (std::abs (g + 6.0) < 0.05, "Output -6 dB -> %.2f dB", g);
}

//==============================================================================
// F12

void testF12()
{
    std::printf ("\n[F12] Telemetry\n");
    const double fs = 48000.0;
    SalemEngine e;
    MeteringSnapshot meters;
    e.setMeteringSnapshot (&meters);
    setAll (e, { { params::beta, float (kSalem1 + 0.001) }, { params::detent, 100.0f } });
    e.prepare (fs);
    std::vector<SalemTelemetryFrame> frames;
    for (int c = 0; c < 24; ++c)
    {
        Vec L = noise (4000, 0.3, unsigned (100 + c)), R = noise (4000, 0.3, unsigned (200 + c));
        e.process (L.data(), R.data(), 4000);
        drain (e, &frames);
    }
    CHECK (frames.size() == 96000 / 256, "cadence: one frame per 256 host samples (%zu frames for 2 s)", frames.size());
    bool seq = true, ranges = true;
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        const auto& f = frames[i];
        seq = seq && f.sequence == std::uint32_t (i + 1);
        auto in01 = [] (const auto& arr) {
            for (float v : arr)
                if (! (v >= 0.0f && v <= 1.0f))
                    return false;
            return true;
        };
        ranges = ranges && in01 (f.spectrum) && in01 (f.histogram) && in01 (f.voiceLevel) && f.lock >= 0.0f && f.lock <= 1.0f;
        for (float v : f.foldCurve)
            ranges = ranges && v >= -1.0f && v <= 1.0f;
    }
    CHECK (seq && ranges, "sequence 1, 2, 3, ...; spectrum / histogram / voices / lock in 0..1; fold curve in -1..1");
    const auto& f = frames.back();
    std::printf ("  beta %.7f (knob %.7f) landmark %d class %d lock %.2f captured %.0f; quartic a=%.3f b=%.6f residual %.1e; theta %.4f; bits %.2f; dust %.1f dB\n",
                 double (f.beta), double (f.betaKnob), int (f.landmarkIndex), int (f.landmarkClass), double (f.lock), double (f.captured),
                 double (f.quarticA), double (f.quarticB), double (f.salemResidual), double (f.theta), double (f.bitDensity), double (f.dustDb));
    CHECK (f.captured == 1.0f && f.landmarkIndex == 10.0f && f.landmarkClass == 3.0f && f.lock == 1.0f && f.salemResidual < 1e-5f,
           "on the Salem I detent: captured, class Salem-4, lock 1, integral quartic");
    CHECK (std::abs (f.quarticA - 1.0f) < 1e-6f && std::abs (f.quarticB + 1.0f) < 1e-5f, "quartic (a, b) = (1, -1)");
    const float r2 = f.rootRe[2] * f.rootRe[2] + f.rootIm[2] * f.rootIm[2];
    CHECK (std::abs (r2 - 1.0f) < 1e-5f && std::abs (f.rootRe[0] * f.rootRe[1] - 1.0f) < 1e-5f && f.rootIm[3] == -f.rootIm[2],
           "constellation: e^{+-i theta} on the unit circle, beta x 1/beta = 1");
    CHECK (std::abs (f.rootRe[0] + f.rootRe[1] + 2.0f * f.rootRe[2] - 1.0f) < 1e-5f, "trace of the four roots = a = 1");
    CHECK (f.bitDensity > 0.4f && f.bitDensity < 0.6f, "balanced 1-bit stream on zero-mean input (%.3f)", double (f.bitDensity));
    float hmax = 0, smax = 0;
    for (float v : f.histogram)
        hmax = std::max (hmax, v);
    for (float v : f.spectrum)
        smax = std::max (smax, v);
    CHECK (hmax == 1.0f && smax > 0.3f && f.latencySamples == 38.0f && f.oversampling == 4.0f && f.inputRms > 0.0f && f.wetDb > -40.0f,
           "histogram peak-normalised, spectrum lit, latency / oversampling, levels");
    CHECK (f.voiceHz[2] > 219.0f && f.voiceHz[2] < 221.0f && std::abs (f.voiceHz[3] / f.voiceHz[2] - float (kSalem1)) < 1e-4f,
           "voiceHz = Root x beta^k");

    // A generic beta: not captured, residual > 0
    {
        SalemEngine g;
        setAll (g, { { params::beta, 1.7f }, { params::detent, 100.0f }, { params::fold, 0.0f } });
        g.prepare (fs);
        Vec L = noise (2048, 0.3, 5), R = L;
        render (g, L, &R);
        std::vector<SalemTelemetryFrame> fr;
        drain (g, &fr);
        const auto& h = fr.back();
        CHECK (h.captured == 0.0f && h.salemResidual > 0.01f && h.lock == 0.0f, "generic beta 1.7: not captured, residual %.3f, lock 0",
               double (h.salemResidual));
        bool ident = true;
        for (std::size_t p = 0; p < kFoldCurvePoints; ++p)
            ident = ident && std::abs (h.foldCurve[p] - (-1.0f + 2.0f * float (p) / float (kFoldCurvePoints - 1))) < 1e-6f;
        CHECK (ident, "Fold 0: the fold curve is the identity");
    }

    // consumer
    SalemTelemetryConsumer c;
    Vec a = noise (4096, 0.3, 9), b = noise (4096, 0.3, 10);
    a[100] = 0.99f;
    e.process (a.data(), b.data(), 4096);
    const int popped = c.tick (e.telemetry(), &meters, 1.0);
    const auto& v = c.getView();
    CHECK (popped == 16 && v.live && v.hasFrame, "consumer drains 16 frames, live");
    CHECK (v.frame.inputPeak >= 0.99f && v.inputPeakL >= 0.99f, "peaks max-accumulate over the drained frames + metering");
    bool bits = true;
    for (std::size_t i = 0; i < 64; ++i)
        bits = bits && v.bits[i] == float ((v.frame.bits >> (63 - i)) & 1u);
    CHECK (bits, "bits[64] expanded from the register, oldest first");
    CHECK (v.wetHistory.back() > 0.0f && std::abs (v.betaHistory.back() - v.frame.beta) < 1e-9f && v.activeVoiceOrModeCount == 5,
           "wet / beta history + 5 sounding voices (%u)", v.activeVoiceOrModeCount);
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
    SalemTelemetryFrame tmp;
    CHECK (! e.telemetry().tryPop (tmp) && ! c.getView().hasFrame, "discardPending empties the ring");
}

//==============================================================================
// F13

void testF13()
{
    std::printf ("\n[F13] Parameter contract\n");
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
    CHECK (std::abs (params::spec (params::beta).defaultValue - float (kSalem1)) < 1e-6f, "default Beta = Salem I");

    float v = 0.0f;
    CHECK (params::parseValue (params::beta, "1.618", v) && std::abs (v - 1.618f) < 1e-6f, "Beta parses 1.618");
    CHECK (params::parseValue (params::beta, "Salem2", v) && std::abs (v - float (kSalem2)) < 1e-6f && params::parseValue (params::beta, "phi", v),
           "Beta parses salem1 / salem2 / phi");
    CHECK (params::parseValue (params::beta, "3", v) && v == 2.0f && params::parseValue (params::beta, "0.5", v) && v == 1.05f, "Beta clamps");
    CHECK (params::parseValue (params::rootHz, "A3", v) && std::abs (v - 220.0f) < 1e-3f, "Root parses A3 -> 220 Hz");
    CHECK (params::parseValue (params::rootHz, "c#4", v) && std::abs (v - 277.18f) < 0.01f && params::parseValue (params::rootHz, "Bb2", v)
               && std::abs (v - 116.54f) < 0.01f,
           "Root parses c#4 / Bb2");
    CHECK (params::parseValue (params::rootHz, "0.5 kHz", v) && v == 500.0f && params::parseValue (params::rootHz, "330 Hz", v) && v == 330.0f,
           "Root parses Hz / kHz");
    CHECK (params::parseValue (params::ringMs, "1.2 s", v) && std::abs (v - 1200.0f) < 1e-3f, "Ring parses \"1.2 s\"");
    CHECK (params::parseValue (params::outputDb, "-6 dB", v) && v == -6.0f, "Output parses -6 dB");
    CHECK (! params::parseValue (params::mix, "abc", v) && ! params::parseValue (params::rootHz, "H4", v), "unreadable text is rejected");
    CHECK (params::legalise (params::beta, std::numeric_limits<float>::quiet_NaN()) == params::spec (params::beta).defaultValue, "NaN -> default");
    CHECK (params::formatValue (params::beta, float (kSalem1)) == "1.7221" && params::formatValue (params::rootHz, 220.0f) == "220 Hz A3",
           "Beta / Root text (\"%s\", \"%s\")", params::formatValue (params::beta, float (kSalem1)).c_str(),
           params::formatValue (params::rootHz, 220.0f).c_str());
    CHECK (params::formatValue (params::ringMs, 800.0f) == "800 ms" && params::formatValue (params::ringMs, 1200.0f) == "1.20 s"
               && params::formatValue (params::bypass, 1.0f) == "On",
           "Ring / bypass text");
    for (int i : { params::rootHz, params::ringMs })
    {
        const auto& s = params::spec (i);
        const double k = params::skewFactor (s);
        const double mid = s.minValue + (s.maxValue - s.minValue) * std::pow (0.5, 1.0 / k);
        CHECK (std::abs (mid - s.skewCentre) < 1e-3 * s.skewCentre, "%s skew puts %.0f at mid travel (skew %.4f)", s.name, double (s.skewCentre), k);
    }
}

//==============================================================================
// F14

void testF14()
{
    std::printf ("\n[F14] Real time\n");
    {
        SalemEngine e;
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
        SalemEngine e;
        Vec L = noise (256, 0.2, 4), R = noise (256, 0.2, 5);
        const Vec l0 = L, r0 = R;
        e.process (L.data(), R.data(), 256);
        CHECK (bitEqual (L, l0) && bitEqual (R, r0), "unprepared engine passes audio through untouched");
    }
    {
        bool finite = true;
        for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            SalemEngine e;
            setAll (e, { { params::crush, 100.0f }, { params::fold, 100.0f }, { params::crystal, 100.0f }, { params::ringMs, 4000.0f } });
            e.prepare (fs);
            Vec L = noise (std::size_t (fs), 100.0, 6), R = noise (std::size_t (fs), 100.0, 7);
            render (e, L, &R);
            for (std::size_t i = 0; i < L.size(); ++i)
                finite = finite && std::isfinite (L[i]) && std::isfinite (R[i]);
        }
        CHECK (finite, "44.1-192 kHz at +40 dBFS, Crush / Fold / Crystal 100 %%, Ring 4 s: finite");
    }
    {
        SalemEngine e;
        bool ok = true;
        for (double fs : { 44100.0, 96000.0, 192000.0, 48000.0 })
        {
            e.prepare (fs);
            Vec L = noise (4096, 0.2, 8), R = noise (4096, 0.2, 9);
            render (e, L, &R);
            for (float x : L)
                ok = ok && std::isfinite (x);
            ok = ok && e.latencySamples() == (fs < 64000.0 ? 38 : (fs < 128000.0 ? 31 : 0));
        }
        CHECK (ok, "re-prepare 44.1 -> 96 -> 192 -> 48 kHz (latency follows the oversampling)");
    }
}

//==============================================================================
// F15

void testF15()
{
    std::printf ("\n[F15] CPU (best of 3 x 5 s, stereo, 512-sample blocks, input generation included)\n");
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        SalemEngine e;
        setAll (e, { { params::crush, 70.0f }, { params::fold, 50.0f }, { params::crystal, 60.0f } });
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
        CHECK (pct < 3.0, "under 3 %% of one core at %.1f kHz (%.2f %%)", rate / 1000, pct);
    }
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter run { argc, argv };
    if (run ("F1")) testF1();
    if (run ("F2")) testF2();
    if (run ("F3")) testF3();
    if (run ("F4")) testF4();
    if (run ("F5")) testF5();
    if (run ("F6")) testF6();
    if (run ("F7")) testF7();
    if (run ("F8")) testF8();
    if (run ("F9")) testF9();
    if (run ("F10")) testF10();
    if (run ("F11")) testF11();
    if (run ("F12")) testF12();
    if (run ("F13")) testF13();
    if (run ("F14")) testF14();
    if (run ("F15")) testF15();
    return sousa::test::summarise();
}

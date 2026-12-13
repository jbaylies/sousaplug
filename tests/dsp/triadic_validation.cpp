// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-013 TRIADIC PHANTASM harness (framework-free: trilinear operator, TriadicEngine, TriadicTelemetryConsumer,
// parameter contract). Sections:
//   V1  Kernel + exact trilinear response: odd-lag Hilbert symbol m(theta) ~ sgn, the literal all-k sketch is a
//       sawtooth; the block evaluator matches the exact discrete symbol (incl. Lagrange) for random real triads
//   V2  Quadrature + resonance lines: an aligned triad (r . w = 0) is nulled by D and peaks in S
//   V3  Selectivity vs a memoryless x^3: tone vs noise, harmonic vs inharmonic chords, "mud" (energy off the
//       input's partials), tone + noise lattice SNR. Encodes what IS and what is NOT true (see the T-013 report)
//   V4  Level law + calibration: wet ~ A^law (1, 2, 3), -60 dBFS stays -60 dBFS at Law 1, laws agree at -18 dBFS,
//       loud input never exceeds the +6 dBFS ceiling
//   V5  Aliasing: half-band design; audible-band fold-back of a 9 + 11 kHz two-tone at 1x vs 2x
//   V6  Latency: < 5 ms at 44.1-192 kHz, wet centroid == reported latency, Mix 0 == input delayed bit-exactly,
//       latency independent of every parameter
//   V7  Block-size invariance (bit-identical output for 1 / 3 / 64 / 512 / random blocks, stereo, mono, sidechain)
//   V8  Bypass (parameter + host, crossfade then bit-exact delayed dry), Output gain, Width
//   V9  Sidechain: fallback without a sidechain (bit-identical to Self), latch, gate, rhythmic contrast, level
//       independence, mono sidechain, clickless routing change, non-finite sidechain
//   V10 Telemetry: frame cadence, field ranges, slopes, flags, bands, triad resonance; consumer
//   V11 Parameter contract: HostIDs, IDs, text round trips, skew centre
//   V12 Real time: 0 allocations in process() under automation, unprepared pass-through, extreme / non-finite
//       input at 44.1-192 kHz, re-prepare
//   V13 CPU benchmark (opt-in, label `benchmark`)
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/triadic_validation.cpp -o triadic_validation && ./triadic_validation

#include "plugins/triadic_phantasm/dsp/triadic_engine.h"
#include "plugins/triadic_phantasm/source/triadic_telemetry_consumer.h"
#include "tests/dsp/dsp_test_util.h"

#include <atomic>
#include <chrono>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <new>
#include <random>
#include <set>
#include <vector>

// ---- allocation counter (counts only while a test opts in) ------------------------------------------------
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
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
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
void operator delete (void* p, std::align_val_t) noexcept
{
#ifdef _WIN32
    _aligned_free (p);
#else
    std::free (p);
#endif
}
void operator delete (void* p, std::size_t, std::align_val_t al) noexcept { operator delete (p, al); }

using namespace sousa;
using namespace sousa::triadic;
using sousa::test::db;
using sousa::test::kPi;

namespace
{
using Vec = std::vector<float>;
using CVec = std::vector<std::complex<double>>;

//==============================================================================
// Rendering helpers

struct Event
{
    long at;
    int index;  ///< parameter index, or -1 = host bypass
    float value;
};

using BlockGen = std::function<int()>;

BlockGen fixedBlocks (int n) { return [n] { return n; }; }
BlockGen randomBlocks (unsigned seed, int maxBlock = 700)
{
    auto rng = std::make_shared<std::mt19937> (seed);
    return [rng, maxBlock] { return 1 + int ((*rng)() % unsigned (maxBlock)); };
}

/// Processes L/R (R may be null: mono) in place with an optional sidechain, splitting host blocks at events exactly
/// like TriadicPhantasmProcessor::render.
void render (TriadicEngine& e, Vec& L, Vec* R, const Vec* sL, const Vec* sR, const std::vector<Event>& events, BlockGen blocks)
{
    const long n = long (L.size());
    std::size_t ev = 0;
    long pos = 0;
    while (pos < n)
    {
        const long blockEnd = std::min (n, pos + long (blocks()));
        while (pos < blockEnd)
        {
            for (; ev < events.size() && events[ev].at <= pos; ++ev)
            {
                if (events[ev].index < 0)
                    e.setHostBypassed (events[ev].value >= 0.5f);
                else
                    e.setParameter (events[ev].index, events[ev].value);
            }
            long next = blockEnd;
            if (ev < events.size())
                next = std::min (next, std::max (pos + 1, events[ev].at));
            e.process (L.data() + pos, R != nullptr ? R->data() + pos : nullptr,
                       sL != nullptr ? sL->data() + pos : nullptr, sR != nullptr ? sR->data() + pos : nullptr, int (next - pos));
            pos = next;
        }
    }
}

void setAll (TriadicEngine& e, std::initializer_list<std::pair<int, float>> values)
{
    for (const auto& [i, v] : values)
        e.setParameter (i, v);
}

double rms (const Vec& v, std::size_t from = 0, std::size_t to = 0)
{
    to = to == 0 ? v.size() : std::min (to, v.size());
    double s = 0.0;
    for (std::size_t i = from; i < to; ++i)
        s += double (v[i]) * v[i];
    return std::sqrt (s / double (std::max<std::size_t> (1, to - from)));
}

double peakAbs (const Vec& v, std::size_t from = 0)
{
    double p = 0.0;
    for (std::size_t i = from; i < v.size(); ++i)
        p = std::max (p, double (std::fabs (v[i])));
    return p;
}

bool allFinite (const Vec& v)
{
    for (float x : v)
        if (! std::isfinite (x))
            return false;
    return true;
}

bool sameBits (const Vec& a, const Vec& b)
{
    return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
}

/// 4-note minor-7 chord (220 / 261.63 / 329.63 / 392 Hz), 6 harmonics each at 1/h, scaled to `rmsLevel`.
Vec chord (std::size_t n, double fs, double rmsLevel, bool harmonic = true, unsigned seed = 7)
{
    Vec v (n, 0.0f);
    std::mt19937 r2 (seed);
    std::uniform_real_distribution<double> ph (0, 2 * kPi);
    for (double f0 : { 220.0, 261.63, 329.63, 392.0 })
        for (int h = 1; h <= 6; ++h)
        {
            const double f = harmonic ? f0 * h : f0 * std::pow (double (h), 1.13), p = ph (r2);
            for (std::size_t i = 0; i < n; ++i)
                v[i] += float (std::sin (2 * kPi * f * double (i) / fs + p) / h);
        }
    const double e = rms (v);
    for (float& s : v)
        s = float (s * rmsLevel / e);
    return v;
}

Vec noise (std::size_t n, double rmsLevel, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> g (0.0f, float (rmsLevel));
    Vec v (n);
    for (auto& s : v)
        s = g (rng);
    return v;
}

/// Wet-only render (Mix 100 %) of a mono-in-both-channels signal; returns L.
Vec wetOf (const Vec& in, double fs, std::initializer_list<std::pair<int, float>> values, int osOverride = 0)
{
    TriadicEngine e;
    setAll (e, { { params::mix, 100.0f }, { params::lowCutHz, 20.0f } });
    setAll (e, values);
    e.prepare (fs, osOverride);
    Vec L = in, R = in;
    render (e, L, &R, nullptr, nullptr, {}, fixedBlocks (512));
    return L;
}

/// Blackman-Harris power spectrum of y[from .. from + N).
std::vector<double> powerSpectrum (const Vec& y, std::size_t from, std::size_t N)
{
    CVec a (N);
    for (std::size_t i = 0; i < N; ++i)
        a[i] = double (y[from + i]) * sousa::test::blackmanHarris (i, N);
    sousa::test::fft (a);
    std::vector<double> p (N / 2);
    for (std::size_t i = 0; i < N / 2; ++i)
        p[i] = std::norm (a[i]);
    return p;
}

/// Complex amplitude of the component at Omega (rad/sample) in y[0..N), Blackman-Harris windowed projection.
std::complex<double> project (const std::vector<double>& y, double omega)
{
    std::complex<double> acc = 0.0;
    double wsum = 0.0;
    const std::size_t N = y.size();
    for (std::size_t n = 0; n < N; ++n)
    {
        const double w = sousa::test::blackmanHarris (n, N);
        acc += w * y[n] * std::polar (1.0, -omega * double (n));
        wsum += w;
    }
    return 2.0 * acc / wsum;
}

//==============================================================================
// Operator-level helpers (op-rate signals, no engine)

struct OpOut
{
    std::vector<double> D, S, C; ///< trilinear Hilbert, resonant companion, memoryless cube of the centre sample
};

/// Self-mode operator over x: N outputs starting at centre index `first` (needs first >= reach + 4).
OpOut runOperator (const Vec& x, const Vec& y, const Vec& z, const TapTable& tab, const Kernel& k, int first, int N)
{
    OpOut o;
    o.D.resize (std::size_t (N));
    o.S.resize (std::size_t (N));
    o.C.resize (std::size_t (N));
    float pm[kOpBlock], pp[kOpBlock];
    for (int b = 0; b < N; b += kOpBlock)
    {
        const int c = first + b;
        evaluateBlock (tab, k, &x[std::size_t (c)], &y[std::size_t (c)], &z[std::size_t (c)], pm, pp);
        for (int i = 0; i < kOpBlock && b + i < N; ++i)
        {
            o.D[std::size_t (b + i)] = double (pm[i]) - pp[i];
            o.S[std::size_t (b + i)] = double (pm[i]) + pp[i];
            const double v = x[std::size_t (c + i)];
            o.C[std::size_t (b + i)] = v * v * v;
        }
    }
    return o;
}

/// White noise at the host rate, upsampled 2x with the engine's half-band: what the operator sees at 96 kHz.
Vec upsampledNoise (int lenOp, double rmsLevel, unsigned seed)
{
    dsp::HalfbandUpsampler up;
    up.setDesign (dsp::HalfbandDesign::kaiser (16, 90.0));
    const Vec base = noise (std::size_t (lenOp / 2 + 64), 1.0, seed);
    Vec out;
    out.reserve (base.size() * 2);
    for (float s : base)
    {
        float two[2];
        up.process (s, two);
        out.push_back (two[0]);
        out.push_back (two[1]);
    }
    out.erase (out.begin(), out.begin() + 128); // filter warm-up
    out.resize (std::size_t (lenOp));
    const double r = rms (out);
    for (auto& s : out)
        s = float (s * rmsLevel / r);
    return out;
}

double meanSquare (const std::vector<double>& v)
{
    double s = 0.0;
    for (double x : v)
        s += x * x;
    return s / double (v.size());
}

std::vector<double> powerSpectrumD (const std::vector<double>& y)
{
    const std::size_t N = y.size();
    CVec a (N);
    for (std::size_t i = 0; i < N; ++i)
        a[i] = y[i] * sousa::test::blackmanHarris (i, N);
    sousa::test::fft (a);
    std::vector<double> p (N / 2);
    for (std::size_t i = 0; i < N / 2; ++i)
        p[i] = std::norm (a[i]);
    return p;
}

/// Share of spectral energy (bins >= 2) within +-4 bins of `lines`.
double lineShare (const std::vector<double>& p, const std::set<int>& lines)
{
    double tot = 0.0, on = 0.0;
    std::vector<char> mark (p.size(), 0);
    for (int b : lines)
        for (int d = -4; d <= 4; ++d)
            if (b + d > 1 && b + d < int (p.size()))
                mark[std::size_t (b + d)] = 1;
    for (std::size_t i = 2; i < p.size(); ++i)
    {
        tot += p[i];
        if (mark[i])
            on += p[i];
    }
    return on / tot;
}

//==============================================================================
// V1: kernel symbol + exact trilinear response

void testV1()
{
    std::printf ("\n[V1] Kernel symbol and exact trilinear response\n");
    const auto k = Kernel::make();

    const double ms = k.meanSquare();
    double mMin = 9.0, mMax = -9.0;
    for (double th = 0.1 * kPi; th <= 0.9 * kPi; th += 0.0005)
    {
        mMin = std::min (mMin, k.m (th));
        mMax = std::max (mMax, k.m (th));
    }
    std::printf ("  odd-lag kernel: 2 sum c^2 = %.4f, m on [0.1pi, 0.9pi] = %.5f .. %.5f, m(0.02pi) = %.3f, s(0) = %.3f\n",
                 ms, mMin, mMax, k.m (0.02 * kPi), k.s (0.0));
    CHECK (ms > 0.95 && ms < 1.0, "mean-square symbol %.4f (ideal sgn = 1)", ms);
    CHECK (mMin > 0.9995 && mMax < 1.0005, "m(theta) flat to 5e-4 on [0.1pi, 0.9pi] (%.5f .. %.5f)", mMin, mMax);
    CHECK (k.m (0.0) == 0.0 && std::abs (k.m (kPi)) < 1e-6, "m(0) = m(pi) = 0 (p.v. nulls)");
    CHECK (std::abs (k.m (0.3) + k.m (-0.3)) < 1e-12 && std::abs (k.s (0.3) - k.s (-0.3)) < 1e-12, "m odd, s even");
    CHECK (k.s (0.0) > 2.5, "resonant symbol peaks on the aligned line: s(0) = %.3f", k.s (0.0));

    // The literal sketch (every integer lag, 1/(pi k), Hann) has the sawtooth symbol 1 - theta/pi, not sgn.
    auto literal = [] (double th)
    {
        double acc = 0.0;
        for (int kk = 1; kk <= kMaxLag + 1; ++kk)
        {
            const double h = std::cos (0.5 * kPi * kk / double (kMaxLag + 2));
            acc += 2.0 / (kPi * kk) * h * h * std::sin (kk * th);
        }
        return acc;
    };
    double sawErr = 0.0;
    for (double t : { 0.1, 0.25, 0.5, 0.75, 0.9 })
        sawErr = std::max (sawErr, std::abs (literal (t * kPi) - (1.0 - t)));
    std::printf ("  literal sketch: m(0.5pi) = %.4f, m(0.9pi) = %.4f, max |m - (1 - theta/pi)| = %.4f\n", literal (0.5 * kPi), literal (0.9 * kPi), sawErr);
    CHECK (sawErr < 0.01 && literal (0.5 * kPi) < 0.51, "the literal all-k sketch is a sawtooth (quadrature gain 0.5 at pi/2)");

    // Exact response: evaluateBlock vs the exact discrete symbol (incl. 4-point Lagrange), random real triads.
    std::mt19937 rng (11);
    std::uniform_real_distribution<double> om (0.01 * kPi, 0.4 * kPi), ph (0.0, 2.0 * kPi);
    double worst = 0.0, scale = 0.0;
    for (double morph : { 0.0, 0.37, 1.0 })
    {
        const auto sl = Slopes::forMorph (morph);
        TapTable tab;
        tab.build (sl.r1(), sl.r2(), 5);
        const int reach = tab.reach();
        for (int trial = 0; trial < 12; ++trial)
        {
            const double w[3] = { om (rng), om (rng), om (rng) }, p[3] = { ph (rng), ph (rng), ph (rng) };
            const int len = 2 * reach + 8 + 64;
            Vec u (static_cast<std::size_t> (len)), v (static_cast<std::size_t> (len)), x (static_cast<std::size_t> (len));
            for (int n = 0; n < len; ++n)
            {
                u[std::size_t (n)] = float (std::cos (w[0] * n + p[0]));
                v[std::size_t (n)] = float (std::cos (w[1] * n + p[1]));
                x[std::size_t (n)] = float (std::cos (w[2] * n + p[2]));
            }
            float pm[kOpBlock], pp[kOpBlock];
            const int c0 = reach + 4;
            evaluateBlock (tab, k, &u[std::size_t (c0)], &v[std::size_t (c0)], &x[std::size_t (c0)], pm, pp);
            for (int i = 0; i < kOpBlock; ++i)
            {
                const int c = c0 + i;
                double predM = 0.0, predP = 0.0;
                for (int s = 0; s < 8; ++s)
                {
                    const double s1 = (s & 1) ? -1 : 1, s2 = (s & 2) ? -1 : 1, s3 = (s & 4) ? -1 : 1;
                    const auto g = exactTriadGain (tab, k, s1 * w[0], s2 * w[1], s3 * w[2]);
                    const auto e = std::polar (0.125, s1 * (w[0] * c + p[0]) + s2 * (w[1] * c + p[1]) + s3 * (w[2] * c + p[2]));
                    predM += (e * std::complex<double> (g.pr, g.pi)).real();
                    predP += (e * std::complex<double> (g.fr, g.fi)).real();
                }
                worst = std::max ({ worst, std::abs (pm[i] - predM), std::abs (pp[i] - predP) });
                scale = std::max ({ scale, std::abs (predM), std::abs (predP) });
            }
        }
    }
    std::printf ("  evaluateBlock vs exact discrete symbol, 36 random real triads x 16 outputs: max |error| = %.2e (output scale %.2f)\n", worst, scale);
    CHECK (worst < 2e-5, "block evaluator == exact trilinear symbol (max error %.2e)", worst);
}

//==============================================================================
// V2: aligned triads are nulled by D and peak in S

void testV2()
{
    std::printf ("\n[V2] Quadrature and resonance lines (cross triad u, v, w distinct)\n");
    const auto k = Kernel::make();
    const int N = 1 << 15;
    for (double morph : { 0.0, 1.0 })
    {
        const auto sl = Slopes::forMorph (morph);
        TapTable tab;
        tab.build (sl.r1(), sl.r2(), 5);
        const int reach = tab.reach();
        const double w1 = 0.071 * kPi, w2 = 0.113 * kPi;
        const double w3a = sl.r1() * w1 + sl.r2() * w2;       // (+,+,-) aligned: r1 w1 + r2 w2 - w3 = 0
        const double w3d = w3a + 0.5 * kPi / 5.0;             // detuned: theta = -pi/2 (|m| = 1, s ~ 0)
        auto measure = [&] (double w3, double& dAmp, double& sAmp)
        {
            const int len = N + 2 * reach + 16;
            Vec u (static_cast<std::size_t> (len)), v (static_cast<std::size_t> (len)), x (static_cast<std::size_t> (len));
            for (int n = 0; n < len; ++n)
            {
                u[std::size_t (n)] = float (std::cos (w1 * n + 0.3));
                v[std::size_t (n)] = float (std::cos (w2 * n + 1.1));
                x[std::size_t (n)] = float (std::cos (w3 * n + 2.0));
            }
            const auto o = runOperator (u, v, x, tab, k, reach + 4, N);
            const double omega = w1 + w2 - w3;
            dAmp = std::abs (project (o.D, omega));
            sAmp = std::abs (project (o.S, omega));
        };
        double dA, sA, dD, sD;
        measure (w3a, dA, sA);
        measure (w3d, dD, sD);
        // a real triad's (+,+,-) line has amplitude |gain| / 4
        std::printf ("  morph %.0f (%.3f : %.3f : 1): aligned D %.1f dB, S %+.1f dB; detuned (theta = -pi/2) D %+.1f dB (re. |m| = 1)\n",
                     morph, sl.r1(), sl.r2(), db (dA * 4.0), db (sA * 4.0), db (dD * 4.0));
        CHECK (db (dA / dD) < -50.0, "aligned triad nulled by D: %.1f dB below a detuned one", db (dA / dD));
        CHECK (std::abs (db (dD * 4.0)) < 0.1, "detuned triad passes D with |m| = 1 (%.2f dB)", db (dD * 4.0));
        CHECK (db (sA * 4.0) > 8.0, "aligned triad peaks in S: %+.1f dB (s(0) = %+.1f dB)", db (sA * 4.0), db (k.s (0.0)));
    }
}

//==============================================================================
// V3: selectivity vs x^3

void testV3()
{
    std::printf ("\n[V3] Selectivity vs a memoryless cube x^3 (operator rate 96 kHz, Self, equal input RMS)\n");
    const auto k = Kernel::make();
    TapTable tab;
    const auto sl = Slopes::forMorph (0.0);
    tab.build (sl.r1(), sl.r2(), 5);
    const int reach = tab.reach(), N = 1 << 16, len = N + 2 * reach + 16;
    const double F = 96000.0;

    // (a) power relative to x^3: noise vs tone vs chords. The noise is 48 kHz white noise upsampled with the
    //     engine's half-band (full band to ~20 kHz), i.e. exactly what the operator sees in the plugin.
    const Vec wn = upsampledNoise (len, 1.0, 3);
    Vec tone (static_cast<std::size_t> (len));
    for (int i = 0; i < len; ++i)
        tone[std::size_t (i)] = float (std::sqrt (2.0) * std::sin (2 * kPi * 440.0 * i / F));
    const Vec harm = chord (std::size_t (len), F, 1.0, true), inh = chord (std::size_t (len), F, 1.0, false);

    struct R { double dRel, sRel, ratio; };
    auto rel = [&] (const Vec& x)
    {
        const auto o = runOperator (x, x, x, tab, k, reach + 4, N);
        const double d = meanSquare (o.D), s = meanSquare (o.S), c = meanSquare (o.C);
        return R { 10 * std::log10 (d / c), 10 * std::log10 (s / c), s / (s + d) };
    };
    const R rn = rel (wn), rt = rel (tone), rh = rel (harm), ri = rel (inh);
    std::printf ("  power re. x^3:        D          S       E[S^2]/(E[S^2]+E[D^2])\n");
    std::printf ("    noise          %+6.1f dB  %+6.1f dB   %.3f\n", rn.dRel, rn.sRel, rn.ratio);
    std::printf ("    tone 440 Hz    %+6.1f dB  %+6.1f dB   %.3f\n", rt.dRel, rt.sRel, rt.ratio);
    std::printf ("    harmonic m7    %+6.1f dB  %+6.1f dB   %.3f\n", rh.dRel, rh.sRel, rh.ratio);
    std::printf ("    inharmonic m7  %+6.1f dB  %+6.1f dB   %.3f\n", ri.dRel, ri.sRel, ri.ratio);
    CHECK (rh.dRel - rn.dRel > 8.0, "D favours tonal over noise by %.1f dB more than x^3 does", rh.dRel - rn.dRel);
    CHECK (rh.sRel - rn.sRel > 15.0, "S favours tonal over noise by %.1f dB more than x^3 does", rh.sRel - rn.sRel);
    CHECK (std::abs (rn.ratio - 0.5) < 0.02, "noise: E[S^2] = E[D^2] (Parseval), ratio %.3f", rn.ratio);
    // Honest negative: no measurable harmonic-vs-inharmonic preference in total energy.
    CHECK (std::abs (rh.ratio - ri.ratio) < 0.02 && std::abs (rh.dRel - ri.dRel) < 1.0,
           "NOT chord-aware in energy: harmonic vs inharmonic ratio %.3f vs %.3f", rh.ratio, ri.ratio);

    // (b) "mud": share of output energy on an inharmonic input's own partial frequencies (FFT-bin exact).
    auto partialSet = [&] (bool harmonic, Vec& x, std::set<int>& lines)
    {
        x.assign (std::size_t (len), 0.0f);
        std::mt19937 rng (3);
        std::uniform_real_distribution<double> ph (0, 2 * kPi);
        for (int h = 1; h <= 7; ++h)
        {
            const int b = harmonic ? 150 * h : int (std::lround (150.0 * std::pow (double (h), 1.21)));
            lines.insert (b);
            const double p = ph (rng), a = 1.0 / h;
            for (int i = 0; i < len; ++i)
                x[std::size_t (i)] += float (a * std::sin (2 * kPi * b * double (i - reach - 4) / N + p));
        }
    };
    {
        Vec x;
        std::set<int> lines;
        partialSet (false, x, lines);
        const auto o = runOperator (x, x, x, tab, k, reach + 4, N);
        const double c = lineShare (powerSpectrumD (o.C), lines), d = lineShare (powerSpectrumD (o.D), lines),
                     s = lineShare (powerSpectrumD (o.S), lines);
        std::printf ("  inharmonic 7-partial input, output energy on its own partials: x^3 %.1f %%, D %.1f %%, S %.1f %%\n", 100 * c, 100 * d, 100 * s);
        CHECK (s > c + 0.04 && c > d + 0.04, "S reinforces the input's partials (least new IMD), D adds the most (S %.2f > x^3 %.2f > D %.2f)", s, c, d);
    }

    // (c) tone + noise: harmonic lattice energy vs everything else, input SNR 0 dB
    {
        Vec x;
        std::set<int> lines;
        partialSet (true, x, lines);
        const Vec nzb = upsampledNoise (len, 1.0, 5);
        const float sc = float (rms (x) / rms (nzb));
        for (int i = 0; i < len; ++i)
            x[std::size_t (i)] += sc * nzb[std::size_t (i)];
        std::set<int> lattice;
        for (int m = 1; m * 150 < N / 2 - 8; ++m)
            lattice.insert (m * 150);
        auto snr = [&] (const std::vector<double>& y) { const double sh = lineShare (powerSpectrumD (y), lattice); return 10 * std::log10 (sh / (1 - sh)); };
        std::vector<double> xin (static_cast<std::size_t> (N));
        for (int i = 0; i < N; ++i)
            xin[std::size_t (i)] = x[std::size_t (reach + 4 + i)];
        const auto o = runOperator (x, x, x, tab, k, reach + 4, N);
        const double si = snr (xin), sc3 = snr (o.C), sd = snr (o.D), ss = snr (o.S);
        std::printf ("  harmonic tone + noise (0 dB): lattice SNR input %+.1f, x^3 %+.1f, D %+.1f, S %+.1f dB\n", si, sc3, sd, ss);
        CHECK (ss > sc3 + 2.0, "S improves the tone/noise SNR over x^3 (%+.1f vs %+.1f dB)", ss, sc3);
        CHECK (sd < sc3, "honest: D is WORSE than x^3 in a simultaneous tone + noise mix (%+.1f vs %+.1f dB)", sd, sc3);
    }
}

//==============================================================================
// V4: level law, calibration, ceiling

void testV4()
{
    std::printf ("\n[V4] Level law and calibration (48 kHz, Self, Mix 100 %%, chord unless noted)\n");
    const double fs = 48000.0;
    const std::size_t n = std::size_t (fs * 1.5), skip = std::size_t (fs * 0.5);
    double at18[3] {};
    for (int li = 0; li < 3; ++li)
    {
        const float law = float (li + 1);
        double w[4];
        const double lv[4] = { -60.0, -40.0, -30.0, -18.0 };
        for (int j = 0; j < 4; ++j)
            w[j] = db (rms (wetOf (chord (n, fs, std::pow (10.0, lv[j] / 20)), fs, { { params::law, law }, { params::resonance, 0.0f } }), skip));
        const double slope = (w[2] - w[0]) / 30.0;
        at18[li] = w[3];
        std::printf ("  Law %.0f: -60 -> %+.1f, -40 -> %+.1f, -30 -> %+.1f, -18 -> %+.1f dBFS   (slope %.3f dB/dB)\n", law, w[0], w[1], w[2], w[3], slope);
        CHECK (std::abs (slope - law) < 0.05, "Law %.0f: wet ~ A^%.0f (slope %.3f)", law, law, slope);
        if (li == 0)
            CHECK (std::abs (w[0] + 60.0) < 1.0, "Law 1: a -60 dBFS input gives a %.1f dBFS wet (raw cube: ~-144)", w[0]);
    }
    CHECK (std::abs (at18[1] - at18[0]) < 1.0 && std::abs (at18[2] - at18[0]) < 1.0, "all laws agree at -18 dBFS (%.1f / %.1f / %.1f)", at18[0], at18[1], at18[2]);

    for (float res : { 0.0f, 100.0f })
    {
        const double c = db (rms (wetOf (chord (n, fs, 0.125893), fs, { { params::resonance, res } }), skip) / 0.125893);
        const double z = db (rms (wetOf (noise (n, 0.125893, 9), fs, { { params::resonance, res } }), skip) / 0.125893);
        std::printf ("  Resonance %3.0f %%: chord wet/in %+.2f dB, white noise wet/in %+.2f dB\n", res, c, z);
        CHECK (std::abs (c) < 0.5, "calibrated: chord wet == input level (%+.2f dB)", c);
        CHECK (z < (res > 50 ? -14.0 : -6.0), "noise %.1f dB below tonal material", -z);
    }

    // Ceiling: +12 dBFS square-ish input, Law 3 and Law 1, wet never exceeds the +6 dBFS soft ceiling (+ filter ripple).
    double worst = 0.0;
    for (float law : { 1.0f, 3.0f })
    {
        Vec in (n);
        for (std::size_t i = 0; i < n; ++i)
            in[i] = float (4.0 * std::tanh (8.0 * std::sin (2 * kPi * 330.0 * double (i) / fs)) * (i % 9000 < 4500 ? 1.0 : 0.05));
        const Vec w = wetOf (in, fs, { { params::law, law }, { params::resonance, 50.0f } });
        worst = std::max (worst, peakAbs (w));
        CHECK (allFinite (w), "finite under +12 dBFS input");
    }
    // The op-rate limiter output is <= 2.0 (+6 dBFS) by construction; the decimator's Gibbs ripple on hard-limited
    // material and the 10 Hz DC blocker on a 5 Hz gate add the rest. Bound stated in the report: < +9.5 dBFS.
    std::printf ("  +12 dBFS gated square, Law 1 / 3: wet peak %.3f (%.1f dBFS; op-rate ceiling 2.0 = +6 dBFS)\n", worst, db (worst));
    CHECK (worst < 3.0, "loud input stays bounded (%.3f < 3.0 = +9.5 dBFS)", worst);

    const Vec silent = wetOf (Vec (n, 0.0f), fs, { { params::law, 1.0f } });
    CHECK (peakAbs (silent) == 0.0, "digital silence in -> exact silence out (no floor noise)");
}

//==============================================================================
// V5: aliasing

void testV5()
{
    std::printf ("\n[V5] Aliasing of the triple product\n");
    const auto hb = dsp::HalfbandDesign::kaiser (16, 90.0);
    double ripple = 0.0, stop = 0.0;
    for (double f = 0.0; f <= 0.2; f += 0.0005)
        ripple = std::max (ripple, std::abs (db (hb.magnitude (f))));
    for (double f = 0.296; f <= 0.5; f += 0.0005)
        stop = std::max (stop, hb.magnitude (f));
    std::printf ("  half-band (63 taps, delay 31 @2x): passband 0..0.200 fs2x ripple %.4f dB, at 20 kHz/96k %.3f dB, stopband >= 0.296 fs2x %.1f dB\n",
                 ripple, db (hb.magnitude (20000.0 / 96000.0)), db (stop));
    CHECK (ripple < 0.001 && db (stop) < -89.0, "half-band: flat passband, >= 89 dB stopband");

    // 9 kHz + 11 kHz (bin-exact) at -12 dBFS each: products reach 33 kHz; at 1x they fold to 15 / 17 / 19 kHz.
    for (double fs : { 48000.0, 44100.0 })
    {
        const std::size_t N = 1 << 15;
        const double binHz = fs / N;
        const int b1 = int (std::lround (9000.0 / binHz)), b2 = int (std::lround (11000.0 / binHz));
        Vec in (N + 16384);
        for (std::size_t i = 0; i < in.size(); ++i)
            in[i] = float (0.25 * (std::sin (2 * kPi * b1 * double (i) / N) + std::sin (2 * kPi * b2 * double (i) / N)));
        std::set<int> lines;
        for (int a = -3; a <= 3; ++a)
            for (int b = -3; b <= 3; ++b)
                if ((std::abs (a) + std::abs (b)) % 2 == 1 && std::abs (a) + std::abs (b) <= 3)
                    lines.insert (std::abs (a * b1 + b * b2));
        for (int os : { 1, 2 })
        {
            for (float res : { 0.0f, 100.0f })
            {
                const Vec w = wetOf (in, fs, { { params::law, 3.0f }, { params::resonance, res } }, os);
                const auto p = powerSpectrum (w, 16384, N);
                double peak = 0.0, worst = 0.0;
                const int lim = int (19000.0 / binHz);
                for (int i = 4; i < int (N / 2); ++i)
                {
                    peak = std::max (peak, p[std::size_t (i)]);
                    bool on = false;
                    for (int l : lines)
                        on = on || std::abs (i - l) <= 6;
                    if (! on && i < lim)
                        worst = std::max (worst, p[std::size_t (i)]);
                }
                const double a = 10 * std::log10 (worst / peak);
                std::printf ("  %.1f kHz, %dx, Resonance %3.0f %%: worst non-harmonic line below 19 kHz %.1f dB re. peak\n", fs / 1000, os, res, a);
                if (os == 2)
                    CHECK (a < -85.0, "2x: no audible fold-back (%.1f dB)", a);
                else
                    CHECK (a > -40.0, "1x would alias audibly (%.1f dB): oversampling is required", a);
            }
        }
        // Law 1 (level-normalised): the gain must not modulate the wet. x^2 has components near Nyquist whose sampled
        // beats an asymmetric detector demodulates (measured -54 dB sidebands before the linear pre-smoothing stage).
        const Vec w = wetOf (in, fs, { { params::law, 1.0f } }, 2);
        const auto p = powerSpectrum (w, 16384, N);
        double peak = 0.0, worst = 0.0;
        for (int i = 4; i < int (N / 2); ++i)
        {
            peak = std::max (peak, p[std::size_t (i)]);
            bool on = false;
            for (int l : lines)
                on = on || std::abs (i - l) <= 6;
            if (! on && i < int (19000.0 / binHz))
                worst = std::max (worst, p[std::size_t (i)]);
        }
        const double am = 10 * std::log10 (worst / peak);
        std::printf ("  %.1f kHz, 2x, Law 1: strongest non-cubic line below 19 kHz %.1f dB re. peak (level-detector modulation)\n", fs / 1000, am);
        CHECK (am < -85.0, "Law 1: no gain-modulation sidebands (%.1f dB)", am);
    }
}

//==============================================================================
// V6: latency

void testV6()
{
    std::printf ("\n[V6] Latency\n");
    for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        TriadicEngine e;
        e.prepare (fs);
        const double ms = 1000.0 * e.latencySamples() / fs;
        std::printf ("  %6.1f kHz: %dx, lag step %d, window +-%d op samples (%.2f ms), latency %d samples = %.2f ms\n", fs / 1000,
                     e.oversampling(), e.lagStepSamples(), e.windowSamples(), 1000.0 * e.windowSamples() / e.operatorRate(), e.latencySamples(), ms);
        CHECK (ms < 5.0 && ms > 2.0, "latency %.2f ms < 5 ms", ms);
    }

    // Wet centroid of a symmetric burst == reported latency (Law 3: no level normalisation; centroid of |wet|^2).
    const double fs = 48000.0;
    const int N = 20000;
    const double t0 = 6000.0, sg = 300.0;
    Vec in (static_cast<std::size_t> (N));
    for (int i = 0; i < N; ++i)
        in[std::size_t (i)] = float (0.5 * std::exp (-0.5 * std::pow ((i - t0) / sg, 2)) * std::sin (2 * kPi * 3000 * (i - t0) / fs));
    double worst = 0.0;
    for (int os : { 1, 2 })
        for (float morph : { 0.0f, 100.0f })
            for (float res : { 0.0f, 100.0f })
            {
                TriadicEngine e;
                setAll (e, { { params::mix, 100 }, { params::law, 3 }, { params::resonance, res }, { params::morph, morph }, { params::lowCutHz, 20 } });
                e.prepare (fs, os);
                Vec L = in, R = in;
                render (e, L, &R, nullptr, nullptr, {}, fixedBlocks (256));
                double m0 = 0, m1 = 0;
                for (int i = 0; i < N; ++i)
                {
                    const double p = double (L[std::size_t (i)]) * L[std::size_t (i)];
                    m0 += p;
                    m1 += p * i;
                }
                worst = std::max (worst, std::abs (m1 / m0 - t0 - e.latencySamples()));
            }
    std::printf ("  wet energy centroid - input centroid - latency: max %.3f samples (1x/2x, morph 0/100, Resonance 0/100)\n", worst);
    CHECK (worst < 0.1, "wet is centred on the reported latency (%.3f samples)", worst);

    // Mix 0 == input delayed by exactly latency, bit for bit, while every other parameter is automated.
    TriadicEngine e;
    setAll (e, { { params::mix, 0.0f } });
    e.prepare (fs);
    const int lat = e.latencySamples();
    const std::size_t n = 48000;
    Vec L = noise (n, 0.3, 1), R = noise (n, 0.3, 2), sL = noise (n, 0.2, 3);
    const Vec L0 = L, R0 = R;
    std::vector<Event> ev;
    std::mt19937 rng (4);
    for (long t = 100; t < long (n); t += 1500)
        for (int idx : { int (params::mode), int (params::morph), int (params::resonance), int (params::law), int (params::lowCutHz), int (params::width) })
            ev.push_back ({ t, idx, params::spec (idx).minValue + float (rng() % 1000) / 1000.0f * (params::spec (idx).maxValue - params::spec (idx).minValue) });
    render (e, L, &R, &sL, &sL, ev, randomBlocks (5));
    bool exact = true;
    for (std::size_t i = 0; i < n; ++i)
    {
        const float wantL = i >= std::size_t (lat) ? L0[i - std::size_t (lat)] : 0.0f;
        const float wantR = i >= std::size_t (lat) ? R0[i - std::size_t (lat)] : 0.0f;
        exact = exact && L[i] == wantL && R[i] == wantR;
    }
    CHECK (exact, "Mix 0 %%: output == input delayed by %d samples, bit-exact, under automation", lat);
    CHECK (e.latencySamples() == lat, "latency never changes with parameters");
}

//==============================================================================
// V7: block-size invariance

Vec runScenario (BlockGen blocks, bool mono, bool withSide)
{
    const double fs = 48000.0;
    const std::size_t n = std::size_t (fs * 0.8);
    TriadicEngine e;
    setAll (e, { { params::mix, 60.0f }, { params::mode, 1.0f } });
    e.prepare (fs);
    Vec L = chord (n, fs, 0.2), R = noise (n, 0.05, 21);
    for (std::size_t i = 0; i < n; ++i)
        R[i] += L[i];
    Vec sL (n, 0.0f), sR (n, 0.0f);
    for (std::size_t i = std::size_t (fs * 0.2); i < n; ++i) // the sidechain appears at 0.2 s (latch + fade)
    {
        const double t = double (i) / fs;
        const double env = std::exp (-std::fmod (t, 0.125) / 0.02);
        sL[i] = float (0.3 * env * std::sin (2 * kPi * 90 * t));
        sR[i] = float (0.3 * env * std::sin (2 * kPi * 91 * t));
    }
    std::vector<Event> ev = {
        { 3000, params::morph, 60.0f },  { 7000, params::resonance, 90.0f }, { 9000, params::law, 2.2f },
        { 12000, params::lowCutHz, 600.0f }, { 15000, params::mode, 2.0f }, { 17000, params::width, 30.0f },
        { 20000, params::bypass, 1.0f }, { 21500, params::bypass, 0.0f }, { 23000, -1, 1.0f }, { 24000, -1, 0.0f },
        { 26000, params::mix, 100.0f }, { 28000, params::outputDb, -6.0f }, { 30000, params::mode, 0.0f },
        { 33000, params::morph, 0.0f },
    };
    render (e, L, mono ? nullptr : &R, withSide ? &sL : nullptr, withSide ? &sR : nullptr, ev, blocks);
    if (! mono)
        L.insert (L.end(), R.begin(), R.end());
    return L;
}

void testV7()
{
    std::printf ("\n[V7] Block-size invariance\n");
    for (int mono = 0; mono < 2; ++mono)
        for (int side = 0; side < 2; ++side)
        {
            const Vec ref = runScenario (fixedBlocks (64), mono, side);
            bool same = true;
            for (int b : { 1, 3, 512 })
                same = same && sameBits (ref, runScenario (fixedBlocks (b), mono, side));
            same = same && sameBits (ref, runScenario (randomBlocks (99), mono, side));
            CHECK (same, "%s%s: bit-identical for blocks 1 / 3 / 64 / 512 / random with 14 automation events",
                   mono ? "mono" : "stereo", side ? " + sidechain" : "");
        }
}

//==============================================================================
// V8: bypass, output gain, width

void testV8()
{
    std::printf ("\n[V8] Bypass, Output, Width\n");
    const double fs = 48000.0;
    const std::size_t n = 24000;
    const Vec inL = chord (n, fs, 0.2), inR = noise (n, 0.1, 31);

    auto run = [&] (std::vector<Event> ev, float outDb, Vec& L, Vec& R)
    {
        TriadicEngine e;
        setAll (e, { { params::mix, 70.0f }, { params::outputDb, outDb } });
        e.prepare (fs);
        L = inL;
        R = inR;
        render (e, L, &R, nullptr, nullptr, ev, fixedBlocks (128));
        return e.latencySamples();
    };
    Vec refL, refR;
    const int lat = run ({}, -6.0f, refL, refR);
    const int fade = int (std::lround (params::kBypassFadeMs * 1e-3 * fs));
    for (int host = 0; host < 2; ++host)
    {
        Vec L, R;
        const long t = 6000;
        run ({ { t, host ? -1 : int (params::bypass), 1.0f } }, -6.0f, L, R);
        double err = 0.0;
        bool exact = true;
        for (std::size_t i = std::size_t (t); i < n; ++i)
        {
            const double b = std::min (1.0, double (i - std::size_t (t) + 1) / fade);
            const float dL = i >= std::size_t (lat) ? inL[i - std::size_t (lat)] : 0.0f;
            const float dR = i >= std::size_t (lat) ? inR[i - std::size_t (lat)] : 0.0f;
            if (b < 1.0)
                err = std::max ({ err, std::abs (L[i] - (refL[i] + b * (dL - refL[i]))), std::abs (R[i] - (refR[i] + b * (dR - refR[i]))) });
            else if (i >= std::size_t (t + fade + 2)) // float ramp may reach 1.0 one sample after the ideal index
                exact = exact && L[i] == dL && R[i] == dR;
        }
        std::printf ("  %s bypass: 20 ms linear crossfade (max error %.1e), then bit-exact latency-aligned dry\n", host ? "host" : "parameter", err);
        CHECK (err < 1e-5 && exact, "%s bypass crossfade + bit-exact settled bypass", host ? "host" : "parameter");
    }

    // Output gain: Mix 0, Output -12 dB -> exactly the delayed dry x 10^(-12/20).
    {
        TriadicEngine e;
        setAll (e, { { params::mix, 0.0f }, { params::outputDb, -12.0f } });
        e.prepare (fs);
        Vec L = inL, R = inR;
        render (e, L, &R, nullptr, nullptr, {}, fixedBlocks (100));
        double worst = 0.0;
        for (std::size_t i = std::size_t (e.latencySamples()) + 10; i < n; ++i)
            if (std::abs (inL[i - std::size_t (e.latencySamples())]) > 1e-3f)
                worst = std::max (worst, std::abs (db (L[i] / inL[i - std::size_t (e.latencySamples())]) + 12.0));
        CHECK (worst < 1e-5, "Output -12 dB within %.1e dB", worst);
    }
    // Width 0: wet is mono even for a wide input.
    {
        TriadicEngine e;
        setAll (e, { { params::mix, 100.0f }, { params::width, 0.0f } });
        e.prepare (fs);
        Vec L = inL, R = inR;
        render (e, L, &R, nullptr, nullptr, {}, fixedBlocks (100));
        double d = 0.0;
        for (std::size_t i = 0; i < n; ++i)
            d = std::max (d, double (std::abs (L[i] - R[i])));
        CHECK (d < 1e-7 && rms (L) > 1e-3, "Width 0 %%: wet L == R (max diff %.1e)", d);
    }
}

//==============================================================================
// V9: sidechain

struct SideRun
{
    Vec L, R;
    TriadicEngine::TelemetryRing* ring = nullptr;
    bool latched = false;
    int effective = 0;
};

SideRun sideRun (float mode, const Vec& L0, const Vec& R0, const Vec* sL, const Vec* sR, float mix = 100.0f,
                 std::vector<Event> ev = {}, int block = 256)
{
    SideRun r;
    TriadicEngine e;
    setAll (e, { { params::mix, mix }, { params::mode, mode } });
    e.prepare (48000.0);
    r.L = L0;
    r.R = R0;
    render (e, r.L, &r.R, sL, sR, ev, fixedBlocks (block));
    r.latched = e.sidechainActive();
    r.effective = e.effectiveMode();
    return r;
}

void testV9()
{
    std::printf ("\n[V9] Sidechain (auxiliary bus)\n");
    const double fs = 48000.0;
    const std::size_t n = std::size_t (fs * 2.0);
    const Vec L0 = chord (n, fs, 0.15), R0 = chord (n, fs, 0.15, true, 8);
    const Vec zeros (n, 0.0f);

    const auto self = sideRun (0, L0, R0, nullptr, nullptr);
    for (float mode : { 1.0f, 2.0f })
    {
        const auto none = sideRun (mode, L0, R0, nullptr, nullptr);
        const auto silent = sideRun (mode, L0, R0, &zeros, &zeros);
        CHECK (sameBits (none.L, self.L) && sameBits (none.R, self.R) && ! none.latched,
               "%s without a sidechain == Self, bit-identical (graceful fallback)", params::kModeNames[int (mode)]);
        CHECK (sameBits (silent.L, self.L) && ! silent.latched, "%s with a connected but silent sidechain == Self (never latched)",
               params::kModeNames[int (mode)]);
    }

    // Drum-like sidechain: 8 Hz noise bursts (20 ms decay) starting at 0.5 s.
    Vec dL (n, 0.0f), dR (n, 0.0f);
    {
        std::mt19937 rng (77);
        std::normal_distribution<float> g (0.0f, 1.0f);
        for (std::size_t i = std::size_t (0.5 * fs); i < n; ++i)
        {
            const double t = double (i) / fs;
            const float env = float (0.4 * std::exp (-std::fmod (t, 0.125) / 0.02));
            dL[i] = env * g (rng);
            dR[i] = env * g (rng);
        }
    }
    const auto ghost = sideRun (1, L0, R0, &dL, &dR);
    CHECK (ghost.latched && ghost.effective == params::ghost, "sidechain latched on its first signal, Ghost active");

    // Rhythmic contrast: wet RMS in the first 25 ms of each 125 ms beat vs the last 50 ms (after 1 s).
    auto contrast = [&] (const Vec& w)
    {
        double on = 0.0, off = 0.0;
        long nOn = 0, nOff = 0;
        // the wet is delayed by the latency: align the beat grid
        TriadicEngine probe;
        probe.prepare (fs);
        const std::size_t lat = std::size_t (probe.latencySamples());
        for (std::size_t i = std::size_t (fs); i + lat < n; ++i)
        {
            const double ph = std::fmod (double (i) / fs, 0.125);
            const double v = double (w[i + lat]) * w[i + lat];
            if (ph < 0.025)
                on += v, ++nOn;
            else if (ph > 0.075)
                off += v, ++nOff;
        }
        return 10 * std::log10 ((on / nOn) / (off / nOff + 1e-30));
    };
    const double cGhost = contrast (ghost.L), cSelf = contrast (self.L);
    std::printf ("  8 Hz drum sidechain on a sustained chord: wet on-beat / off-beat contrast Ghost %+.1f dB, Self %+.1f dB\n", cGhost, cSelf);
    CHECK (cGhost > 15.0 && std::abs (cSelf) < 2.0, "Ghost re-voices the chord rhythmically (%+.1f dB), Self does not (%+.1f dB)", cGhost, cSelf);

    // Gate: the sidechain stops (after latching) -> Ghost wet decays to silence.
    {
        Vec gL = dL, gR = dR;
        for (std::size_t i = std::size_t (1.0 * fs); i < n; ++i)
            gL[i] = gR[i] = 0.0f;
        const auto gated = sideRun (1, L0, R0, &gL, &gR);
        const double tail = rms (gated.L, std::size_t (1.6 * fs));
        std::printf ("  sidechain stops at 1.0 s: Ghost wet RMS after 1.6 s = %.1f dBFS (main chord -16.5 dBFS)\n", db (tail));
        CHECK (tail < 1e-5, "cross modes are gated by the sidechain (%.1f dBFS)", db (tail));
    }

    // Level independence: the same drum at -6 dB and -30 dB (both above the -50 dBFS gate) -> same Ghost wet.
    {
        Vec qL = dL, qR = dR;
        for (std::size_t i = 0; i < n; ++i)
            qL[i] *= 0.0631f, qR[i] *= 0.0631f; // -24 dB
        const auto quiet = sideRun (1, L0, R0, &qL, &qR);
        const double a = db (rms (ghost.L, std::size_t (fs))), b = db (rms (quiet.L, std::size_t (fs)));
        std::printf ("  sidechain level -24 dB: Ghost wet %.2f vs %.2f dBFS\n", b, a);
        CHECK (std::abs (a - b) < 1.5, "cross-synthesis level follows the main, not the sidechain (%.2f dB)", a - b);
    }

    // Mono sidechain == stereo sidechain with L = R.
    {
        const auto mono = sideRun (2, L0, R0, &dL, nullptr);
        const auto both = sideRun (2, L0, R0, &dL, &dL);
        CHECK (sameBits (mono.L, both.L) && sameBits (mono.R, both.R), "mono sidechain feeds both sides");
    }

    // Clickless routing change: the wet's sample-to-sample step around the latch is no larger than in steady state.
    {
        TriadicEngine probe;
        probe.prepare (fs);
        const std::size_t lat = std::size_t (probe.latencySamples()), sw = std::size_t (0.5 * fs) + lat;
        double before = 0.0, around = 0.0;
        for (std::size_t i = sw - 4800; i < sw - 10; ++i)
            before = std::max (before, double (std::abs (ghost.L[i] - ghost.L[i - 1])));
        for (std::size_t i = sw - 10; i < sw + 1200; ++i)
            around = std::max (around, double (std::abs (ghost.L[i] - ghost.L[i - 1])));
        std::printf ("  Self -> Ghost on latch: max |wet step| %.4f around the switch vs %.4f before\n", around, before);
        CHECK (around < 1.5 * before, "routing change is clickless (10 ms fade out / in)");
    }

    // Non-finite sidechain samples never poison the operator.
    {
        Vec bad = dL;
        for (std::size_t i = std::size_t (0.7 * fs); i < std::size_t (0.7 * fs) + 64; ++i)
            bad[i] = (i & 1) ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
        const auto r = sideRun (1, L0, R0, &bad, &bad);
        CHECK (allFinite (r.L) && allFinite (r.R), "NaN / Inf in the sidechain: output stays finite");
    }
}

//==============================================================================
// V10: telemetry

void testV10()
{
    std::printf ("\n[V10] Telemetry\n");
    const double fs = 48000.0;
    const std::size_t n = std::size_t (fs);

    auto drain = [] (TriadicEngine& e, std::vector<TriadicTelemetryFrame>& out)
    {
        TriadicTelemetryFrame f;
        while (e.telemetry().tryPop (f))
            out.push_back (f);
    };

    // cadence + ranges with random blocks (drained often so the ring never overflows)
    {
        TriadicEngine e;
        setAll (e, { { params::mix, 50.0f }, { params::mode, 1.0f } });
        e.prepare (fs);
        Vec L = chord (n, fs, 0.2), R = L;
        std::vector<TriadicTelemetryFrame> frames;
        auto blocks = randomBlocks (17, 900);
        std::size_t pos = 0;
        while (pos < n)
        {
            const int b = int (std::min<std::size_t> (std::size_t (blocks()), n - pos));
            e.process (L.data() + pos, R.data() + pos, nullptr, nullptr, b);
            pos += std::size_t (b);
            drain (e, frames);
        }
        bool mono = true, ranges = true;
        for (std::size_t i = 0; i < frames.size(); ++i)
        {
            const auto& f = frames[i];
            mono = mono && f.sequence == i + 1;
            for (std::size_t b = 0; b < kBands; ++b)
                ranges = ranges && f.inputBands[b] >= 0 && f.inputBands[b] <= 1 && f.wetBands[b] >= 0 && f.wetBands[b] <= 1
                         && f.phantomBands[b] >= 0 && f.phantomBands[b] <= 1;
            ranges = ranges && f.triadRatio >= 0 && f.triadRatio <= 1 && f.triadResonance >= 0 && f.triadResonance <= 1
                     && f.limiter >= 0 && f.limiter <= 1 && std::isfinite (f.normGainDb);
        }
        CHECK (frames.size() == n / kFrameSamples && mono, "one frame per 256 samples (%zu), monotonic sequence", frames.size());
        CHECK (ranges, "band levels, phantom shares, triad ratio, limiter all within 0..1");
        const auto& last = frames.back();
        CHECK (last.sidechainFallback == 1 && last.sidechainActive == 0 && last.effectiveMode == 0.0f && last.mode == 1.0f,
               "Ghost without a sidechain reports the fallback (effective mode Self)");
        CHECK (last.latencySamples == float (e.latencySamples()) && last.oversampling == 2.0f && std::abs (last.windowMs - 3.28f) < 0.01f,
               "latency %.0f, oversampling %.0f, window %.2f ms", last.latencySamples, last.oversampling, last.windowMs);
        CHECK (last.alpha1 == 1.0f && last.alpha2 == 2.0f && last.alpha3 == 3.0f, "slopes 1 : 2 : 3 at Morph 0 %%");
    }
    // slopes at Morph 100, sidechain flags, bands, triad resonance
    {
        TriadicEngine e;
        setAll (e, { { params::mix, 100.0f }, { params::morph, 100.0f }, { params::mode, 2.0f } });
        e.prepare (fs);
        Vec L (n), R (n), sL = noise (n, 0.1, 5);
        for (std::size_t i = 0; i < n; ++i)
            L[i] = R[i] = float (0.3 * std::sin (2 * kPi * 1000.0 * double (i) / fs));
        std::vector<TriadicTelemetryFrame> frames;
        for (std::size_t pos = 0; pos < n; pos += 480)
        {
            e.process (L.data() + pos, R.data() + pos, sL.data() + pos, sL.data() + pos, int (std::min<std::size_t> (480, n - pos)));
            drain (e, frames);
        }
        const auto& f = frames.back();
        CHECK (std::abs (f.alpha2 - 1.618034f) < 1e-5f && std::abs (f.alpha3 - 2.618034f) < 1e-5f, "slopes 1 : phi : phi^2 at Morph 100 %%");
        CHECK (f.sidechainActive == 1 && f.sidechainConnected == 1 && f.sidechainFallback == 0 && f.effectiveMode == 2.0f,
               "sidechain connected + latched, Imprint active");
        std::size_t best = 0;
        for (std::size_t b = 0; b < kBands; ++b)
            if (f.inputBands[b] > f.inputBands[best])
                best = b;
        const double lo = kBandLowHz * std::pow (double (kBandHighHz) / kBandLowHz, double (best) / kBands);
        const double hi = kBandLowHz * std::pow (double (kBandHighHz) / kBandLowHz, double (best + 1) / kBands);
        std::printf ("  1 kHz sine at -10.5 dBFS: loudest input band %zu (%.0f-%.0f Hz) at %.1f dBFS\n", best, lo, hi, f.inputBands[best] * 96.0 - 96.0);
        CHECK (lo <= 1000.0 && hi > 1000.0 && std::abs (f.inputBands[best] * 96.0 - 96.0 + 13.5) < 1.5, "input band of a 1 kHz sine (-13.5 dBFS band RMS +- 1.5 dB)");
    }
    {
        auto triad = [&] (const Vec& x)
        {
            TriadicEngine e;
            setAll (e, { { params::mix, 100.0f } });
            e.prepare (fs);
            Vec L = x, R = x;
            render (e, L, &R, nullptr, nullptr, {}, fixedBlocks (256));
            TriadicTelemetryFrame f, last;
            while (e.telemetry().tryPop (f))
                last = f;
            return last.triadResonance;
        };
        const float tc = triad (chord (n, fs, 0.2)), tn = triad (noise (n, 0.2, 8));
        std::printf ("  triadResonance: chord %.3f, white noise %.3f\n", tc, tn);
        CHECK (tc > tn + 0.4f && tn < 0.15f, "triad resonance separates tonal triads from noise");
    }
    // consumer
    {
        TriadicTelemetryConsumer::Ring ringBuf;
        TriadicTelemetryConsumer c;
        MeteringSnapshot m;
        TriadicTelemetryFrame f;
        f.inputBands.fill (0.8f);
        f.inputPeak = 0.2f;
        f.sequence = 1;
        ringBuf.tryPush (f);
        f.inputPeak = 0.7f;
        f.sequence = 2;
        ringBuf.tryPush (f);
        f.inputPeak = 0.1f;
        f.sequence = 3;
        ringBuf.tryPush (f);
        m.outputPeakL.store (0.5f);
        const int got = c.tick (ringBuf, &m, 10.0);
        CHECK (got == 3 && c.getView().frame.inputPeak == 0.7f && c.getView().frame.sequence == 3 && c.getView().live,
               "consumer: drains all, newest values, max-accumulated peaks");
        CHECK (c.getView().outputPeakL == 0.5f && m.outputPeakL.load() == 0.0f, "consumer exchanges MeteringSnapshot peaks with 0");
        c.tick (ringBuf, &m, 10.3);
        CHECK (! c.getView().live && c.getView().frame.inputPeak == 0.0f && c.getView().frame.inputBands[0] < 0.8f,
               "live timeout after 250 ms: peaks 0, bands fade");
        ringBuf.tryPush (f);
        c.discardPending (ringBuf);
        CHECK (! ringBuf.tryPop (f) && c.getView().frame.inputBands[3] == 0.0f, "discardPending drops queued frames and clears bands");
    }
}

//==============================================================================
// V11: parameter contract

void testV11()
{
    std::printf ("\n[V11] Parameter contract\n");
    std::set<std::string> ids;
    bool hostIds = true, defaults = true;
    for (int i = 0; i < params::count; ++i)
    {
        const auto& s = params::spec (i);
        hostIds = hostIds && s.hostId == std::uint32_t (i + 1);
        ids.insert (s.id);
        defaults = defaults && params::legalise (i, s.defaultValue) == s.defaultValue;
    }
    CHECK (hostIds && ids.size() == std::size_t (params::count) && params::count == 9, "HostID == index + 1 (1..9), unique IDs");
    CHECK (defaults, "defaults are legal values");
    CHECK (std::string (params::spec (params::bypass).id) == "bypass" && params::spec (params::bypass).interval == 1.0f, "bypass last, stepped");
    CHECK (std::string (params::spec (params::outputDb).id) == "output_db", "output_db (OutputGain category)");

    struct Case { int idx; const char* text; float want; };
    const Case cases[] = {
        { params::mode, "Ghost", 1.0f }, { params::mode, "imprint", 2.0f }, { params::mode, "1.4", 1.0f }, { params::mode, "7", 2.0f },
        { params::morph, "golden", 100.0f }, { params::morph, "1:2:3", 0.0f }, { params::morph, "40 %", 40.0f },
        { params::law, "cubic", 3.0f }, { params::law, "Linear", 1.0f }, { params::law, "2.5", 2.5f },
        { params::lowCutHz, "1.2 kHz", 1200.0f }, { params::lowCutHz, "120 Hz", 120.0f }, { params::lowCutHz, "5", 20.0f },
        { params::outputDb, "-6 dB", -6.0f }, { params::bypass, "On", 1.0f }, { params::bypass, "off", 0.0f },
    };
    bool ok = true;
    for (const auto& c : cases)
    {
        float v = -999.0f;
        ok = ok && params::parseValue (c.idx, c.text, v) && v == c.want;
        if (v != c.want)
            std::printf ("    parse %s '%s' -> %g (want %g)\n", params::spec (c.idx).id, c.text, double (v), double (c.want));
    }
    CHECK (ok, "typed text parses (mode names, golden, cubic, kHz, clamp, snap)");
    CHECK (params::formatValue (params::mode, 2.0f) == "Imprint" && params::formatValue (params::lowCutHz, 1200.0f) == "1.20 kHz"
               && params::formatValue (params::lowCutHz, 120.0f) == "120 Hz" && params::formatValue (params::law, 1.0f) == "1.00"
               && params::formatValue (params::morph, 35.0f) == "35%",
           "display text");
    float garbage = 0.0f;
    CHECK (! params::parseValue (params::mix, "abc", garbage), "unreadable text rejected");
    const double sk = params::skewFactor (params::spec (params::lowCutHz));
    const double mid = 20.0 + std::pow (0.5, 1.0 / sk) * 1980.0;
    CHECK (std::abs (mid - 200.0) < 0.01, "Low Cut skew centre 200 Hz at mid travel (skew %.4f)", sk);
    CHECK (params::legalise (params::morph, std::numeric_limits<float>::quiet_NaN()) == 0.0f, "NaN -> default");
}

//==============================================================================
// V12: real time

void testV12()
{
    std::printf ("\n[V12] Real-time rules\n");
    const double fs = 48000.0;
    {
        TriadicEngine e;
        e.prepare (fs);
        const int B = 256;
        Vec L = noise (B, 0.2, 1), R = noise (B, 0.2, 2), sL = noise (B, 0.2, 3);
        std::mt19937 rng (2);
        gAudioAllocs = 0;
        tCountAllocs = true;
        for (int b = 0; b < 2000; ++b)
        {
            const int idx = int (rng() % unsigned (params::count));
            e.setParameter (idx, params::spec (idx).minValue + float (rng() % 1000) / 1000.0f * (params::spec (idx).maxValue - params::spec (idx).minValue));
            e.setHostBypassed ((b % 97) == 0);
            e.process (L.data(), R.data(), (b & 1) ? sL.data() : nullptr, sL.data(), B);
        }
        tCountAllocs = false;
        CHECK (gAudioAllocs.load() == 0, "0 allocations in 2000 automated process() calls (%ld)", gAudioAllocs.load());
    }
    {
        TriadicEngine e;
        Vec L = noise (512, 0.3, 4), R = L;
        const Vec ref = L;
        e.process (L.data(), R.data(), nullptr, nullptr, 512);
        CHECK (sameBits (L, ref), "unprepared engine passes audio through untouched");
    }
    bool finite = true, recovered = true;
    double worstPeak = 0.0;
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        TriadicEngine e;
        e.prepare (rate);
        const std::size_t n = std::size_t (rate * 0.6);
        Vec L (n), R (n), sL = noise (n, 2.0, 6);
        std::mt19937 rng (static_cast<unsigned> (rate));
        std::normal_distribution<float> g (0.0f, 1.0f);
        const std::size_t nanAt = std::size_t (rate * 0.2);
        for (std::size_t i = 0; i < n; ++i)
        {
            const double t = double (i) / rate;
            float v = t < 0.1 ? 1.0f : (t < 0.15 ? 100.0f * ((i & 1) ? 1.0f : -1.0f) : 3.0f * g (rng));
            if (i >= nanAt && i < nanAt + 32)
                v = (i & 2) ? std::numeric_limits<float>::quiet_NaN() : -std::numeric_limits<float>::infinity();
            L[i] = v;
            R[i] = (i % 1000 == 0) ? 1000.0f : -v;
        }
        std::vector<Event> ev;
        for (long t = 0; t < long (n); t += long (rate * 0.03))
        {
            const int idx = int (rng() % unsigned (params::count - 1));
            ev.push_back ({ t, idx, params::spec (idx).minValue + float (rng() % 1000) / 1000.0f * (params::spec (idx).maxValue - params::spec (idx).minValue) });
        }
        ev.push_back ({ long (rate * 0.3), params::mix, 100.0f });
        render (e, L, &R, &sL, nullptr, ev, randomBlocks (unsigned (rate) + 1, 2048));
        const std::size_t lat = std::size_t (e.latencySamples());
        for (std::size_t i = 0; i < n; ++i)
        {
            const bool dryNaN = i >= nanAt + lat && i < nanAt + lat + 32;
            if (! dryNaN && (! std::isfinite (L[i]) || ! std::isfinite (R[i])))
                finite = false;
        }
        const std::size_t after = nanAt + lat + 32 + std::size_t (0.01 * rate);
        for (std::size_t i = after; i < n; ++i)
            recovered = recovered && std::isfinite (L[i]) && std::isfinite (R[i]);
        worstPeak = std::max (worstPeak, peakAbs (L, after));
    }
    CHECK (finite, "extreme / non-finite input, random automation, 44.1-192 kHz: output finite (only the dry NaN passes)");
    CHECK (recovered, "NaN never poisons the operator (finite right after the dry NaN passes)");
    std::printf ("  peak output after +40 dB / NaN abuse: %.1f\n", worstPeak);
    {
        TriadicEngine e;
        e.prepare (44100.0);
        const int a = e.latencySamples();
        e.prepare (96000.0);
        const int b = e.latencySamples();
        e.prepare (48000.0);
        Vec L = chord (48000, 48000.0, 0.2), R = L;
        setAll (e, { { params::mix, 100.0f } });
        e.process (L.data(), R.data(), nullptr, nullptr, 48000);
        CHECK (a == 195 && b == 330 && e.latencySamples() == 195 && allFinite (L) && rms (L, 24000) > 0.05,
               "re-prepare 44.1 -> 96 -> 48 kHz (latency %d / %d / %d)", a, b, e.latencySamples());
    }
}

//==============================================================================
// V13: CPU

void testV13()
{
    std::printf ("\n[V13] CPU (best of 3 x 5 s, stereo, 512-sample blocks, input generation included)\n");
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (int mode : { 0, 1 })
        {
            TriadicEngine e;
            setAll (e, { { params::mix, 50.0f }, { params::mode, float (mode) }, { params::resonance, 30.0f } });
            e.prepare (rate);
            const int B = 512;
            Vec L (B), R (B), sL = noise (B, 0.1, 1);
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
                    e.process (L.data(), R.data(), mode ? sL.data() : nullptr, mode ? sL.data() : nullptr, B);
                }
                best = std::min (best, std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count());
            }
            const double pct = 100.0 * best / secs;
            std::printf ("  %5.1f kHz %s: %.2f %%\n", rate / 1000, mode ? "Ghost + stereo sidechain" : "Self                   ", pct);
            CHECK (pct < 1.0, "under 1 %% of one core (%.2f %%)", pct);
        }
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter run { argc, argv };
    if (run ("V1")) testV1();
    if (run ("V2")) testV2();
    if (run ("V3")) testV3();
    if (run ("V4")) testV4();
    if (run ("V5")) testV5();
    if (run ("V6")) testV6();
    if (run ("V7")) testV7();
    if (run ("V8")) testV8();
    if (run ("V9")) testV9();
    if (run ("V10")) testV10();
    if (run ("V11")) testV11();
    if (run ("V12")) testV12();
    if (run ("V13")) testV13();
    return sousa::test::summarise();
}

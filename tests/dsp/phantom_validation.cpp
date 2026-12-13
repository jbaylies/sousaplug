// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-007 PHANTOM TRANSIENT validation harness (framework-free). Sections:
//   P1  RealFft vs naive DFT, round trip
//   P2  ZeroLatencyConvolver == direct convolution (random kernels / partition sizes / host block sizes), zero latency
//   P3  Kernel bank: worst-case magnitude ripple (dense grid), Dirac crest, design time, 48 / 96 kHz
//   P4  Exhaustive global optimum of ±1 ripple for N <= 20 (finite-N reality check; Barker-13)
//   P5  Crest factor / RMS on Dirac, kick, snare, hat, drum loop, white & pink noise through the engine
//   P6  Coloration: dry/wet mix, L/R-decorrelated vs M/S mono sum, kernel crossfade midpoint, feedback, cascade
//   P7  Kernel swap: engine crossfade output == exact blend of the two full convolutions (no history loss)
//   P8  Engine bypass, output gain, telemetry
//   P9  Parameter contract sanity
//   P10 CPU benchmark (opt-in): direct FIR, ±1 sign-flip FIR, partitioned convolver, full stereo engine
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/phantom_validation.cpp -o phantom_validation && ./phantom_validation [P1 P2 ...]

#include "plugins/phantom_transient/dsp/phantom_engine.h"
#include "tests/dsp/dsp_test_util.h"

#include <sousa_dsp/real_fft.h>
#include <sousa_dsp/zero_latency_convolver.h>

#include <bit>
#include <chrono>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>

using namespace sousa;
using sousa::test::db;
using sousa::test::kPi;
using cd = std::complex<double>;

namespace
{

double nowSec()
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::vector<cd> spectrum (const std::vector<float>& h, std::size_t M)
{
    std::vector<cd> a (M);
    for (std::size_t k = 0; k < h.size(); ++k)
        a[k] = h[k];
    test::fft (a);
    return a;
}

struct MinMax
{
    double mx = 0.0, mn = 1e300;
    void add (double v) { mx = std::max (mx, v); mn = std::min (mn, v); }
    double pp() const { return db (mx / mn); }
};

std::vector<double> convDirect (const std::vector<float>& x, const std::vector<float>& h, std::size_t outLen)
{
    std::vector<double> y (outLen, 0.0);
    for (std::size_t n = 0; n < outLen; ++n)
    {
        double s = 0.0;
        for (std::size_t k = 0; k < h.size() && k <= n; ++k)
            if (n - k < x.size())
                s += double (h[k]) * x[n - k];
        y[n] = s;
    }
    return y;
}

std::vector<float> convFft (const std::vector<float>& x, const std::vector<float>& h)
{
    std::size_t L = x.size() + h.size() - 1, M = 1;
    while (M < L)
        M <<= 1;
    std::vector<cd> a (M), b (M);
    for (std::size_t i = 0; i < x.size(); ++i)
        a[i] = x[i];
    for (std::size_t i = 0; i < h.size(); ++i)
        b[i] = h[i];
    test::fft (a);
    test::fft (b);
    for (std::size_t i = 0; i < M; ++i)
        a[i] = std::conj (a[i] * b[i]);
    test::fft (a);
    std::vector<float> y (x.size());
    for (std::size_t i = 0; i < y.size(); ++i)
        y[i] = float (a[i].real() / double (M));
    return y;
}

// ---- test signals ---------------------------------------------------------------------------------------
void normPeak (std::vector<float>& x)
{
    float p = 0;
    for (float v : x)
        p = std::max (p, std::fabs (v));
    for (auto& v : x)
        v /= p;
}

std::vector<float> kick (double fs, std::mt19937& rng)
{
    std::vector<float> x (std::size_t (0.5 * fs));
    std::normal_distribution<double> g (0, 1);
    double ph = 0;
    for (std::size_t n = 0; n < x.size(); ++n)
    {
        const double t = double (n) / fs, f = 50 + 120 * std::exp (-t / 0.03);
        ph += 2 * kPi * f / fs;
        x[n] = float (std::sin (ph) * std::exp (-t / 0.18) + 0.25 * g (rng) * std::exp (-t / 0.003));
    }
    normPeak (x);
    return x;
}

std::vector<float> snare (double fs, std::mt19937& rng)
{
    std::vector<float> x (std::size_t (0.4 * fs));
    std::normal_distribution<double> g (0, 1);
    double hp = 0, prev = 0;
    for (std::size_t n = 0; n < x.size(); ++n)
    {
        const double t = double (n) / fs, w = g (rng);
        hp = 0.9 * (hp + w - prev);
        prev = w;
        x[n] = float (0.6 * std::sin (2 * kPi * 190 * t) * std::exp (-t / 0.06) + 0.8 * hp * std::exp (-t / 0.09)
                      + 0.6 * g (rng) * std::exp (-t / 0.002));
    }
    normPeak (x);
    return x;
}

std::vector<float> hat (double fs, std::mt19937& rng)
{
    std::vector<float> x (std::size_t (0.15 * fs));
    std::normal_distribution<double> g (0, 1);
    double hp = 0, prev = 0;
    for (std::size_t n = 0; n < x.size(); ++n)
    {
        const double t = double (n) / fs, w = g (rng);
        hp = 0.5 * (hp + w - prev);
        prev = w;
        x[n] = float (hp * std::exp (-t / 0.03));
    }
    normPeak (x);
    return x;
}

std::vector<float> click (double fs, std::mt19937& rng)
{
    // 0.5 ms noise click (digital edit click / rimshot tick / synth attack transient)
    std::vector<float> x (std::size_t (0.1 * fs), 0.0f);
    std::normal_distribution<double> g (0, 1);
    for (std::size_t n = 0; n < std::size_t (0.002 * fs); ++n)
        x[n] = float (g (rng) * std::exp (-double (n) / (0.0005 * fs)));
    normPeak (x);
    return x;
}

std::vector<float> drumLoop (double fs, std::mt19937& rng)
{
    const std::size_t step = std::size_t (fs * 60.0 / 120.0 / 4), len = step * 32 + std::size_t (fs);
    std::vector<float> x (len, 0.0f);
    auto add = [&] (const std::vector<float>& s, std::size_t at, float g) {
        for (std::size_t i = 0; i < s.size() && at + i < len; ++i)
            x[at + i] += g * s[i];
    };
    for (int i = 0; i < 32; ++i)
    {
        if (i % 8 == 0) add (kick (fs, rng), std::size_t (i) * step, 1.0f);
        if (i % 8 == 4) add (snare (fs, rng), std::size_t (i) * step, 0.8f);
        if (i % 2 == 0) add (hat (fs, rng), std::size_t (i) * step, 0.3f);
    }
    normPeak (x);
    return x;
}

std::vector<float> noise (std::size_t n, bool pink, std::mt19937& rng)
{
    std::normal_distribution<double> g (0, 1);
    std::vector<float> x (n);
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    for (auto& v : x)
    {
        const double w = g (rng);
        if (! pink)
        {
            v = float (w);
            continue;
        }
        b0 = 0.99886 * b0 + w * 0.0555179;
        b1 = 0.99332 * b1 + w * 0.0750759;
        b2 = 0.96900 * b2 + w * 0.1538520;
        b3 = 0.86650 * b3 + w * 0.3104856;
        b4 = 0.55000 * b4 + w * 0.5329522;
        b5 = -0.7616 * b5 - w * 0.0168980;
        v = float (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362);
        b6 = w * 0.115926;
    }
    normPeak (x);
    return x;
}

phantom::KernelSpec specFor (phantom::Shape sh, double ms, double fs)
{
    phantom::KernelSpec s;
    s.shape = sh;
    s.smearMs = ms;
    s.sampleRate = fs;
    s.maxTaps = std::size_t (std::ceil (40.0 * 1e-3 * fs)) + 1;
    return s;
}

const char* shapeName (phantom::Shape s)
{
    return phantom::params::kShapeChoices[int (s)];
}

// Run a mono signal through a fresh engine (L = R = x), return the left output (tail included).
std::vector<float> runEngine (const phantom::KernelPair& kp, const std::vector<float>& x, double fs, std::size_t tail)
{
    phantom::PhantomEngine e;
    e.prepare (fs, 512);
    e.setKernelsImmediately (kp);
    std::vector<float> L (x), R (x);
    L.resize (x.size() + tail, 0.0f);
    R.resize (L.size(), 0.0f);
    e.process (L.data(), R.data(), L.size());
    return L;
}

// =========================================================================================================
void p1_fft()
{
    std::printf ("\n[P1] RealFft vs naive DFT\n");
    std::mt19937 rng (1);
    std::uniform_real_distribution<float> u (-1, 1);
    for (std::size_t L : { 8u, 16u, 64u, 128u, 256u, 512u })
    {
        dsp::RealFft f;
        f.prepare (L);
        std::vector<float> x (L), re (L / 2 + 1), im (L / 2 + 1), back (L);
        for (auto& v : x)
            v = u (rng);
        f.forward (x.data(), re.data(), im.data());
        double err = 0, scale = 0;
        for (std::size_t k = 0; k <= L / 2; ++k)
        {
            cd s = 0;
            for (std::size_t n = 0; n < L; ++n)
                s += double (x[n]) * std::polar (1.0, -2 * kPi * double (k * n) / double (L));
            err = std::max (err, std::abs (s - cd (re[k], im[k])));
            scale = std::max (scale, std::abs (s));
        }
        f.inverse (re.data(), im.data(), back.data());
        double rt = 0;
        for (std::size_t n = 0; n < L; ++n)
            rt = std::max (rt, double (std::fabs (back[n] - x[n])));
        std::printf ("  L=%4zu  forward rel err %.2e  round-trip err %.2e\n", L, err / scale, rt);
        CHECK (err / scale < 1e-5, "RealFft forward L=%zu", L);
        CHECK (rt < 1e-5, "RealFft round trip L=%zu", L);
    }
}

void p2_convolver()
{
    std::printf ("\n[P2] ZeroLatencyConvolver == direct convolution\n");
    std::mt19937 rng (2);
    std::uniform_real_distribution<float> u (-1, 1);
    std::uniform_int_distribution<int> blk (1, 700);
    for (std::size_t B : { 32u, 64u, 128u })
        for (std::size_t N : { 1u, 16u, 63u, 64u, 65u, 100u, 1000u, 2048u, 3841u })
        {
            std::vector<float> h (N), x (6000);
            for (auto& v : h) v = u (rng) / std::sqrt (float (N));
            for (auto& v : x) v = u (rng);
            dsp::ZeroLatencyConvolver c;
            c.prepare (4096, B);
            c.loadKernel (1, h.data(), N); // slot 1 alone
            std::vector<float> y (x.size()), dummy (x.size());
            for (std::size_t pos = 0; pos < x.size();)
            {
                const std::size_t n = std::min<std::size_t> (std::size_t (blk (rng)), x.size() - pos);
                c.process (x.data() + pos, dummy.data() + pos, y.data() + pos, n);
                pos += n;
            }
            const auto ref = convDirect (x, h, x.size());
            double err = 0;
            for (std::size_t i = 0; i < x.size(); ++i)
                err = std::max (err, std::fabs (ref[i] - y[i]));
            CHECK (err < 2e-5, "convolver B=%zu N=%zu err %.2e", B, N, err);
            if (N == 3841 || N == 64)
                std::printf ("  B=%3zu N=%4zu  max |err| %.2e (random host blocks 1..700)\n", B, N, err);
        }
    // zero latency: impulse response appears at sample 0
    dsp::ZeroLatencyConvolver c;
    c.prepare (256, 64);
    std::vector<float> h (200);
    for (std::size_t k = 0; k < h.size(); ++k) h[k] = float (k + 1);
    c.loadKernel (0, h.data(), h.size());
    std::vector<float> x (300, 0.0f), y (300);
    x[0] = 1.0f;
    c.process (x.data(), y.data(), nullptr, x.size());
    bool ok = true;
    for (std::size_t k = 0; k < 300; ++k)
        ok = ok && std::fabs (y[k] - (k < 200 ? float (k + 1) : 0.0f)) < 1e-3f;
    std::printf ("  impulse response sample-exact from n = 0 (zero latency): %s\n", ok ? "yes" : "NO");
    CHECK (ok, "zero-latency impulse response");
}

void p3_kernels()
{
    std::printf ("\n[P3] Kernel bank: worst-case ripple (dense grid, DC..Nyquist), Dirac peak, design time\n");
    for (double fs : { 48000.0, 96000.0 })
        for (auto sh : { phantom::Shape::Fall, phantom::Shape::Rise, phantom::Shape::Scatter, phantom::Shape::Littlewood })
            for (double ms : { 1.0, 1.3333, 2.6667, 5.3333, 10.667, 21.333, 40.0 })
            {
                if (sh == phantom::Shape::Littlewood && fs > 48000.0 && ms < 2.0)
                    continue;
                auto s = specFor (sh, ms, fs);
                const double t0 = nowSec();
                auto h = phantom::designKernel (s);
                const double dt = nowSec() - t0;
                auto r = phantom::analyseKernel (h, fs);
                const double pp = double (r.rippleMaxDb - r.rippleMinDb);
                std::printf ("  %5.0f Hz %-10s %6.2f ms N=%5u  ripple %+6.3f/%+7.3f dB (pp %6.3f)  Dirac %6.2f dB (±1 ideal %6.2f)  design %6.1f ms\n",
                             fs, shapeName (sh), ms, r.taps, double (r.rippleMaxDb), double (r.rippleMinDb), pp,
                             double (r.diracPeakDb), -10.0 * std::log10 (double (r.taps)), dt * 1e3);
                if (sh == phantom::Shape::Fall || sh == phantom::Shape::Rise)
                    CHECK (pp < (r.taps < 100 ? 0.1 : 0.03), "%s %.2f ms ripple %.3f dB", shapeName (sh), ms, pp);
                if (sh == phantom::Shape::Scatter)
                    CHECK (pp < 0.75, "Scatter %.2f ms ripple %.3f dB", ms, pp);
                if (sh != phantom::Shape::Littlewood)
                    CHECK (double (r.diracPeakDb) < -10.0 * std::log10 (double (r.taps)) + 6.5, "Dirac crest within 6.5 dB of ±1");
                if (sh != phantom::Shape::Littlewood)
                    CHECK (dt < 0.6, "design time %.0f ms", dt * 1e3);
            }
    std::printf ("  Littlewood bank (embedded, ILS-optimised ±1):\n");
    for (const auto& e : phantom::kLittlewoodBank)
        std::printf ("    N=%5zu  ripple pp %5.2f dB  merit factor %.2f\n", e.length, double (e.rippleDb), double (e.meritFactor));
}

void p4_exhaustive()
{
    std::printf ("\n[P4] Exhaustive optimum of ±1 peak-to-peak ripple, N = 6..20 (grid 16N, Gray-code enumeration)\n");
    double bestOverall = 1e9;
    int bestN = 0;
    for (int N = 6; N <= 20; ++N)
    {
        const int M = 16 * N, H = M / 2 + 1;
        std::vector<double> cr (static_cast<std::size_t> (M)), ci (static_cast<std::size_t> (M));
        std::vector<double> Sr (static_cast<std::size_t> (H)), Si (static_cast<std::size_t> (H));
        for (int m = 0; m < M; ++m)
        {
            cr[std::size_t (m)] = std::cos (2 * kPi * m / M);
            ci[std::size_t (m)] = -std::sin (2 * kPi * m / M);
        }
        std::vector<int> e (std::size_t (N), 1);
        for (int m = 0; m < H; ++m)
        {
            Sr[std::size_t (m)] = Si[std::size_t (m)] = 0;
            for (int k = 0; k < N; ++k)
            {
                Sr[std::size_t (m)] += cr[std::size_t ((long (m) * k) % M)];
                Si[std::size_t (m)] += ci[std::size_t ((long (m) * k) % M)];
            }
        }
        double best = 1e300;
        for (unsigned long i = 1; i < (1ul << (N - 1)); ++i)
        {
            const int k = std::countr_zero (i);
            const double d = -2.0 * e[std::size_t (k)];
            e[std::size_t (k)] = -e[std::size_t (k)];
            double mx = 0, mn = 1e300;
            int idx = 0;
            for (int m = 0; m < H; ++m)
            {
                Sr[std::size_t (m)] += d * cr[std::size_t (idx)];
                Si[std::size_t (m)] += d * ci[std::size_t (idx)];
                idx += k;
                if (idx >= M) idx -= M;
                const double p = Sr[std::size_t (m)] * Sr[std::size_t (m)] + Si[std::size_t (m)] * Si[std::size_t (m)];
                mx = std::max (mx, p);
                mn = std::min (mn, p);
            }
            best = std::min (best, mx / (mn + 1e-30));
        }
        const double pp = 10 * std::log10 (best);
        std::printf ("  N=%2d  global optimum pp %5.2f dB\n", N, pp);
        if (pp < bestOverall) { bestOverall = pp; bestN = N; }
    }
    std::printf ("  flattest ±1 kernel of any length <= 20: N=%d (Barker-13), %.2f dB peak-to-peak\n", bestN, bestOverall);
    CHECK (bestN == 13 && bestOverall > 4.0 && bestOverall < 4.6, "Barker-13 should be the flattest short ±1 kernel");
}

void p5_crest()
{
    std::printf ("\n[P5] Crest factor through the engine (Linked, 48 kHz). pk = output/input peak, rms = output/input RMS\n");
    const double fs = 48000;
    std::mt19937 rng (2026);
    struct Sig { const char* name; std::vector<float> x; };
    std::vector<Sig> sigs;
    {
        std::vector<float> d (std::size_t (0.1 * fs), 0.0f);
        d[0] = 1.0f;
        sigs.push_back ({ "dirac", d });
    }
    sigs.push_back ({ "click", click (fs, rng) });
    sigs.push_back ({ "kick", kick (fs, rng) });
    sigs.push_back ({ "snare", snare (fs, rng) });
    sigs.push_back ({ "hat", hat (fs, rng) });
    sigs.push_back ({ "loop", drumLoop (fs, rng) });
    sigs.push_back ({ "white", noise (std::size_t (fs), false, rng) });
    sigs.push_back ({ "pink", noise (std::size_t (fs), true, rng) });
    std::printf ("  %-10s %6s", "shape", "ms");
    for (auto& s : sigs) std::printf (" | %-13s", s.name);
    std::printf ("\n");
    for (auto sh : { phantom::Shape::Fall, phantom::Shape::Rise, phantom::Shape::Scatter, phantom::Shape::Littlewood })
        for (double ms : { 1.3333, 5.3333, 21.333, 40.0 })
        {
            auto kp = phantom::designKernelPair (specFor (sh, ms, fs), phantom::Stereo::Linked);
            std::printf ("  %-10s %6.2f", shapeName (sh), ms);
            for (auto& s : sigs)
            {
                const auto y = runEngine (kp, s.x, fs, std::size_t (0.05 * fs));
                double pi = 0, po = 0, ei = 0, eo = 0;
                for (float v : s.x) { pi = std::max (pi, double (std::fabs (v))); ei += double (v) * v; }
                for (float v : y) { po = std::max (po, double (std::fabs (v))); eo += double (v) * v; }
                const double pk = db (po / pi), rms = 10 * std::log10 (eo / ei);
                std::printf (" | %+6.2f %+5.2f", pk, rms);
                if (sh != phantom::Shape::Littlewood && (std::string (s.name) == "white" || std::string (s.name) == "pink"))
                    CHECK (std::fabs (rms) < 0.1, "%s on %s RMS change %.2f dB", shapeName (sh), s.name, rms);
            }
            std::printf ("\n");
        }
}

void p6_coloration()
{
    std::printf ("\n[P6] Coloration of mixing / morphing / stereo / feedback (worst case over a 65536 grid)\n");
    const double fs = 48000;
    const std::size_t M = 65536;
    auto rep = [&] (const char* what, auto&& f) {
        MinMax mm;
        for (std::size_t m = 0; m <= M / 2; ++m)
            mm.add (f (m));
        std::printf ("  %-52s max %+7.2f  min %+8.2f  pp %7.2f dB\n", what, db (mm.mx), db (mm.mn), mm.pp());
        return mm;
    };
    auto A = spectrum (phantom::designKernel (specFor (phantom::Shape::Fall, 10.0, fs)), M);
    auto Bk = spectrum (phantom::designKernel (specFor (phantom::Shape::Rise, 10.0, fs)), M);
    auto A2 = spectrum (phantom::designKernel (specFor (phantom::Shape::Fall, 10.0 * std::exp2 (1.0 / 24.0), fs)), M);
    auto S1 = spectrum (phantom::designKernel (specFor (phantom::Shape::Scatter, 10.0, fs)), M);
    auto s2spec = specFor (phantom::Shape::Scatter, 10.0, fs);
    s2spec.seed = 2;
    auto S2 = spectrum (phantom::designKernel (s2spec), M);
    rep ("Fall 10 ms alone", [&] (std::size_t m) { return std::abs (A[m]); });
    for (double mix : { 0.25, 0.5, 0.75 })
    {
        char buf[64];
        std::snprintf (buf, sizeof buf, "dry/wet mix %.0f%% (Fall 10 ms)", mix * 100);
        const auto mm = rep (buf, [&] (std::size_t m) { return std::abs ((1 - mix) + mix * A[m]); });
        if (mix == 0.5) CHECK (mm.pp() > 40.0, "mix 50%% is a deep comb (documenting why Mix is absent)");
    }
    rep ("L/R decorrelated (Fall L, Rise R): mono sum", [&] (std::size_t m) { return std::abs (0.5 * (A[m] + Bk[m])); });
    rep ("L/R decorrelated (Scatter seeds 1,2): mono sum", [&] (std::size_t m) { return std::abs (0.5 * (S1[m] + S2[m])); });
    rep ("crossfade midpoint Fall 10 ms -> +1/24 oct (equal gain)", [&] (std::size_t m) { return std::abs (0.5 * (A[m] + A2[m])); });
    rep ("crossfade midpoint Fall -> Rise (equal gain)", [&] (std::size_t m) { return std::abs (0.5 * (A[m] + Bk[m])); });
    rep ("series cascade x3 (Fall 10 ms)", [&] (std::size_t m) { return std::abs (A[m] * A[m] * A[m]); });
    for (double g : { 0.3, 0.5, 0.7 })
    {
        char buf[64];
        std::snprintf (buf, sizeof buf, "feedback 1/(1 - g H), g = %.1f", g);
        rep (buf, [&] (std::size_t m) { return std::abs (1.0 / (1.0 - g * A[m])); });
    }
    // engine M/S Wide: mono sum must stay flat
    auto kp = phantom::designKernelPair (specFor (phantom::Shape::Fall, 10.0, fs), phantom::Stereo::MidSideWide);
    phantom::PhantomEngine e;
    e.prepare (fs, 512);
    e.setKernelsImmediately (kp);
    std::vector<float> L (4096, 0.0f), R (4096, 0.0f);
    L[0] = 1.0f; // hard-left impulse: worst case for M/S
    e.process (L.data(), R.data(), L.size());
    std::vector<float> mono (L.size()), side (L.size());
    for (std::size_t i = 0; i < L.size(); ++i) { mono[i] = 0.5f * (L[i] + R[i]); side[i] = 0.5f * (L[i] - R[i]); }
    auto Mo = spectrum (mono, M);
    const auto mm = rep ("engine M/S Wide, hard-left impulse: mono sum (x2)", [&] (std::size_t m) { return 2.0 * std::abs (Mo[m]); });
    CHECK (mm.pp() < 0.2, "M/S Wide mono sum must stay flat (%.2f dB)", mm.pp());
    auto Lo = spectrum (L, M);
    rep ("engine M/S Wide, hard-left impulse: left channel", [&] (std::size_t m) { return std::abs (Lo[m]); });
}

void p7_swap()
{
    std::printf ("\n[P7] Kernel swap during playback == exact equal-gain blend of the two full convolutions\n");
    const double fs = 48000;
    std::mt19937 rng (7);
    auto x = drumLoop (fs, rng);
    x.resize (std::size_t (1.5 * fs));
    auto kA = phantom::designKernelPair (specFor (phantom::Shape::Fall, 5.0, fs), phantom::Stereo::Linked);
    auto kB = phantom::designKernelPair (specFor (phantom::Shape::Scatter, 21.0, fs), phantom::Stereo::Linked);
    phantom::PhantomEngine e;
    e.prepare (fs, 256);
    e.setKernelsImmediately (kA);
    std::vector<float> L (x), R (x);
    const std::size_t swapAt = 30000; // host-block aligned (multiple of 256? no: 30000 = 117 * 256 + 48) -> chunked
    std::size_t pos = 0;
    std::uniform_int_distribution<int> blk (1, 256);
    bool posted = false;
    std::size_t fadeStart = 0;
    while (pos < x.size())
    {
        if (! posted && pos >= swapAt)
        {
            CHECK (e.postKernels (kB), "mailbox accepts");
            posted = true;
            fadeStart = pos;
        }
        const std::size_t n = std::min<std::size_t> (std::size_t (blk (rng)), x.size() - pos);
        e.process (L.data() + pos, R.data() + pos, n);
        pos += n;
    }
    const auto yA = convFft (x, kA.mid), yB = convFft (x, kB.mid);
    const std::size_t fadeLen = std::size_t (std::lround (phantom::params::kKernelFadeMs * 1e-3 * fs));
    double err = 0;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        double g = i < fadeStart ? 0.0 : std::min (1.0, double (i - fadeStart) / double (fadeLen));
        const double ref = (1 - g) * yA[i] + g * yB[i];
        err = std::max (err, std::fabs (ref - L[i]));
    }
    std::printf ("  swap Fall 5 ms -> Scatter 21 ms at sample %zu, random host blocks: max |engine - blend| = %.2e\n", fadeStart, err);
    CHECK (err < 1e-4, "kernel swap is an exact blend (no history loss / no click), err %.2e", err);
    CHECK (! e.isFading() && ! e.kernelPending(), "fade finished");
}

void p8_engine()
{
    std::printf ("\n[P8] Engine bypass, gain, telemetry\n");
    const double fs = 48000;
    phantom::PhantomEngine e;
    e.prepare (fs, 512);
    e.setKernelsImmediately (phantom::designKernelPair (specFor (phantom::Shape::Fall, 10.0, fs), phantom::Stereo::Linked));
    std::mt19937 rng (8);
    auto x = noise (std::size_t (fs), true, rng);
    std::vector<float> L (x), R (x);
    e.setBypassed (true);
    e.process (L.data(), R.data(), L.size());
    double err = 0;
    for (std::size_t i = std::size_t (0.05 * fs); i < x.size(); ++i)
        err = std::max (err, double (std::fabs (L[i] - x[i])));
    std::printf ("  bypass (after %g ms fade): max |out - in| = %.2e\n", double (phantom::params::kKernelFadeMs), err);
    CHECK (err < 1e-6, "bypass is bit-transparent after the fade");
    e.setBypassed (false);
    e.setOutputGainDb (-6.0f);
    L = x;
    R = x;
    e.process (L.data(), R.data(), L.size());
    double ei = 0, eo = 0;
    for (std::size_t i = std::size_t (0.5 * fs); i < x.size(); ++i) { ei += double (x[i]) * x[i]; eo += double (L[i]) * L[i]; }
    std::printf ("  output -6 dB on pink noise: measured %+.2f dB\n", 10 * std::log10 (eo / ei));
    CHECK (std::fabs (10 * std::log10 (eo / ei) + 6.0) < 0.2, "output gain");
    phantom::PhantomTelemetryFrame f {};
    int frames = 0;
    std::uint32_t lastSeq = 0;
    bool monotonic = true;
    while (e.telemetry().tryPop (f))
    {
        monotonic = monotonic && f.sequence > lastSeq;
        lastSeq = f.sequence;
        ++frames;
    }
    std::printf ("  telemetry: %d frames popped (ring capacity 64; producer drops when full), sizeof(frame) = %zu bytes\n", frames, sizeof (phantom::PhantomTelemetryFrame));
    CHECK (frames > 0 && monotonic, "telemetry frames");
    // Dirac peak-reduction readout
    e.setOutputGainDb (0.0f);
    std::vector<float> d (4096, 0.0f), d2;
    d[100] = 1.0f;
    d2 = d;
    while (e.telemetry().tryPop (f)) {}
    e.reset();
    e.process (d.data(), d2.data(), d.size());
    float maxRed = 0;
    while (e.telemetry().tryPop (f))
        maxRed = std::max (maxRed, f.peakReductionDb);
    std::printf ("  Dirac through Fall 10 ms: telemetry peakReductionDb = %.2f dB\n", double (maxRed));
    CHECK (maxRed > 15.0f, "telemetry peak reduction on a Dirac");
}

void p9_params()
{
    std::printf ("\n[P9] Parameter contract\n");
    using namespace phantom::params;
    for (int i = 0; i < count; ++i)
    {
        const auto& s = spec (i);
        CHECK (s.hostId == std::uint32_t (i + 1), "hostId order");
        CHECK (s.defaultValue >= s.minValue && s.defaultValue <= s.maxValue, "default in range %s", s.id);
        std::printf ("  %u %-10s %-8s [%g, %g] default %g\n", s.hostId, s.id, s.name, double (s.minValue), double (s.maxValue), double (s.defaultValue));
    }
    int distinct = 0;
    float last = -1;
    for (float ms = 1.0f; ms <= 40.0f; ms += 0.01f)
    {
        const float q = quantiseSmearMs (ms);
        CHECK (q >= 1.0f && q <= 40.0f, "smear quantiser range");
        if (q != last) { ++distinct; last = q; }
    }
    std::printf ("  smear quantiser: %d distinct kernels between 1 and 40 ms\n", distinct);
}

// ---- P10 benchmark ----------------------------------------------------------------------------------------
float directFir (const float* hist, const float* hRev, std::size_t N) { return dsp::ZeroLatencyConvolver::dot (hist, hRev, N); }

float signFir (const std::uint32_t* histBits, const std::uint32_t* signMask, std::size_t N)
{
    // "multiplication-free" ±1 FIR: flip the IEEE sign bit, add.
    float s[8] {};
    std::size_t i = 0;
    for (; i + 8 <= N; i += 8)
        for (int j = 0; j < 8; ++j)
            s[j] += std::bit_cast<float> (histBits[i + std::size_t (j)] ^ signMask[i + std::size_t (j)]);
    return ((s[0] + s[4]) + (s[1] + s[5])) + ((s[2] + s[6]) + (s[3] + s[7]));
}

void p10_bench()
{
    std::printf ("\n[P10] CPU benchmark (one core, %% of real time for STEREO = 2 channels; host block 256)\n");
    std::mt19937 rng (10);
    std::uniform_real_distribution<float> u (-1, 1);
    const double seconds = 2.0;
    for (double fs : { 48000.0, 96000.0 })
        for (double ms : { 1.3333, 5.3333, 21.333, 40.0 })
        {
            const std::size_t N = std::size_t (std::lround (ms * 1e-3 * fs));
            const std::size_t total = std::size_t (seconds * fs);
            std::vector<float> x (total + N), h (N), y (total);
            for (auto& v : x) v = u (rng) * 0.5f;
            for (auto& v : h) v = (rng() & 1) ? 1.0f : -1.0f;
            std::vector<float> hRev (h.rbegin(), h.rend());
            // direct FIR (contiguous history)
            double t0 = nowSec();
            for (int ch = 0; ch < 2; ++ch)
                for (std::size_t n = 0; n < total; ++n)
                    y[n] += directFir (&x[n + 1], hRev.data(), N);
            const double tDirect = nowSec() - t0;
            // sign-flip FIR
            std::vector<std::uint32_t> xb (x.size()), mask (N);
            for (std::size_t i = 0; i < x.size(); ++i) xb[i] = std::bit_cast<std::uint32_t> (x[i]);
            for (std::size_t k = 0; k < N; ++k) mask[k] = hRev[k] < 0 ? 0x80000000u : 0u;
            t0 = nowSec();
            for (int ch = 0; ch < 2; ++ch)
                for (std::size_t n = 0; n < total; ++n)
                    y[n] += signFir (&xb[n + 1], mask.data(), N);
            const double tSign = nowSec() - t0;
            std::printf ("  %3.0fk %5.2f ms N=%4zu | direct FIR %6.2f%% | ±1 sign-flip FIR %6.2f%%", fs / 1000, ms, N,
                         100 * tDirect / seconds, 100 * tSign / seconds);
            for (std::size_t B : { 32u, 64u, 128u, 256u })
            {
                dsp::ZeroLatencyConvolver c[2];
                for (auto& cc : c) { cc.prepare (N, B); cc.loadKernel (0, h.data(), N); }
                t0 = nowSec();
                for (std::size_t pos = 0; pos < total; pos += 256)
                    for (auto& cc : c)
                        cc.process (&x[pos], &y[pos], nullptr, std::min<std::size_t> (256, total - pos));
                const double t = nowSec() - t0;
                std::printf (" | B=%3zu %5.3f%%", B, 100 * t / seconds);
            }
            std::printf ("\n");
            volatile float sink = y[total / 2];
            (void) sink;
        }
    // full engine, incl. M/S, crossfade cost
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        phantom::PhantomEngine e;
        e.prepare (fs, 256);
        auto kp = phantom::designKernelPair (specFor (phantom::Shape::Scatter, 40.0, fs), phantom::Stereo::MidSideWide);
        e.setKernelsImmediately (kp);
        const std::size_t total = std::size_t (seconds * fs);
        std::vector<float> L (total), R (total);
        for (auto& v : L) v = u (rng) * 0.5f;
        for (auto& v : R) v = u (rng) * 0.5f;
        double t0 = nowSec();
        for (std::size_t pos = 0; pos < total; pos += 256)
            e.process (&L[pos], &R[pos], std::min<std::size_t> (256, total - pos));
        const double t = nowSec() - t0;
        // fade cost: keep posting kernels so it is always fading
        auto kp2 = phantom::designKernelPair (specFor (phantom::Shape::Fall, 40.0, fs), phantom::Stereo::MidSideWide);
        t0 = nowSec();
        for (std::size_t pos = 0; pos < total; pos += 256)
        {
            if (! e.kernelPending() && ! e.isFading())
                e.postKernels ((pos / 256) % 2 ? kp : kp2);
            e.process (&L[pos], &R[pos], std::min<std::size_t> (256, total - pos));
        }
        const double tf = nowSec() - t0;
        std::printf ("  engine stereo M/S, Smear 40 ms (N=%zu) @ %.1f kHz (B=%zu): steady %.3f%%, continuously crossfading %.3f%% of one core\n",
                     std::size_t (std::lround (0.04 * fs)), fs / 1000, phantom::PhantomEngine::partitionSizeFor (fs), 100 * t / seconds, 100 * tf / seconds);
    }
}

} // namespace

int main (int argc, char** argv)
{
    test::SectionFilter run { argc, argv };
    std::printf ("T-007 PHANTOM TRANSIENT validation\n");
    if (run ("P1")) p1_fft();
    if (run ("P2")) p2_convolver();
    if (run ("P3")) p3_kernels();
    if (run ("P4")) p4_exhaustive();
    if (run ("P5")) p5_crest();
    if (run ("P6")) p6_coloration();
    if (run ("P7")) p7_swap();
    if (run ("P8")) p8_engine();
    if (run ("P9")) p9_params();
    if (argc > 1 && run ("P10")) p10_bench(); // benchmark only when requested explicitly
    return test::summarise();
}

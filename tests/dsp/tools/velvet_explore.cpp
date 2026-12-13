// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-019 research tool (not registered in CMake).
//   A  T^3 map Lyapunov exponent and observable spectra vs K (the report's K table).
//   B  Strobe-tuner comparison of the engine vs a classic delay-modulated chorus. (The report's "prototype" rows were
//      measured with this section on the first, single-fixed-tap engine before the symmetric-pair redesign; the
//      section now runs the shipped engine; its sign-aware columns are the "axis" readings.)
//
//   clang++ -std=c++20 -O2 -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/velvet_explore.cpp -o /tmp/velvet_explore && /tmp/velvet_explore A

#include "plugins/velvet_torus/dsp/velvet_engine.h"
#include "tests/dsp/dsp_test_util.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <tuple>
#include <vector>

using namespace sousa::velvet;
namespace params = sousa::velvet::params;
using cd = std::complex<double>;

namespace
{
/// Welch PSD (Hann, 50 % overlap) of a sequence, nfft bins.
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
            a[i] = (x[start + i] - mean) * (0.5 - 0.5 * std::cos (2.0 * sousa::test::kPi * double (i) / double (nfft)));
        sousa::test::fft (a);
        for (std::size_t k = 0; k <= nfft / 2; ++k)
            psd[k] += std::norm (a[k]);
        ++segs;
    }
    for (auto& p : psd)
        p /= double (segs);
    return psd;
}

/// Spectral flatness (geo / arith mean) and peak / median over bins [1, n/2).
void flatness (const std::vector<double>& psd, double& flat, double& peakOverMedian)
{
    std::vector<double> b (psd.begin() + 1, psd.end() - 1);
    double lg = 0.0, ar = 0.0;
    for (double v : b)
    {
        lg += std::log (v + 1e-300);
        ar += v;
    }
    flat = std::exp (lg / double (b.size())) / (ar / double (b.size()));
    std::vector<double> s = b;
    std::sort (s.begin(), s.end());
    peakOverMedian = s.back() / s[s.size() / 2];
}

void sectionA()
{
    std::printf ("[A] T^3 twist-and-jitter map: Lyapunov exponent and observable spectra vs K (eps %.2f)\n", TorusMap::kEps);
    std::printf ("    K      lambda/step   flat(f0..f4 avg)  peak/median(max)\n");
    for (double K : { 0.0, 0.2, 0.5, 0.8, 1.0, 1.3, 1.6, 2.0, 3.0, 5.0 })
    {
        TorusMapReal real;
        real.K = K;
        double lam = 0.0;
        for (int m = 0; m < 4; ++m)
        {
            const auto p = startPoint (m);
            lam += real.lyapunov (TorusPoint::toUnit (p.theta), TorusPoint::toUnit (p.u), TorusPoint::toUnit (p.a), 200000) / 4.0;
        }
        const TorusMap map (K, TorusMap::kEps);
        double flatAvg = 0.0, pom = 0.0;
        for (int s = 0; s < kObservables; ++s)
        {
            std::vector<double> acc;
            std::vector<double> psdSum;
            for (int m = 0; m < kTrajectories; ++m)
            {
                auto p = startPoint (m);
                std::vector<double> x (65536);
                for (auto& v : x)
                {
                    map.step (p);
                    v = observe (p, s);
                }
                auto psd = welch (x, 1024);
                if (psdSum.empty())
                    psdSum.assign (psd.size(), 0.0);
                for (std::size_t k = 0; k < psd.size(); ++k)
                    psdSum[k] += psd[k];
            }
            double f, r;
            flatness (psdSum, f, r);
            flatAvg += f / kObservables;
            pom = std::max (pom, r);
        }
        std::printf ("  %4.1f   %10.4f      %8.4f          %10.1f\n", K, lam, flatAvg, pom);
    }

    // Reference: a sine LFO sampled at the same rate (period 37.3 ticks), and white noise.
    {
        std::vector<double> x (65536);
        for (std::size_t i = 0; i < x.size(); ++i)
            x[i] = std::sin (2.0 * sousa::test::kPi * double (i) / 37.3);
        double f, r;
        flatness (welch (x, 1024), f, r);
        std::printf ("  sine LFO           flat %.4f  peak/median %.3g\n", f, r);
        std::mt19937 rng (1);
        std::uniform_real_distribution<double> u (-1.0, 1.0);
        for (auto& v : x)
            v = u (rng);
        flatness (welch (x, 1024), f, r);
        std::printf ("  white noise        flat %.4f  peak/median %.3g\n", f, r);
    }
}
/// Strobe-tuner reading of y against f0: Hann-windowed complex demodulation (window win s, hop 5 ms).
struct Tuner
{
    double meanCents = 0.0;    ///< (phase_end - phase_start) / (2 pi T): the long-term pitch
    double rmsCents = 0.0;     ///< amplitude^2-weighted RMS of the windowed reading
    double p99Cents = 0.0;     ///< 99th percentile |cents| among windows above -20 dB of the median level
    double maxPhase = 0.0;     ///< max |unwrapped phase - linear fit| (rad)
    double levelRangeDb = 0.0; ///< p99 - p1 level (dB) among windows
    double axisP99 = 0.0;      ///< p99 |cents| of the phase AXIS (arg z^2 / 2: blind to sign flips at zero amplitude)
    double axisMaxPhase = 0.0; ///< max |axis phase - linear fit| (rad)
    double signFlips = 0.0;    ///< pi jumps per second (zero crossings of a real AM gain)
};

Tuner tune (const std::vector<float>& y, double f0, double fs, double win, double skip)
{
    const std::size_t W = std::size_t (win * fs), hop = std::size_t (0.005 * fs), start = std::size_t (skip * fs);
    std::vector<double> ph, amp, ax;
    for (std::size_t s = start; s + W <= y.size(); s += hop)
    {
        cd z (0.0, 0.0);
        for (std::size_t i = 0; i < W; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * sousa::test::kPi * double (i) / double (W));
            const double t = double (s + i) / fs;
            z += w * double (y[s + i]) * std::polar (1.0, -2.0 * sousa::test::kPi * f0 * t);
        }
        ph.push_back (std::arg (z));
        ax.push_back (std::arg (z * z));
        amp.push_back (std::abs (z));
    }
    int flips = 0;
    for (std::size_t i = 1; i < ax.size(); ++i) // unwrap the axis (period 2 pi in arg z^2)
    {
        double d = ax[i] - ax[i - 1];
        while (d > sousa::test::kPi) d -= 2.0 * sousa::test::kPi;
        while (d < -sousa::test::kPi) d += 2.0 * sousa::test::kPi;
        ax[i] = ax[i - 1] + d;
        double e = ph[i] - ph[i - 1] - 0.5 * d;
        while (e > sousa::test::kPi) e -= 2.0 * sousa::test::kPi;
        while (e < -sousa::test::kPi) e += 2.0 * sousa::test::kPi;
        flips += std::abs (e) > 0.5 * sousa::test::kPi ? 1 : 0;
    }
    for (std::size_t i = 1; i < ph.size(); ++i) // unwrap
    {
        double d = ph[i] - ph[i - 1];
        while (d > sousa::test::kPi) d -= 2.0 * sousa::test::kPi;
        while (d < -sousa::test::kPi) d += 2.0 * sousa::test::kPi;
        ph[i] = ph[i - 1] + d;
    }
    Tuner r;
    const double dt = double (hop) / fs, T = dt * double (ph.size() - 1);
    r.meanCents = 1200.0 * std::log2 (1.0 + (ph.back() - ph.front()) / (2.0 * sousa::test::kPi * T) / f0);
    std::vector<double> sortedAmp = amp;
    std::sort (sortedAmp.begin(), sortedAmp.end());
    const double med = sortedAmp[sortedAmp.size() / 2];
    double wsum = 0.0, csum = 0.0;
    std::vector<double> cents;
    for (std::size_t i = 1; i < ph.size(); ++i)
    {
        const double c = 1200.0 * std::log2 (1.0 + (ph[i] - ph[i - 1]) / (2.0 * sousa::test::kPi * dt) / f0);
        const double a = 0.5 * (amp[i] + amp[i - 1]);
        wsum += a * a;
        csum += a * a * c * c;
        if (a > 0.1 * med)
            cents.push_back (std::abs (c));
    }
    r.rmsCents = std::sqrt (csum / wsum);
    std::sort (cents.begin(), cents.end());
    r.p99Cents = cents.empty() ? 0.0 : cents[std::size_t (0.99 * double (cents.size() - 1))];
    const double slope = (ph.back() - ph.front()) / double (ph.size() - 1);
    for (std::size_t i = 0; i < ph.size(); ++i)
        r.maxPhase = std::max (r.maxPhase, std::abs (ph[i] - ph.front() - slope * double (i)));
    std::vector<double> ac;
    const double axSlope = (ax.back() - ax.front()) / double (ax.size() - 1);
    for (std::size_t i = 1; i < ax.size(); ++i)
    {
        const double a = 0.5 * (amp[i] + amp[i - 1]);
        if (a > 0.1 * med)
            ac.push_back (std::abs (1200.0 * std::log2 (1.0 + 0.5 * (ax[i] - ax[i - 1]) / (2.0 * sousa::test::kPi * dt) / f0)));
        r.axisMaxPhase = std::max (r.axisMaxPhase, 0.5 * std::abs (ax[i] - ax.front() - axSlope * double (i)));
    }
    std::sort (ac.begin(), ac.end());
    r.axisP99 = ac.empty() ? 0.0 : ac[std::size_t (0.99 * double (ac.size() - 1))];
    r.signFlips = double (flips) / T;
    r.levelRangeDb = sousa::test::db (sortedAmp[std::size_t (0.99 * double (sortedAmp.size() - 1))] / sortedAmp[std::size_t (0.01 * double (sortedAmp.size() - 1))]);
    return r;
}

std::vector<float> runVelvet (double f0, double fs, double secs, float rate, float depth, float diffusion, float cloud, float mix = 100.0f, float bass = 20.0f)
{
    VelvetEngine e;
    e.setParameter (params::rate, rate);
    e.setParameter (params::depth, depth);
    e.setParameter (params::diffusion, diffusion);
    e.setParameter (params::cloud, cloud);
    e.setParameter (params::bassLockHz, bass);
    e.setParameter (params::mix, mix);
    e.prepare (fs);
    const std::size_t n = std::size_t (secs * fs);
    std::vector<float> L (n), R (n);
    for (std::size_t i = 0; i < n; ++i)
        L[i] = R[i] = float (0.5 * std::sin (2.0 * sousa::test::kPi * f0 * double (i) / fs));
    for (std::size_t p = 0; p < n; p += 512)
        e.process (L.data() + p, R.data() + p, int (std::min<std::size_t> (512, n - p)));
    return L;
}

/// Classic chorus voice: x(t - tau(t)), tau = 12 ms + depthMs sin(2 pi rate t), cubic (Hermite) interpolation.
std::vector<float> runClassic (double f0, double fs, double secs, double rate, double depthMs, double dry = 0.0)
{
    const std::size_t n = std::size_t (secs * fs);
    std::vector<float> y (n);
    auto x = [&] (double t) { return 0.5 * std::sin (2.0 * sousa::test::kPi * f0 * t); };
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = double (i) / fs;
        const double tau = 0.012 + depthMs * 1.0e-3 * std::sin (2.0 * sousa::test::kPi * rate * t);
        y[i] = float (dry * x (t) + std::sqrt (1.0 - dry * dry) * x (t - tau)); // ideal (band-limited) interpolation of a sine: the pure Doppler term
    }
    return y;
}

void printTuner (const char* label, const Tuner& t)
{
    std::printf ("  %-40s mean %+8.4f c  rms %7.3f c  p99 %7.3f c  dev %6.3f rad | axis p99 %7.4f c dev %6.4f rad flips %.2f/s | level %5.1f dB\n",
                 label, t.meanCents, t.rmsCents, t.p99Cents, t.maxPhase, t.axisP99, t.axisMaxPhase, t.signFlips, t.levelRangeDb);
}

void sectionB()
{
    const double fs = 48000.0, secs = 40.0;
    std::printf ("[B] Strobe tuner (100 ms Hann window, 5 ms hop, 40 s, first 1 s skipped), 100 %% wet, Bass Lock off, Cloud 0\n");
    for (double f0 : { 110.0, 440.0, 1760.0, 7040.0 })
    {
        std::printf (" f0 = %.0f Hz\n", f0);
        char label[128];
        for (auto [rate, depth, diff] : { std::tuple { 0.5f, 50.0f, 70.0f }, std::tuple { 0.2f, 30.0f, 70.0f }, std::tuple { 2.0f, 100.0f, 50.0f } })
        {
            std::snprintf (label, sizeof (label), "VELVET rate %.1f depth %.0f diff %.0f", double (rate), double (depth), double (diff));
            printTuner (label, tune (runVelvet (f0, fs, secs, rate, depth, diff, 0.0f), f0, fs, 0.1, 1.0));
        }
        printTuner ("VELVET defaults + Cloud 60", tune (runVelvet (f0, fs, secs, 0.5f, 50.0f, 70.0f, 60.0f), f0, fs, 0.1, 1.0));
        printTuner ("VELVET defaults Mix 50, Bass Lock 90", tune (runVelvet (f0, fs, secs, 0.5f, 50.0f, 70.0f, 0.0f, 50.0f, 90.0f), f0, fs, 0.1, 1.0));
        printTuner ("VELVET defaults Mix 100, Bass Lock 90", tune (runVelvet (f0, fs, secs, 0.5f, 50.0f, 70.0f, 0.0f, 100.0f, 90.0f), f0, fs, 0.1, 1.0));
        printTuner ("classic chorus 0.5 Hz +-1.7 ms", tune (runClassic (f0, fs, secs, 0.5, 1.7), f0, fs, 0.1, 1.0));
        printTuner ("classic chorus 0.5 Hz +-1.7 ms, 50/50 dry", tune (runClassic (f0, fs, secs, 0.5, 1.7, 0.7071), f0, fs, 0.1, 1.0));
        printTuner ("classic chorus 0.2 Hz +-1.0 ms", tune (runClassic (f0, fs, secs, 0.2, 1.0), f0, fs, 0.1, 1.0));
    }
}
} // namespace

int main (int argc, char** argv)
{
    const std::string s = argc > 1 ? argv[1] : "A";
    if (s == "A")
        sectionA();
    if (s == "B")
        sectionB();
    return 0;
}

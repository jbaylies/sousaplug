// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-001 / T-002 standalone validation harness for the IGNITION quintic Lienard core (scalar reference).
// The SIMD bank, Color stage and soft clip are covered by ignition_bank_validation.cpp.
// No framework dependencies. Build & run from the repo root:
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. tests/dsp/ignition_validation.cpp -o /tmp/ignition_validation
//   /tmp/ignition_validation            # exits non-zero on any failed CHECK
//   /tmp/ignition_validation T3 T3b     # run selected sections only
//
// Each section prints a table and checks a prediction made in
// coordination/handoffs/T-001-ignition-dsp-report.md / T-002-ignition-simd-report.md.

#include "plugins/ignition/dsp/ignition_telemetry.h"
#include "plugins/ignition/dsp/quintic_lienard.h"
#include "tests/dsp/dsp_test_util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace sousa::ignition;
using sousa::test::db;
using sousa::test::fft;
using sousa::test::kPi;

namespace
{

// ---------------------------------------------------------------------------------------------
// T1: first-order averaging integral
// ---------------------------------------------------------------------------------------------
void testAveraging()
{
    std::printf ("\n[T1] Averaging integral  I(s) = int_0^2pi x f(x) dt,  x = s sin t\n");

    // The paper's literal polynomial equals the generalised design at (r1, r2, mu) = (1, 2, 1).
    const LienardCoeffs paper { 4.0, 20.0 / 3.0, 8.0 / 5.0 };
    const auto gen = designCoefficients (1.0, 2.0, 1.0);
    CHECK (std::abs (paper.a1 - gen.a1) < 1e-15 && std::abs (paper.a3 - gen.a3) < 1e-15
               && std::abs (paper.a5 - gen.a5) < 1e-15,
           "paper polynomial != design(1,2,1)");

    struct P { double r1, r2, kappa; };
    const P pairs[] = { { 1, 2, 0 }, { 0.5, 1, 0 }, { 0.1, 1, 0 }, { 0.9, 1, 0 }, { 2, 3, 0 }, { 0.5, 1, 0.3 } };

    for (const auto& p : pairs)
    {
        const auto c = designCoefficients (p.r1, p.r2, 1.0, p.kappa);
        double maxRel = 0.0;
        for (double s = 0.02; s <= 1.3 * p.r2; s += 0.01)
        {
            constexpr int N = 64; // exact for trig polynomials of degree < N
            double sum = 0.0;
            for (int i = 0; i < N; ++i)
            {
                const double xv = s * std::sin (2.0 * kPi * i / N);
                sum += xv * c.f (xv);
            }
            const double numeric = sum * 2.0 * kPi / N;
            const double S = s * s;
            const double closed = kPi * S * ((S - p.r1 * p.r1) * (S - p.r2 * p.r2) + p.kappa);
            const double scale = kPi * S * (1.0 + S * S + p.r1 * p.r1 * p.r2 * p.r2);
            maxRel = std::max (maxRel, std::abs (numeric - closed) / scale);
        }
        std::printf ("  r1=%.2f r2=%.2f kappa=%.2f   max rel err vs pi s^2[(s^2-r1^2)(s^2-r2^2)+kappa] = %.2e\n",
                     p.r1, p.r2, p.kappa, maxRel);
        CHECK (maxRel < 1e-12, "averaging closed form mismatch for r1=%g r2=%g", p.r1, p.r2);
    }

    // Q(s,0) = -I(s); paper's slopes Q_s(1)=6pi, Q_s(2)=-48pi.
    auto Q = [&] (double s) { return -kPi * s * s * (s * s - 1.0) * (s * s - 4.0); };
    const double h = 1e-6;
    const double q1 = (Q (1 + h) - Q (1 - h)) / (2 * h);
    const double q2 = (Q (2 + h) - Q (2 - h)) / (2 * h);
    std::printf ("  Q_s(1,0) = %.6f (6pi = %.6f),  Q_s(2,0) = %.6f (-48pi = %.6f)\n", q1, 6 * kPi, q2, -48 * kPi);
    CHECK (std::abs (q1 - 6 * kPi) < 1e-5 && std::abs (q2 + 48 * kPi) < 1e-4, "paper slopes");
}

// ---------------------------------------------------------------------------------------------
// Continuous reference integrator (RK4 in tau), dir = +1 forward, -1 reversed time.
// ---------------------------------------------------------------------------------------------
struct CycleResult
{
    double ampX = 0;       // max |x| over the final turn
    double meanRadius = 0; // time-averaged sqrt(x^2+y^2) over the final turn
    double thd = 0;        // sqrt(sum_{n>=2} |c_n|^2) / |c_1|  (x waveform)
    double h3 = 0, h5 = 0; // |c3|/|c1|, |c5|/|c1|
    double period = 0;     // in tau units (2pi = unperturbed)
    bool ok = false;
};

CycleResult continuousCycle (const LienardCoeffs& c, double s0, int dir, int turns)
{
    const double h = 2.0 * kPi / 4000.0;
    auto deriv = [&] (double x, double y, double& dx, double& dy) {
        dx = dir * (y - c.f (x));
        dy = dir * (-x);
    };

    double x = 0.0, y = s0, t = 0.0;
    std::vector<double> tx, xx, rr;
    tx.reserve (1 << 16);
    xx.reserve (1 << 16);
    rr.reserve (1 << 16);
    double lastCross = -1.0, prevCross = -1.0;
    int crossings = 0;
    CycleResult res;

    const long maxSteps = long (turns) * 4000L * 4L + 100000L;
    for (long n = 0; n < maxSteps; ++n)
    {
        double k1x, k1y, k2x, k2y, k3x, k3y, k4x, k4y;
        deriv (x, y, k1x, k1y);
        deriv (x + 0.5 * h * k1x, y + 0.5 * h * k1y, k2x, k2y);
        deriv (x + 0.5 * h * k2x, y + 0.5 * h * k2y, k3x, k3y);
        deriv (x + h * k3x, y + h * k3y, k4x, k4y);
        const double xn = x + h / 6.0 * (k1x + 2 * k2x + 2 * k3x + k4x);
        const double yn = y + h / 6.0 * (k1y + 2 * k2y + 2 * k3y + k4y);

        if (! std::isfinite (xn) || std::abs (xn) + std::abs (yn) > 1e3)
            return res; // escaped: cycle does not exist from this start

        // Crossing of x through zero with y > 0 (the positive y-axis section).
        if (((x < 0 && xn >= 0) || (x > 0 && xn <= 0)) && y > 0)
        {
            const double a = x / (x - xn);
            const double tc = t + a * h;
            prevCross = lastCross;
            lastCross = tc;
            ++crossings;

            if (crossings >= turns && prevCross >= 0)
            {
                // Analyse the last full turn [prevCross, lastCross].
                const double P = lastCross - prevCross;
                double ampX = 0, rsum = 0;
                std::complex<double> cn[16] {};
                for (std::size_t i = 0; i < tx.size(); ++i)
                {
                    ampX = std::max (ampX, std::abs (xx[i]));
                    rsum += rr[i];
                    for (int m = 1; m < 16; ++m)
                        cn[m] += xx[i] * std::polar (1.0, -2.0 * kPi * m * (tx[i] - prevCross) / P);
                }
                double harm = 0;
                for (int m = 2; m < 16; ++m)
                    harm += std::norm (cn[m]);
                res.ampX = ampX;
                res.meanRadius = rsum / double (tx.size());
                res.thd = std::sqrt (harm) / std::abs (cn[1]);
                res.h3 = std::abs (cn[3]) / std::abs (cn[1]);
                res.h5 = std::abs (cn[5]) / std::abs (cn[1]);
                res.period = P;
                res.ok = true;
                return res;
            }
            tx.clear();
            xx.clear();
            rr.clear();
        }

        x = xn;
        y = yn;
        t += h;
        if (lastCross >= 0)
        {
            tx.push_back (t);
            xx.push_back (x);
            rr.push_back (std::sqrt (x * x + y * y));
        }
    }
    return res;
}

int turnsFor (double rate)
{
    const double t = 25.0 / (2.0 * kPi * std::max (rate, 1e-9));
    return int (std::clamp (t, 40.0, 20000.0));
}

// ---------------------------------------------------------------------------------------------
// T2: continuous-time cycle placement and waveform vs mu
// ---------------------------------------------------------------------------------------------
void testContinuous()
{
    std::printf ("\n[T2] Continuous model: cycle amplitudes & THD vs mu (normalised r2 = 1, rho = 0.5)\n");
    std::printf ("  %-7s | %-10s %-10s %-9s %-9s %-9s | %-10s %-10s\n", "mu", "outer ampX", "err", "THD%",
                 "THD1st%", "period/2pi", "inner ampX", "err");

    const double rho = 0.5;
    const double mus[] = { 0.001, 0.003, 0.01, 0.03, 0.1, 0.3, 1.0, 3.0 };
    for (double mu : mus)
    {
        const auto c = designCoefficients (rho, 1.0, mu);
        const auto outer = continuousCycle (c, 1.0, +1, turnsFor (mu * (1 - rho * rho)));
        const auto inner = continuousCycle (c, rho, -1, turnsFor (mu * rho * rho * (1 - rho * rho)));
        const double thd1 = mu * std::sqrt (std::pow (std::abs (2 * rho * rho - 1) / 16.0, 2) + std::pow (1.0 / 48.0, 2));
        std::printf ("  %-7.3f | %-10.6f %-+10.2e %-9.4f %-9.4f %-9.5f | %-10s %-+10.2e\n", mu, outer.ampX,
                     outer.ampX - 1.0, 100 * outer.thd, 100 * thd1, outer.period / (2 * kPi),
                     inner.ok ? std::to_string (inner.ampX).c_str() : "none", inner.ok ? inner.ampX - rho : 0.0);
        if (mu <= 0.03)
        {
            CHECK (outer.ok && std::abs (outer.ampX - 1.0) < 5e-3, "outer cycle misplaced at mu=%g", mu);
            CHECK (inner.ok && std::abs (inner.ampX - rho) < 5e-3, "inner cycle misplaced at mu=%g", mu);
        }
        if (mu >= 0.003 && mu <= 0.1)
            CHECK (std::abs (outer.thd / thd1 - 1.0) < 0.25, "first-order THD prediction off at mu=%g", mu);
    }

    // O(mu^2) claim: error(mu) / error(mu/3) ~ 9.
    {
        const auto ca = designCoefficients (rho, 1.0, 0.1);
        const auto cb = designCoefficients (rho, 1.0, 0.1 / 3.0);
        const auto ea = continuousCycle (ca, 1.0, +1, turnsFor (0.1 * 0.75)).ampX - 1.0;
        const auto eb = continuousCycle (cb, 1.0, +1, turnsFor (0.1 / 3 * 0.75)).ampX - 1.0;
        std::printf ("  amplitude error ratio e(0.1)/e(0.0333) = %.2f  (O(mu^2) predicts ~9, O(mu) ~3)\n", ea / eb);
        CHECK (std::abs (ea / eb) > 6.0, "amplitude error is not O(mu^2)");
    }

    std::printf ("\n  Paper/brief literal parameterisation (r1=1, r2=2, eps):\n");
    std::printf ("  %-7s | %-10s %-9s %-9s | %-10s\n", "eps", "outer ampX", "THD%", "THD1st%", "inner ampX");
    const double epss[] = { 0.001, 0.01, 0.03, 0.1, 0.235, 0.5, 1.0 };
    for (double eps : epss)
    {
        const auto c = designCoefficients (1.0, 2.0, eps);
        const auto outer = continuousCycle (c, 2.0, +1, turnsFor (eps * 4 * 3));
        const auto inner = continuousCycle (c, 1.0, -1, turnsFor (eps * 3));
        std::printf ("  %-7.3f | %-10.5f %-9.3f %-9.3f | %-10s\n", eps, outer.ampX, 100 * outer.thd,
                     100 * 0.601 * eps, inner.ok ? std::to_string (inner.ampX).c_str() : "none");
    }
}

// ---------------------------------------------------------------------------------------------
// Discrete helpers
// ---------------------------------------------------------------------------------------------
LienardDesign makeDesign (double rho, double mu, double kappa = 0.0, double g = 1.0, bool comp = true)
{
    LienardDesign d;
    d.r1 = rho;
    d.r2 = 1.0;
    d.mu = mu;
    d.kappa = kappa;
    d.inputGain = g;
    d.compensateWarp = comp;
    return d;
}

struct DiscreteCycle
{
    double meanRadius = 0, ampX = 0, freqCentsErr = 0, meanIters = 0;
    int maxIters = 0;
    long bisections = 0;
};

DiscreteCycle discreteStable (double fs, double f0, double rho, double mu, bool comp)
{
    QuinticLienardCore<double> v;
    v.prepare (fs);
    v.setFrequency (f0);
    v.setDesign (makeDesign (rho, mu, 0.0, 1.0, comp));
    v.setState (0.0, 1.0);
    const double theta = v.getTheta();
    const double scale = comp ? 1.0 : std::sin (theta) / theta;
    const long settle = long (25.0 / (mu * scale * (1 - rho * rho) * theta)) + 1000;
    DiscreteCycle r;
    long iterSum = 0;
    for (long n = 0; n < settle; ++n)
        v.process (0.0);

    const long measure = std::max (long (200.0 * fs / f0), 20000L);
    double rsum = 0, amp = 0;
    long upCross = 0;
    double firstCross = -1, lastCross = -1, prevX = v.getX();
    for (long n = 0; n < measure; ++n)
    {
        const double xv = v.process (0.0);
        iterSum += v.getLastIterations();
        r.maxIters = std::max (r.maxIters, v.getLastIterations());
        r.bisections += v.getLastBisected() ? 1 : 0;
        rsum += v.radius();
        amp = std::max (amp, std::abs (xv));
        if (prevX < 0 && xv >= 0)
        {
            const double tc = n - 1 + prevX / (prevX - xv);
            if (firstCross < 0)
                firstCross = tc;
            else
                ++upCross;
            lastCross = tc;
        }
        prevX = xv;
    }
    r.meanRadius = rsum / measure;
    r.ampX = amp;
    r.meanIters = double (iterSum) / measure;
    const double fMeas = upCross > 0 ? upCross * fs / (lastCross - firstCross) : 0.0;
    r.freqCentsErr = fMeas > 0 ? 1200.0 * std::log2 (fMeas / f0) : 0.0;
    return r;
}

// Separatrix (unstable cycle) by bisection on the y-axis start, then mean radius near it.
double discreteUnstable (double fs, double f0, double rho, double mu)
{
    QuinticLienardCore<double> v;
    v.prepare (fs);
    v.setFrequency (f0);
    v.setDesign (makeDesign (rho, mu));
    const double theta = v.getTheta();
    double lo = 0.5 * rho, hi = 0.5 * (1.0 + rho);
    const long maxRun = long (80.0 / (mu * rho * rho * (1 - rho * rho) * theta)) + 1000;

    auto grows = [&] (double s) {
        v.reset();
        v.setState (0.0, s);
        for (long n = 0; n < maxRun; ++n)
        {
            v.process (0.0);
            const double rr = v.radius();
            if (rr > 0.5 * (1.0 + rho))
                return true;
            if (rr < 0.5 * rho)
                return false;
        }
        return v.radius() > rho;
    };

    for (int i = 0; i < 40; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        (grows (mid) ? hi : lo) = mid;
    }
    // Ride along the separatrix for a few cycles and average the radius.
    v.reset();
    v.setState (0.0, 0.5 * (lo + hi));
    const long ride = std::max (long (3.0 * fs / f0), 64L);
    double rs = 0;
    for (long n = 0; n < ride; ++n)
    {
        v.process (0.0);
        rs += v.radius();
    }
    return rs / ride;
}

// ---------------------------------------------------------------------------------------------
// T3: discrete cycle placement across pitch & sample rate
// ---------------------------------------------------------------------------------------------
/// True if f0/fs is within `cents` of one of the three grid resonances 1/6, 1/4, 1/3 (see T3b).
bool nearLockingRatio (double ratio, double cents)
{
    for (double q : { 3.0, 4.0, 6.0 })
        if (std::abs (1200.0 * std::log2 (ratio * q)) < cents)
            return true;
    return false;
}

void testDiscretePlacement()
{
    std::printf ("\n[T3] ZDF trapezoid: cycle radii vs f0 / fs  (rho = 0.5, mu = 0.05, warp-compensated)\n");
    const double rho = 0.5, mu = 0.05;
    const auto cref = designCoefficients (rho, 1.0, mu);
    const auto outerRef = continuousCycle (cref, 1.0, +1, turnsFor (mu * 0.75));
    const auto innerRef = continuousCycle (cref, rho, -1, turnsFor (mu * 0.1875));
    std::printf ("  continuous reference mean radius: outer %.6f  inner %.6f\n", outerRef.meanRadius,
                 innerRef.meanRadius);
    std::printf ("  %-6s %-6s | %-10s %-9s %-9s %-9s %-5s %-6s | %-10s %-9s | %-10s\n", "fs", "f0", "outer r",
                 "d", "cents", "itersAvg", "max", "bisect", "inner r", "d", "outer(nocomp)");

    const double rates[] = { 44100, 48000, 96000 };
    const double freqs[] = { 20, 100, 440, 2000, 5000, 8000, 12000, 16000 };
    for (double fs : rates)
        for (double f0 : freqs)
        {
            if (f0 > 0.45 * fs)
                continue;
            const auto s = discreteStable (fs, f0, rho, mu, true);
            const auto snc = discreteStable (fs, f0, rho, mu, false);
            const double u = discreteUnstable (fs, f0, rho, mu);
            const bool resonant = nearLockingRatio (f0 / fs, 50.0);
            std::printf ("  %-6.0f %-6.0f | %-10.6f %-+9.1e %-9.3f %-9.2f %-5d %-6ld | %-10.6f %-+9.1e | %-10.6f%s\n",
                         fs, f0, s.meanRadius, s.meanRadius - outerRef.meanRadius, s.freqCentsErr, s.meanIters,
                         s.maxIters, s.bisections, u, u - innerRef.meanRadius, snc.meanRadius,
                         resonant ? "  <- locked (f0/fs in {1/6,1/4,1/3}, see T3b)" : "");
            if (! resonant)
            {
                // Away from the three grid resonances, first-order averaging is exact at any f0 (T-002 §1.3).
                CHECK (std::abs (s.meanRadius - outerRef.meanRadius) < 0.01, "outer radius drift fs=%g f0=%g", fs, f0);
                CHECK (std::abs (u - innerRef.meanRadius) < 0.02, "inner radius drift fs=%g f0=%g", fs, f0);
                CHECK (std::abs (s.freqCentsErr) < 0.5, "pitch error %.3f c fs=%g f0=%g", s.freqCentsErr, fs, f0);
            }
            else
            {
                // Locked: level within the measured +-0.7 dB centre-of-tongue envelope, pitch exactly rational.
                CHECK (std::abs (db (s.meanRadius)) < 0.7, "locked level off fs=%g f0=%g", fs, f0);
            }
            CHECK (s.maxIters <= 4, "Newton needed %d iterations fs=%g f0=%g", s.maxIters, fs, f0);
            CHECK (s.bisections == 0, "%ld bisection fallbacks on a clean orbit fs=%g f0=%g", s.bisections, fs, f0);
        }
}

// ---------------------------------------------------------------------------------------------
// T3b: phase locking to the sample grid at f0/fs in {1/6, 1/4, 1/3}
// ---------------------------------------------------------------------------------------------
// The per-step energy change k (x0+x1)(f(x0)+f(x1)) has only *even* harmonics of the orbit phase up to
// 6 theta (f is odd, degree 5). Sampling aliases one of them onto DC iff 2 j theta = 0 mod 2pi for
// some j <= 3, i.e. f0/fs in {1/6, 1/4, 1/3} below Nyquist/0.45. Only there does averaging break.
struct LockResult
{
    double meanR = 0, ripple = 0, centsErr = 0;
};

LockResult measureLock (double fs, double f0, double rho, double mu)
{
    QuinticLienardCore<double> v;
    v.prepare (fs);
    v.setFrequency (f0);
    v.setDesign (makeDesign (rho, mu));
    v.setState (0.3, 0.9);
    for (long n = 0; n < long (6 * fs); ++n)
        v.process (0.0);
    const long N = long (4 * fs);
    double rs = 0, rmin = 1e9, rmax = 0, prevX = v.getX(), first = -1, last = -1;
    long crossings = 0;
    for (long n = 0; n < N; ++n)
    {
        const double xv = v.process (0.0);
        const double rr = v.radius();
        rs += rr;
        rmin = std::min (rmin, rr);
        rmax = std::max (rmax, rr);
        if (prevX < 0 && xv >= 0)
        {
            const double tc = double (n - 1) + prevX / (prevX - xv);
            if (first < 0)
                first = tc;
            else
                ++crossings;
            last = tc;
        }
        prevX = xv;
    }
    LockResult r;
    r.meanR = rs / double (N);
    r.ripple = rmax - rmin;
    r.centsErr = 1200.0 * std::log2 (double (crossings) * fs / (last - first) / f0);
    return r;
}

void testGridLocking()
{
    std::printf ("\n[T3b] Grid locking near rational f0/fs (fs 48k, rho 0.5). pitchErr = measured - requested\n");
    std::printf ("  %-5s %-5s %-8s | %-9s %-8s %-8s %-10s\n", "mu", "f0/fs", "detune", "meanR", "dB", "ripple",
                 "pitchErr c");
    struct Ratio { int p, q; bool resonant; };
    const Ratio ratios[] = { { 1, 3, true }, { 1, 4, true }, { 1, 6, true }, { 1, 5, false }, { 2, 7, false },
                             { 3, 8, false }, { 2, 9, false } };
    for (double mu : { 0.05, 0.2 })
        for (const auto& ra : ratios)
            for (double cents : { 0.0, 1.0, 3.0, 10.0, 30.0 })
            {
                const double f0 = 48000.0 * ra.p / ra.q * std::pow (2.0, cents / 1200.0);
                const auto r = measureLock (48000.0, f0, 0.5, mu);
                std::printf ("  %-5.2f %d/%-3d %+6.1fc | %-9.5f %-+8.2f %-8.4f %-+10.4f\n", mu, ra.p, ra.q, cents, r.meanR,
                             db (r.meanR), r.ripple, r.centsErr);
                if (! ra.resonant)
                {
                    CHECK (std::abs (r.meanR - 1.0) < 0.005, "non-resonant ratio %d/%d radius %.4f", ra.p, ra.q, r.meanR);
                    CHECK (std::abs (r.centsErr) < (mu <= 0.05 ? 0.2 : 2.5), "non-resonant ratio %d/%d pitch %.3fc", ra.p,
                           ra.q, r.centsErr);
                }
                else
                {
                    if (cents == 0.0)
                        CHECK (std::abs (db (r.meanR)) < 0.7 && std::abs (r.centsErr) < 1e-3,
                               "exact %d/%d should lock with |level| < 0.7 dB", ra.p, ra.q);
                    // Worst case anywhere in/near the tongue (incl. the secondary locked branch at 1/4).
                    CHECK (std::abs (db (r.meanR)) < 2.5, "locking level excursion %d/%d %+.1fc", ra.p, ra.q, cents);
                }
            }
}

// ---------------------------------------------------------------------------------------------
// T4: solver uniqueness & robustness
// ---------------------------------------------------------------------------------------------
template <typename T>
void stressSolver (const char* label)
{
    std::mt19937_64 rng (1234);
    std::uniform_real_distribution<double> U01 (0.0, 1.0);
    long trials = 0, nonFinite = 0, bisects = 0, unconverged = 0;
    long hist[QuinticLienardCore<T>::kMaxIterations + 1] {};
    int maxIt = 0;
    const double mus[] = { 0.01, 0.05, 0.3, 1.0 };
    const double rhos[] = { 0.1, 0.5, 0.9 };
    const double kappas[] = { 0.0, 10.0 };
    for (double mu : mus)
        for (double rho : rhos)
            for (double kap : kappas)
            {
                QuinticLienardCore<T> v;
                v.prepare (48000.0);
                LienardDesign d;
                d.r1 = rho;
                d.mu = mu;
                d.kappa = kap;
                d.inputGain = 1.0;
                for (int i = 0; i < 20000; ++i)
                {
                    v.setFrequency (20.0 + U01 (rng) * (0.45 * 48000.0 - 20.0));
                    v.setDesign (d);
                    v.setState (T (16 * U01 (rng) - 8), T (16 * U01 (rng) - 8));
                    const double spike = (U01 (rng) < 0.1) ? (2000 * U01 (rng) - 1000) : (2 * U01 (rng) - 1);
                    const T out = v.process (T (spike));
                    ++trials;
                    if (! std::isfinite (double (out)) || ! std::isfinite (double (v.getY())))
                        ++nonFinite;
                    maxIt = std::max (maxIt, v.getLastIterations());
                    ++hist[v.getLastIterations()];
                    bisects += v.getLastBisected() ? 1 : 0;
                    unconverged += v.getLastConverged() ? 0 : 1;
                }
            }
    // NaN / Inf input
    QuinticLienardCore<T> v;
    v.prepare (48000.0);
    v.setState (T (1), T (0));
    v.process (std::numeric_limits<T>::quiet_NaN());
    v.process (std::numeric_limits<T>::infinity());
    const bool nanSafe = std::isfinite (double (v.getX())) && std::isfinite (double (v.getY()));

    std::printf ("  %-6s trials=%ld nonFinite=%ld maxIter=%d solvesWithBisection=%ld unconverged=%ld nanInputSafe=%d\n",
                 label, trials, nonFinite, maxIt, bisects, unconverged, int (nanSafe));
    std::printf ("         iteration histogram:");
    for (int i = 0; i <= maxIt; ++i)
        std::printf (" %d:%ld", i, hist[i]);
    std::printf ("\n");
    CHECK (nonFinite == 0 && nanSafe, "%s produced non-finite state", label);
    CHECK (unconverged == 0, "%s Newton failed to converge in %ld trials", label, unconverged);
    CHECK (maxIt <= 10, "%s stress solve needed %d iterations", label, maxIt);
}

void testSolver()
{
    std::printf ("\n[T4] Implicit solve: uniqueness bound & stress\n");

    // Brief's literal coefficients: min f' = a1 - 9 a3^2/(20 a5) = 4 - 12.5 = -8.5 per unit eps.
    const auto brief = designCoefficients (1.0, 2.0, 1.0);
    std::printf ("  brief min f'(x) per unit eps = %.4f (predicted -8.5) -> unique root for all f0 iff eps < %.4f\n",
                 brief.minSlope(), 2.0 / -brief.minSlope());
    CHECK (std::abs (brief.minSlope() + 8.5) < 1e-12, "min slope formula");

    // Demonstrate non-uniqueness at eps = 0.3, k = 1 (f0 = fs/4): count real roots for a mid b.
    {
        const auto c = designCoefficients (1.0, 2.0, 0.3);
        const double k = 1.0, A = 2.0;
        auto R0 = [&] (double xv) { return A * xv + k * c.f (xv); };
        double locMax = -1e9, locMin = 1e9;
        for (double xv = 0.0; xv < 3.0; xv += 1e-4)
        {
            const double a = R0 (xv - 1e-4), b = R0 (xv), cc = R0 (xv + 1e-4);
            if (b > a && b > cc)
                locMax = b;
            if (b < a && b < cc)
                locMin = b;
        }
        const double bmid = 0.5 * (locMax + locMin);
        int roots = 0;
        for (double xv = -4.0; xv < 4.0; xv += 1e-4)
            if ((R0 (xv) - bmid) * (R0 (xv + 1e-4) - bmid) < 0)
                ++roots;
        std::printf ("  brief eps=0.3 at f0=fs/4: local max %.4f, local min %.4f -> %d real roots for b=%.4f "
                     "(trapezoid map ill-posed)\n",
                     locMax, locMin, roots, bmid);
        CHECK (roots == 3, "expected 3 roots demonstrating non-uniqueness");
    }

    // Normalised design (r2 = 1): min f' = mu [kappa - (rho^4 + 1)/2] >= -mu, so unique for mu < 2/(k/(1+k^2)) ...
    for (double rho : { 0.1, 0.5, 0.9 })
        std::printf ("  normalised rho=%.1f: min f'/mu = %.4f (predicted %.4f)\n", rho,
                     designCoefficients (rho, 1.0, 1.0).minSlope(), -(std::pow (rho, 4) + 1.0) / 2.0);

    stressSolver<double> ("double");
    stressSolver<float> ("float");
}

// ---------------------------------------------------------------------------------------------
// T5: aliasing of the self-oscillation
// ---------------------------------------------------------------------------------------------
struct AliasResult
{
    double worstAliasDbc = -300.0;
    double h3Dbc = -300.0, h5Dbc = -300.0;
};

AliasResult measureAliasing (double baseFs, int os, double f0, double rho, double mu)
{
    const double fs = baseFs * os;
    QuinticLienardCore<double> v;
    v.prepare (fs);
    v.setFrequency (f0);
    v.setDesign (makeDesign (rho, mu));
    v.setState (0.0, 1.0);
    const long settle = long (30.0 / (mu * (1 - rho * rho) * v.getTheta())) + 4096;
    for (long n = 0; n < settle; ++n)
        v.process (0.0);

    const std::size_t N = std::size_t (65536) * std::size_t (os);
    std::vector<std::complex<double>> buf (N);
    for (std::size_t n = 0; n < N; ++n)
    {
        const double t = double (n) / double (N - 1);
        const double w = 0.35875 - 0.48829 * std::cos (2 * kPi * t) + 0.14128 * std::cos (4 * kPi * t)
                         - 0.01168 * std::cos (6 * kPi * t);
        buf[n] = v.process (0.0) * w;
    }
    fft (buf);
    std::vector<double> mag (N / 2);
    for (std::size_t i = 0; i < N / 2; ++i)
        mag[i] = std::abs (buf[i]);

    const double binHz = fs / double (N);
    auto peakNear = [&] (double hz, int halfWidth) {
        const long c = long (std::lround (hz / binHz));
        double m = 0;
        for (long i = std::max (0L, c - halfWidth); i <= std::min (long (N / 2) - 1, c + halfWidth); ++i)
            m = std::max (m, mag[std::size_t (i)]);
        return m;
    };

    // Locate the fundamental precisely (parabolic interpolation on log magnitude).
    long c0 = long (std::lround (f0 / binHz));
    for (long i = c0 - 50; i <= c0 + 50; ++i)
        if (i > 0 && i < long (N / 2) - 1 && mag[std::size_t (i)] > mag[std::size_t (c0)])
            c0 = i;
    const double l = std::log (mag[std::size_t (c0 - 1)]), m0 = std::log (mag[std::size_t (c0)]),
                 r = std::log (mag[std::size_t (c0 + 1)]);
    const double f1 = (double (c0) + 0.5 * (l - r) / (l - 2 * m0 + r)) * binHz;
    const double fund = mag[std::size_t (c0)];

    AliasResult res;
    const double nyq = fs / 2.0, band = baseFs / 2.0;
    for (int n = 2; n <= 41; ++n)
    {
        const double hf = n * f1;
        if (hf < nyq)
        {
            if (n == 3)
                res.h3Dbc = db (peakNear (hf, 3) / fund);
            if (n == 5)
                res.h5Dbc = db (peakNear (hf, 3) / fund);
            continue;
        }
        double folded = std::fmod (hf, fs);
        if (folded > nyq)
            folded = fs - folded;
        if (folded > band)
            continue; // removed by the (ideal) decimation filter
        bool collides = false;
        for (int m = 1; m * f1 < band; ++m)
            if (std::abs (folded - m * f1) < 8 * binHz)
                collides = true;
        if (collides)
            continue;
        res.worstAliasDbc = std::max (res.worstAliasDbc, db (peakNear (folded, 3) / fund));
    }
    return res;
}

void testAliasing()
{
    std::printf ("\n[T5] Aliasing of the latched self-oscillation (base fs 48 kHz, rho = 0.5)\n");
    std::printf ("  first-order prediction (rho=0.5): H3 = mu/32, H5 = mu/48 relative to fundamental\n");
    std::printf ("  %-6s %-5s | %-9s %-9s | %-12s %-12s %-12s\n", "f0", "mu", "H3 dBc", "H5 dBc", "alias@1x",
                 "alias@2x", "alias@4x");
    const double freqs[] = { 1000, 3000, 5000, 7000, 9000, 12000, 15000 };
    for (double mu : { 0.05, 0.3 })
        for (double f0 : freqs)
        {
            const auto a1 = measureAliasing (48000.0, 1, f0, 0.5, mu);
            const auto a2 = measureAliasing (48000.0, 2, f0, 0.5, mu);
            const auto a4 = measureAliasing (48000.0, 4, f0, 0.5, mu);
            std::printf ("  %-6.0f %-5.2f | %-9.1f %-9.1f | %-12.1f %-12.1f %-12.1f\n", f0, mu, a4.h3Dbc, a4.h5Dbc,
                         a1.worstAliasDbc, a2.worstAliasDbc, a4.worstAliasDbc);
            if (f0 == 1000 && mu <= 0.05)
            {
                CHECK (std::abs (a4.h3Dbc - db (mu / 32.0)) < 2.0, "H3 first-order prediction mu=%g", mu);
                CHECK (std::abs (a4.h5Dbc - db (mu / 48.0)) < 2.0, "H5 first-order prediction mu=%g", mu);
            }
            // Report claim: with mu <= 0.05 the un-oversampled core aliases below -40 dBc
            // (H5 itself is only mu/48 = -60 dBc; resonator gain near f0 can lift a fold-back).
            if (mu <= 0.05)
                CHECK (a1.worstAliasDbc < -40.0, "1x alias above -40 dBc at f0=%g mu=%g", f0, mu);
        }
}

// ---------------------------------------------------------------------------------------------
// T6: large transient -> trapezoidal (non-L-stable) Nyquist chatter
// ---------------------------------------------------------------------------------------------
void testSpikes()
{
    std::printf ("\n[T6] Single-sample input spikes into a latched voice (fs 48k, f0 8k, rho 0.5, mu 0.05, g 1)\n");
    std::printf ("  %-8s %-6s | %-9s %-12s %-14s %-8s\n", "spike", "clip", "peak|x|", "maxNyq", "nyqSettle(smp)",
                 "latched");
    for (bool clip : { false, true })
        for (double A : { 1.0, 10.0, 100.0, 1000.0 })
        {
            QuinticLienardCore<double> v;
            v.prepare (48000.0);
            v.setFrequency (8000.0);
            v.setDesign (makeDesign (0.5, 0.05));
            v.setState (0.0, 1.0);
            for (int n = 0; n < 48000; ++n)
                v.process (0.0);
            std::vector<double> xs;
            for (int n = 0; n < 4096; ++n)
            {
                double u = (n == 64) ? A : 0.0;
                if (clip)
                    u = 2.0 * std::tanh (u / 2.0);
                xs.push_back (v.process (u));
            }
            auto nyq = [&] (int s) {
                double acc = 0;
                for (int i = 0; i < 16; ++i)
                    acc += ((i & 1) ? -1.0 : 1.0) * xs[std::size_t (s + i)];
                return std::abs (acc) / 16.0;
            };
            double base = 0;
            for (int s = 0; s < 40; ++s)
                base = std::max (base, nyq (s));
            double peak = 0, maxN = 0;
            int settle = 0;
            for (int s = 64; s + 16 < 4096; ++s)
            {
                peak = std::max (peak, std::abs (xs[std::size_t (s)]));
                const double nv = nyq (s);
                maxN = std::max (maxN, nv);
                if (nv > 2.0 * base + 1e-3)
                    settle = s - 64;
            }
            std::printf ("  %-8.0f %-6s | %-9.3f %-12.4f %-14d %-8d\n", A, clip ? "tanh" : "none", peak, maxN, settle,
                         int (v.radius() > 0.75));
            CHECK (std::isfinite (peak), "spike produced non-finite output");
        }
}

// ---------------------------------------------------------------------------------------------
// T7: steady-tone ignition threshold closed form
// ---------------------------------------------------------------------------------------------
void testIgnitionThreshold()
{
    std::printf ("\n[T7] Steady-tone ignition threshold  U_th = (mu/g) max s[(rho^2-s^2)(1-s^2)]  (f0 440, fs 48k)\n");
    const double fs = 48000.0, f0 = 440.0, mu = 0.05, g = 1.0;
    for (double rho : { 0.3, 0.5, 0.7 })
    {
        const double Uth = steadyToneIgnitionThreshold (rho, mu, 0.0, g);
        bool latched[2] {};
        int idx = 0;
        for (double factor : { 0.85, 1.15 })
        {
            QuinticLienardCore<double> v;
            v.prepare (fs);
            v.setFrequency (f0);
            v.setDesign (makeDesign (rho, mu, 0.0, g));
            for (long n = 0; n < long (4 * fs); ++n)
                v.process (factor * Uth * std::sin (2 * kPi * f0 * n / fs));
            for (long n = 0; n < long (3 * fs); ++n)
                v.process (0.0);
            latched[idx++] = v.radius() > 0.5 * (1 + rho);
        }
        std::printf ("  rho=%.1f  U_th=%.5f (%.1f dBFS @ g=1)  0.85*U_th latched=%d  1.15*U_th latched=%d\n", rho, Uth,
                     db (Uth), int (latched[0]), int (latched[1]));
        CHECK (! latched[0] && latched[1], "ignition threshold prediction wrong for rho=%g", rho);
    }
}

// ---------------------------------------------------------------------------------------------
// T8: quench (saddle-node) release time
// ---------------------------------------------------------------------------------------------
void testQuench()
{
    std::printf ("\n[T8] Quench release: kappa = Delta + dk.  Bottleneck predicts ~1/(2 mu m sqrt(dk)) cycles\n");
    const double rho = 0.5, mu = 0.05, fs = 48000.0, f0 = 440.0;
    const double Delta = saddleNodeKappa (rho, 1.0), m = 0.5 * (1 + rho * rho);
    std::printf ("  Delta = %.5f, m = %.4f\n", Delta, m);
    std::printf ("  %-9s | %-12s %-12s\n", "dk/Delta", "cycles(meas)", "bottleneck(pred)");
    for (double rel : { 0.01, 0.1, 1.0, 10.0, 100.0, 1000.0 })
    {
        const double dk = rel * Delta;
        QuinticLienardCore<double> v;
        v.prepare (fs);
        v.setFrequency (f0);
        v.setDesign (makeDesign (rho, mu, Delta + dk));
        v.setState (0.0, 1.0);
        long n = 0;
        while (v.radius() > 0.5 * rho && n < long (600 * fs))
        {
            v.process (0.0);
            ++n;
        }
        const double cycles = n * f0 / fs;
        std::printf ("  %-9.2f | %-12.1f %-12.1f\n", rel, cycles, 1.0 / (2 * mu * m * std::sqrt (dk)));
    }
}

// ---------------------------------------------------------------------------------------------
// T9: CPU
// ---------------------------------------------------------------------------------------------
template <typename T>
void benchmark (const char* label)
{
    constexpr int voices = int (kMaxVoices);
    const double fs = 48000.0;
    std::vector<QuinticLienardCore<T>> bank (voices);
    for (int i = 0; i < voices; ++i)
    {
        bank[std::size_t (i)].prepare (fs);
        bank[std::size_t (i)].setFrequency (110.0 * std::pow (2.0, i / 4.0));
        bank[std::size_t (i)].setDesign (makeDesign (0.5, 0.05, 0.0, 1.0));
        if (i % 3 == 0)
            bank[std::size_t (i)].setState (T (0), T (1)); // a third of the voices latched
    }
    std::mt19937 rng (7);
    std::normal_distribution<float> noise (0.0f, 0.05f);
    constexpr int block = 256;
    const int blocks = int (10 * fs / block);
    std::vector<T> in (block), out (block);
    double sink = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
    {
        for (auto& s : in)
            s = T (noise (rng));
        std::fill (out.begin(), out.end(), T (0));
        for (auto& v : bank)
            for (int n = 0; n < block; ++n)
                out[std::size_t (n)] += v.process (in[std::size_t (n)]);
        sink += double (out[0]);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double sec = std::chrono::duration<double> (t1 - t0).count();
    const double voiceSamples = double (blocks) * block * voices;
    const double nsPer = 1e9 * sec / voiceSamples;
    const double pctStereo = 100.0 * nsPer * 1e-9 * voices * 2 * fs;
    std::printf ("  %-6s scalar: %.2f ns/voice-sample -> 24 voices stereo @48k = %.2f%% of one core (sink %.1e)\n",
                 label, nsPer, pctStereo, sink);
}

void testCpu()
{
    std::printf ("\n[T9] CPU (scalar reference implementation, -O2, no SIMD across voices)\n");
    benchmark<float> ("float");
    benchmark<double> ("double");
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter want { argc, argv };
    std::printf ("IGNITION / Family 143 validation harness (T-001 / T-002)\n");
    std::printf ("telemetry frame size: %zu bytes\n", sizeof (IgnitionTelemetryFrame));
    if (want ("T1")) testAveraging();
    if (want ("T2")) testContinuous();
    if (want ("T3")) testDiscretePlacement();
    if (want ("T3b")) testGridLocking();
    if (want ("T4")) testSolver();
    if (want ("T5")) testAliasing();
    if (want ("T6")) testSpikes();
    if (want ("T7")) testIgnitionThreshold();
    if (want ("T8")) testQuench();
    if (want ("T9")) testCpu();
    return sousa::test::summarise();
}

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-007 research tool (not built by CMake): construct real ±1 (Littlewood) kernels, measure worst-case magnitude
// ripple on a dense grid, and optimise them by iterated local search. Produced phantom_littlewood_bank.h
// (via littlewood_genbank.cpp).
//
//   clang++ -std=c++20 -O3 -march=native -Wno-unused-function littlewood_search.cpp -o littlewood_search
//   ./littlewood_search base                       # random / Rudin-Shapiro / Legendre / chirp-sign baselines
//   ./littlewood_search opt N rounds seed kick over > ils_N.txt
//        e.g. opt 64 100000 7 3 8 | opt 512 5000 7 8 4 | opt 2048 600 11 16 4 | opt 4096 150 7 24 4
//
// ILS objective: sum over an (over * N)-point grid of (r + 1/r - 2)^q, r = |H|^2 / N (log-symmetric, punishes
// notches and peaks alike), staged q = 1, 2, 4, 8, 16, Legendre start; the best-ripple stage is printed as SEQ.
// `anneal` is kept for reference only: it ran too hot and was worse than ILS (T-007 report §2.2).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

using cd = std::complex<double>;
static const double PI = 3.14159265358979323846;

static void fft (std::vector<cd>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2 * PI / double (len);
        for (size_t i = 0; i < n; i += len)
            for (size_t j = 0; j < len / 2; ++j)
            {
                cd w = std::polar (1.0, ang * double (j));
                cd u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
            }
    }
}

struct Stats { double maxdB, mindB, ppdB, merit, gdStdNorm; };

static Stats measure (const std::vector<int>& e, size_t M)
{
    const size_t N = e.size();
    std::vector<cd> a (M), b (M);
    for (size_t k = 0; k < N; ++k) { a[k] = e[k]; b[k] = double (k) * e[k]; }
    fft (a); fft (b);
    double mx = 0, mn = 1e300;
    // group delay tau = Re( B / A ) where B = sum k h_k e^{-iwk}
    double gsum = 0, gsum2 = 0;
    for (size_t m = 0; m <= M / 2; ++m)
    {
        double mag = std::abs (a[m]) / std::sqrt (double (N));
        mx = std::max (mx, mag); mn = std::min (mn, mag);
        double tau = (b[m] / a[m]).real();
        gsum += tau; gsum2 += tau * tau;
    }
    double cnt = double (M / 2 + 1);
    double gmean = gsum / cnt, gstd = std::sqrt (std::max (0.0, gsum2 / cnt - gmean * gmean));
    double s = 0;
    for (size_t u = 1; u < N; ++u) { long c = 0; for (size_t k = 0; k + u < N; ++k) c += e[k] * e[k + u]; s += double (c) * double (c); }
    double F = double (N) * double (N) / (2 * s);
    return { 20 * std::log10 (mx), 20 * std::log10 (mn), 20 * std::log10 (mx / mn), F, gstd / double (N) };
}

// ---- constructions ----
static std::vector<int> rudinShapiro (size_t N)
{
    std::vector<int> p { 1 }, q { 1 };
    while (p.size() < N)
    {
        std::vector<int> np (p), nq (p);
        for (int v : q) { np.push_back (v); nq.push_back (-v); }
        p = np; q = nq;
    }
    p.resize (N); return p;
}
static bool isPrime (long n) { if (n < 2) return false; for (long d = 2; d * d <= n; ++d) if (n % d == 0) return false; return true; }
static std::vector<int> legendreRotAppend (size_t N, double rot, double appendFrac)
{
    long p = long (std::round (double (N) / (1.0 + appendFrac)));
    while (! isPrime (p)) --p;
    std::vector<int> L (p);
    for (long k = 0; k < p; ++k)
    {
        if (k == 0) { L[k] = 1; continue; }
        long r = 1, b = k % p, ex = (p - 1) / 2; // Euler criterion
        while (ex) { if (ex & 1) r = r * b % p; b = b * b % p; ex >>= 1; }
        L[k] = (r == 1) ? 1 : -1;
    }
    long sh = long (std::round (rot * double (p)));
    std::vector<int> e (N);
    for (size_t k = 0; k < N; ++k) e[k] = L[(k + sh) % p];
    return e;
}
static std::vector<int> chirpSign (size_t N, double alpha, double phi)
{
    std::vector<int> e (N);
    for (size_t k = 0; k < N; ++k) { double c = std::cos (alpha * PI * double (k) * double (k) / double (N) + phi); e[k] = c >= 0 ? 1 : -1; }
    return e;
}
static std::vector<int> randomSigns (size_t N, std::mt19937_64& rng)
{
    std::vector<int> e (N); for (auto& v : e) v = (rng() & 1) ? 1 : -1; return e;
}

// ---- local search: simulated annealing on sum |ln(|S|^2/N)|^p over grid of M points (half-circle) ----
static std::vector<int> anneal (std::vector<int> e, size_t M, int p, long iters, double T0, std::mt19937_64& rng)
{
    const size_t N = e.size();
    const size_t H = M / 2 + 1;
    std::vector<float> cr (M), ci (M);
    for (size_t m = 0; m < M; ++m) { cr[m] = float (std::cos (2 * PI * double (m) / double (M))); ci[m] = float (-std::sin (2 * PI * double (m) / double (M))); }
    std::vector<double> Sr (H), Si (H);
    {
        std::vector<cd> a (M); for (size_t k = 0; k < N; ++k) a[k] = e[k]; fft (a);
        for (size_t m = 0; m < H; ++m) { Sr[m] = a[m].real(); Si[m] = a[m].imag(); }
    }
    const double invN = 1.0 / double (N);
    // log-symmetric deviation: r + 1/r - 2 ~ (ln r)^2 near r = 1, punishes notches and peaks alike.
    auto term = [&] (double re, double im) {
        double r = (re * re + im * im) * invN + 1e-9;
        double d = r + 1.0 / r - 2.0, out = d;
        for (int i = 1; i < p; ++i) out *= d;
        return out;
    };
    std::vector<double> T (H);
    double obj = 0; for (size_t m = 0; m < H; ++m) { T[m] = term (Sr[m], Si[m]); obj += T[m]; }
    std::uniform_int_distribution<size_t> pick (0, N - 1);
    std::uniform_real_distribution<double> U (0, 1);
    std::vector<int> best = e; double bestObj = obj;
    for (long it = 0; it < iters; ++it)
    {
        double Tt = T0 * (1.0 - double (it) / double (iters));
        size_t k = pick (rng);
        double d = -2.0 * e[k];
        double nobj = 0; size_t idx = 0;
        for (size_t m = 0; m < H; ++m) { nobj += term (Sr[m] + d * cr[idx], Si[m] + d * ci[idx]); idx += k; if (idx >= M) idx -= M; }
        double delta = (nobj - obj) / obj;
        if (delta < 0 || (Tt > 0 && U (rng) < std::exp (-delta / Tt)))
        {
            idx = 0;
            for (size_t m = 0; m < H; ++m) { Sr[m] += d * cr[idx]; Si[m] += d * ci[idx]; idx += k; if (idx >= M) idx -= M; }
            e[k] = -e[k]; obj = nobj;
            if (obj < bestObj) { bestObj = obj; best = e; }
        }
        // idx stepping uses k*m mod M: recompute correctly
    }
    return best;
}

// Iterated local search: first-improvement single-flip descent on sum (r + 1/r - 2)^q, then kick (flip `kick`
// random bits) and re-descend; keep the best. Objective evaluated incrementally on an M-point grid.
struct Ils
{
    size_t N, M, H; int q;
    std::vector<double> cr, ci, Sr, Si, T;
    std::vector<int> e; double obj = 0;
    Ils (std::vector<int> e0, size_t M_, int q_) : N (e0.size()), M (M_), H (M_ / 2 + 1), q (q_), e (std::move (e0))
    {
        cr.resize (M); ci.resize (M);
        for (size_t m = 0; m < M; ++m) { cr[m] = std::cos (2 * PI * double (m) / double (M)); ci[m] = -std::sin (2 * PI * double (m) / double (M)); }
        rebuild();
    }
    double term (double re, double im) const
    {
        double r = (re * re + im * im) / double (N) + 1e-9, d = r + 1.0 / r - 2.0, out = d;
        for (int i = 1; i < q; ++i) out *= d;
        return out;
    }
    void rebuild()
    {
        std::vector<cd> a (M); for (size_t k = 0; k < N; ++k) a[k] = e[k]; fft (a);
        Sr.resize (H); Si.resize (H); T.resize (H); obj = 0;
        for (size_t m = 0; m < H; ++m) { Sr[m] = a[m].real(); Si[m] = a[m].imag(); T[m] = term (Sr[m], Si[m]); obj += T[m]; }
    }
    double trial (size_t k) const
    {
        double d = -2.0 * e[k], s = 0; size_t idx = 0;
        for (size_t m = 0; m < H; ++m) { s += term (Sr[m] + d * cr[idx], Si[m] + d * ci[idx]); idx += k; if (idx >= M) idx -= M; }
        return s;
    }
    void flip (size_t k)
    {
        double d = -2.0 * e[k]; size_t idx = 0; obj = 0;
        for (size_t m = 0; m < H; ++m) { Sr[m] += d * cr[idx]; Si[m] += d * ci[idx]; idx += k; if (idx >= M) idx -= M; T[m] = term (Sr[m], Si[m]); obj += T[m]; }
        e[k] = -e[k];
    }
    void descend (std::mt19937_64& rng)
    {
        std::vector<size_t> order (N); for (size_t k = 0; k < N; ++k) order[k] = k;
        bool improved = true;
        while (improved)
        {
            improved = false;
            std::shuffle (order.begin(), order.end(), rng);
            for (size_t k : order) { double t = trial (k); if (t < obj * (1 - 1e-12)) { flip (k); improved = true; } }
        }
    }
};

static std::vector<int> ils (std::vector<int> e, size_t M, int q, int rounds, int kick, std::mt19937_64& rng)
{
    Ils s (std::move (e), M, q);
    s.descend (rng);
    std::vector<int> best = s.e; double bestObj = s.obj;
    std::uniform_int_distribution<size_t> pick (0, s.N - 1);
    for (int r = 0; r < rounds; ++r)
    {
        s.e = best; s.rebuild();
        for (int j = 0; j < kick; ++j) s.flip (pick (rng));
        s.descend (rng);
        if (s.obj < bestObj) { bestObj = s.obj; best = s.e; }
    }
    return best;
}

int main (int argc, char** argv)
{
    std::mt19937_64 rng (12345);
    const size_t Ms = 65536;
    std::string mode = argc > 1 ? argv[1] : "base";
    if (mode == "opt")
    {
        // opt N itersPerStage seed  -> staged annealing q = 2, 4, 8 from best Legendre start
        size_t N = std::strtoul (argv[2], nullptr, 10);
        long iters = std::strtol (argv[3], nullptr, 10);
        rng.seed (std::strtoul (argv[4], nullptr, 10));
        double bestpp = 1e9; std::vector<int> e;
        for (double r = 0; r < 1; r += 0.01) for (double af : { 0.0, 0.03, 0.06, 0.09 }) { auto c = legendreRotAppend (N, r, af); auto st = measure (c, 4 * N); if (st.ppdB < bestpp) { bestpp = st.ppdB; e = c; } }
        auto t0 = std::chrono::steady_clock::now();
        int kick = argc > 5 ? std::atoi (argv[5]) : 4;
        size_t over = argc > 6 ? std::strtoul (argv[6], nullptr, 10) : 8;
        std::vector<int> bestE = e; double bestPP = measure (e, Ms).ppdB;
        for (int q : { 1, 2, 4, 8, 16 })
        {
            e = ils (e, over * N, q, int (iters), kick, rng);
            auto st = measure (e, Ms);
            if (st.ppdB < bestPP) { bestPP = st.ppdB; bestE = e; }
            std::printf ("N=%zu q=%2d: max %+6.3f min %+7.3f pp %6.3f dB F %5.2f gdStd/N %.3f\n", N, q, st.maxdB, st.mindB, st.ppdB, st.merit, st.gdStdNorm);
            std::fflush (stdout);
        }
        double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        e = bestE;
        std::printf ("time %.1fs best pp %.3f dB\nSEQ %zu ", secs, bestPP, N);
        for (size_t k = 0; k < N; k += 4) { int v = 0; for (int b = 0; b < 4; ++b) v |= (e[k + b] > 0 ? 1 : 0) << b; std::printf ("%x", v); }
        std::printf ("\n");
        return 0;
    }
    for (size_t N : { 64, 128, 256, 512, 1024, 2048 })
    {
        if (mode == "base")
        {
            // random baseline (median over 50 seeds)
            std::vector<double> pp, mxv, mnv, Fv;
            for (int s = 0; s < 50; ++s) { auto st = measure (randomSigns (N, rng), Ms); pp.push_back (st.ppdB); mxv.push_back (st.maxdB); mnv.push_back (st.mindB); Fv.push_back (st.merit); }
            std::sort (pp.begin(), pp.end()); std::sort (mxv.begin(), mxv.end()); std::sort (mnv.begin(), mnv.end()); std::sort (Fv.begin(), Fv.end());
            std::printf ("N=%5zu random(median/50): max %+6.2f min %+7.2f pp %6.2f dB  F %.2f\n", N, mxv[25], mnv[25], pp[25], Fv[25]);
            auto pr = [&] (const char* name, const std::vector<int>& e) { auto st = measure (e, Ms); std::printf ("        %-26s max %+6.2f min %+7.2f pp %6.2f dB  F %5.2f gdStd/N %.3f\n", name, st.maxdB, st.mindB, st.ppdB, st.merit, st.gdStdNorm); };
            pr ("Rudin-Shapiro", rudinShapiro (N));
            // best rotated Legendre + append
            double bestpp = 1e9; std::vector<int> bestL;
            for (double r = 0; r < 1; r += 0.01) for (double af : { 0.0, 0.03, 0.06, 0.09 }) { auto e = legendreRotAppend (N, r, af); auto st = measure (e, 4 * N); if (st.ppdB < bestpp) { bestpp = st.ppdB; bestL = e; } }
            pr ("Legendre rot+append(best)", bestL);
            double bpc = 1e9; std::vector<int> bc; double ba = 0;
            for (double a = 0.25; a <= 2.0; a += 0.01) for (double ph = 0; ph < PI; ph += PI / 16) { auto e = chirpSign (N, a, ph); auto st = measure (e, 4 * N); if (st.ppdB < bpc) { bpc = st.ppdB; bc = e; ba = a; } }
            char buf[64]; std::snprintf (buf, sizeof buf, "chirp-sign(best a=%.2f)", ba);
            pr (buf, bc);
            pr ("chirp-sign a=0.5", chirpSign (N, 0.5, PI / 4));
        }
    }
    return 0;
}

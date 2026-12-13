// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT kernel design (T-007). NOT real-time: allocates, iterates FFTs. Run in prepareToPlay or
// on a background worker; hand the finished float kernel to PhantomEngine::postKernel().
//
// Shapes (see T-007 report §3-§4 for the measurements behind every choice):
//
//   Fall / Rise  Real-valued stationary-phase chirp FIRs. Group delay tau(f) is log-warped between `focusHz`
//                and Nyquist (Fall: highs first, lows last; Rise: lows first, highs last); everything below
//                focusHz shares one delay, so kick/bass fundamentals are moved but not smeared. Designed by
//                alternating projection between {|H| = 1 on a dense grid} and {real, support [0, N)}.
//                Measured worst-case ripple <= 0.11 dB at N = 64 and <= 0.04 dB at N >= 128 (linear warp).
//   Scatter      Noise-like flat kernel: alternating projection with an extra tap-magnitude clamp
//                |h_k| <= 2 / sqrt(N) (keeps the Dirac crest low). ~0.3-0.6 dB ripple.
//   Littlewood   Pure ±1 kernels (Family 076's object): local-search-optimised sign sequences embedded in
//                phantom_littlewood_bank.h. HONEST LABEL: 10-15 dB peak-to-peak magnitude ripple at every
//                practical length (no finite-N ±1 kernel is flat; exhaustive optimum for N <= 28 is >= 4.4 dB).
//                Character / "grain" mode only. Length snaps to the nearest bank length (64 .. 4096).
//
// All kernels are normalised to unit energy (sum h^2 = 1), i.e. 0 dB average power gain.

#pragma once

#include "phantom_littlewood_bank.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numbers>
#include <random>
#include <vector>

namespace sousa::phantom
{

enum class Shape : int
{
    Fall = 0,
    Rise = 1,
    Scatter = 2,
    Littlewood = 3,
    count
};

struct KernelSpec
{
    Shape shape = Shape::Fall;
    double smearMs = 5.0;     ///< kernel support length in ms (dispersion window)
    double focusHz = 80.0;    ///< Fall/Rise: below this frequency the group delay is constant
    double sampleRate = 48000.0;
    std::uint32_t seed = 1;   ///< Scatter: sign/phase seed (L/R decorrelation uses seed, seed + 1)
    std::size_t maxTaps = 4096;

    bool operator== (const KernelSpec&) const = default;
};

/// Magnitude / group-delay summary for the GUI and the tests (computed off the audio thread).
struct KernelResponse
{
    static constexpr int kPoints = 48;   ///< log-spaced 20 Hz .. Nyquist
    float freqHz[kPoints] {};
    float magDb[kPoints] {};             ///< |H| in dB at freqHz (smoothed display curve)
    float groupDelayMs[kPoints] {};      ///< tau at freqHz in ms (for the dispersion display)
    float rippleMaxDb = 0.0f;            ///< worst case over a dense grid (>= 16 x N points, DC..Nyquist)
    float rippleMinDb = 0.0f;
    float diracPeakDb = 0.0f;            ///< max |h_k| in dB (impulse crest reduction)
    std::uint32_t taps = 0;
};

namespace detail
{
    using cd = std::complex<double>;

    inline std::size_t nextPow2 (std::size_t n)
    {
        std::size_t m = 1;
        while (m < n)
            m <<= 1;
        return m;
    }

    inline void fft (std::vector<cd>& a, bool inverse)
    {
        const std::size_t n = a.size();
        for (std::size_t i = 1, j = 0; i < n; ++i)
        {
            std::size_t bit = n >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;
            if (i < j)
                std::swap (a[i], a[j]);
        }
        for (std::size_t len = 2; len <= n; len <<= 1)
        {
            const double ang = (inverse ? 2.0 : -2.0) * std::numbers::pi / double (len);
            const cd wl = std::polar (1.0, ang);
            for (std::size_t i = 0; i < n; i += len)
            {
                cd w = 1.0;
                for (std::size_t j = 0; j < len / 2; ++j)
                {
                    const cd u = a[i + j], v = a[i + j + len / 2] * w;
                    a[i + j] = u + v;
                    a[i + j + len / 2] = u - v;
                    w *= wl;
                }
            }
        }
        if (inverse)
            for (auto& x : a)
                x /= double (n);
    }

    inline void normaliseEnergy (std::vector<double>& h)
    {
        double e = 0.0;
        for (double v : h)
            e += v * v;
        if (e > 0.0)
        {
            const double g = 1.0 / std::sqrt (e);
            for (auto& v : h)
                v *= g;
        }
    }

    /// Unit-modulus target spectrum from a group-delay profile, then alternating projection.
    inline std::vector<double> designChirp (std::size_t N, bool fall, double focusHz, double fs, int iters)
    {
        const std::size_t M = nextPow2 (8 * N);
        const double nyq = 0.5 * fs;
        const double fFocus = std::clamp (focusHz, 1.0, 0.5 * nyq);
        const double margin = std::max (2.0, 0.06 * double (N));
        const double tLo = margin, tHi = double (N) - margin;
        // Linear in frequency above the focus corner (a log warp sounds "musical" but bunches the fast
        // high-frequency sweep into a few taps: measured ~10 dB less Dirac crest reduction, T-007 §3.3).
        auto tau = [&] (double w) {
            const double f = w / std::numbers::pi * nyq;
            const double u = f <= fFocus ? 0.0 : (f - fFocus) / (nyq - fFocus);
            return fall ? tHi - (tHi - tLo) * u : tLo + (tHi - tLo) * u;
        };
        std::vector<cd> H (M);
        const double dw = 2.0 * std::numbers::pi / double (M);
        // A real filter has a real Nyquist response, so the total phase phi(pi) should be a multiple of pi;
        // otherwise forcing H[M/2] real leaves a local defect that the projection converges on slowly
        // (measured 0.45 dB outliers). Shift the whole delay profile by < 1 sample to land on k * pi.
        double phiTotal = 0.0;
        for (std::size_t m = 1; m <= M / 2; ++m)
            phiTotal += 0.5 * (tau (double (m - 1) * dw) + tau (double (m) * dw)) * dw;
        const double tauShift = (std::round (phiTotal / std::numbers::pi) * std::numbers::pi - phiTotal) / std::numbers::pi;
        double phi = 0.0;
        H[0] = 1.0;
        for (std::size_t m = 1; m <= M / 2; ++m)
        {
            phi += (0.5 * (tau (double (m - 1) * dw) + tau (double (m) * dw)) + tauShift) * dw;
            H[m] = std::polar (1.0, -phi);
        }
        H[M / 2] = H[M / 2].real() >= 0.0 ? 1.0 : -1.0;
        for (std::size_t m = 1; m < M / 2; ++m)
            H[M - m] = std::conj (H[m]);

        std::vector<double> h (N);
        for (int it = 0;; ++it)
        {
            std::vector<cd> a = H;
            fft (a, true);
            for (std::size_t k = 0; k < N; ++k)
                h[k] = a[k].real();
            if (it == iters)
                break;
            std::vector<cd> b (M);
            for (std::size_t k = 0; k < N; ++k)
                b[k] = h[k];
            fft (b, false);
            for (std::size_t m = 0; m < M; ++m)
            {
                const double r = std::abs (b[m]);
                H[m] = r > 1e-12 ? b[m] / r : cd (1.0, 0.0);
            }
        }
        normaliseEnergy (h);
        return h;
    }

    /// Noise-like flat kernel with tap clamp |h_k| <= c / sqrt(N).
    inline std::vector<double> designScatter (std::size_t N, std::uint32_t seed, double c, int iters)
    {
        const std::size_t M = nextPow2 (8 * N);
        std::mt19937 rng (seed * 2654435761u + 12345u);
        const double s = 1.0 / std::sqrt (double (N)), lim = c * s;
        std::vector<double> h (N);
        for (auto& v : h)
            v = (rng() & 1u) ? s : -s;
        for (int it = 0; it < iters; ++it)
        {
            std::vector<cd> b (M);
            for (std::size_t k = 0; k < N; ++k)
                b[k] = h[k];
            fft (b, false);
            for (auto& x : b)
            {
                const double r = std::abs (x);
                x = r > 1e-12 ? x / r : cd (1.0, 0.0);
            }
            fft (b, true);
            for (std::size_t k = 0; k < N; ++k)
                h[k] = std::clamp (b[k].real(), -lim, lim);
        }
        normaliseEnergy (h);
        return h;
    }

    /// Nearest bank entry in log terms, not above maxTaps (the shortest entry if none fits).
    inline const LittlewoodEntry& littlewoodEntry (std::size_t wantN, std::size_t maxTaps) noexcept
    {
        const LittlewoodEntry* best = nullptr;
        double bestDist = 1e300;
        for (const auto& e : kLittlewoodBank)
        {
            if (e.length > maxTaps)
                continue;
            const double d = std::fabs (std::log (double (e.length) / double (std::max<std::size_t> (wantN, 1))));
            if (d < bestDist)
            {
                bestDist = d;
                best = &e;
            }
        }
        return best != nullptr ? *best : kLittlewoodBank[0];
    }

    inline std::vector<double> littlewood (std::size_t wantN, std::size_t maxTaps)
    {
        const auto& e = littlewoodEntry (wantN, maxTaps);
        std::vector<double> h (e.length);
        const double s = 1.0 / std::sqrt (double (e.length));
        for (std::size_t k = 0; k < e.length; ++k)
            h[k] = littlewoodSign (e, k) > 0 ? s : -s;
        return h;
    }
} // namespace detail

/// Kernel length in taps for a spec (before Littlewood snapping). >= 16, <= maxTaps.
inline std::size_t kernelLength (const KernelSpec& s)
{
    const double n = std::round (s.smearMs * 1e-3 * s.sampleRate);
    return std::size_t (std::clamp (n, 16.0, double (s.maxTaps)));
}

/// Length of the kernel designKernel() actually returns (Littlewood snaps to a bank length).
inline std::size_t designedLength (const KernelSpec& s)
{
    const std::size_t n = kernelLength (s);
    return s.shape == Shape::Littlewood ? detail::littlewoodEntry (n, s.maxTaps).length : n;
}

/// Design a kernel (double precision internally, float output). Not real-time safe.
inline std::vector<float> designKernel (const KernelSpec& s)
{
    const std::size_t N = kernelLength (s);
    std::vector<double> h;
    switch (s.shape)
    {
        case Shape::Fall:
            h = detail::designChirp (N, true, s.focusHz, s.sampleRate, 60);
            break;
        case Shape::Rise:
            h = detail::designChirp (N, false, s.focusHz, s.sampleRate, 60);
            break;
        case Shape::Scatter:
            h = detail::designScatter (N, s.seed, 2.0, 300);
            break;
        case Shape::Littlewood:
        case Shape::count:
            h = detail::littlewood (N, s.maxTaps);
            break;
    }
    return std::vector<float> (h.begin(), h.end());
}

/// Dense-grid analysis of a kernel (magnitude ripple, Dirac crest, display curves). Not real-time safe.
inline KernelResponse analyseKernel (const std::vector<float>& h, double sampleRate)
{
    KernelResponse r;
    const std::size_t N = h.size();
    r.taps = std::uint32_t (N);
    const std::size_t M = std::max<std::size_t> (detail::nextPow2 (16 * N), 16384);
    std::vector<detail::cd> a (M), b (M);
    double pk = 0.0;
    for (std::size_t k = 0; k < N; ++k)
    {
        a[k] = h[k];
        b[k] = double (k) * h[k];
        pk = std::max (pk, std::fabs (double (h[k])));
    }
    detail::fft (a, false);
    detail::fft (b, false);
    double mx = 0.0, mn = 1e300;
    for (std::size_t m = 0; m <= M / 2; ++m)
    {
        const double v = std::abs (a[m]);
        mx = std::max (mx, v);
        mn = std::min (mn, v);
    }
    auto toDb = [] (double v) { return float (20.0 * std::log10 (std::max (v, 1e-12))); };
    r.rippleMaxDb = toDb (mx);
    r.rippleMinDb = toDb (mn);
    r.diracPeakDb = toDb (pk);
    const double nyq = 0.5 * sampleRate;
    for (int i = 0; i < KernelResponse::kPoints; ++i)
    {
        const double f = 20.0 * std::pow (nyq / 20.0, double (i) / double (KernelResponse::kPoints - 1));
        const std::size_t m = std::min<std::size_t> (M / 2, std::size_t (std::llround (f / nyq * double (M / 2))));
        r.freqHz[i] = float (f);
        r.magDb[i] = toDb (std::abs (a[m]));
        const double tau = std::abs (a[m]) > 1e-9 ? (b[m] / a[m]).real() : 0.0;
        r.groupDelayMs[i] = float (tau / sampleRate * 1e3);
    }
    return r;
}

} // namespace sousa::phantom

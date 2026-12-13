// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tiny shared helpers for the standalone DSP validation harnesses (no framework dependencies).

#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace sousa::test
{

inline int gFailures = 0;
inline int gChecks = 0;

#define CHECK(cond, ...)                             \
    do                                               \
    {                                                \
        ++::sousa::test::gChecks;                    \
        if (! (cond))                                \
        {                                            \
            ++::sousa::test::gFailures;              \
            std::printf ("  ** FAIL: " __VA_ARGS__); \
            std::printf ("\n");                      \
        }                                            \
    } while (0)

inline constexpr double kPi = std::numbers::pi;

inline double db (double v) { return 20.0 * std::log10 (std::max (v, 1e-300)); }

/// In-place radix-2 FFT (size must be a power of two).
inline void fft (std::vector<std::complex<double>>& a)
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
        const auto w = std::polar (1.0, -2.0 * kPi / double (len));
        for (std::size_t i = 0; i < n; i += len)
        {
            std::complex<double> wn (1.0);
            for (std::size_t j = 0; j < len / 2; ++j)
            {
                const auto u = a[i + j];
                const auto v = a[i + j + len / 2] * wn;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                wn *= w;
            }
        }
    }
}

/// 4-term Blackman-Harris window value at n of N.
inline double blackmanHarris (std::size_t n, std::size_t N)
{
    const double t = double (n) / double (N - 1);
    return 0.35875 - 0.48829 * std::cos (2 * kPi * t) + 0.14128 * std::cos (4 * kPi * t)
           - 0.01168 * std::cos (6 * kPi * t);
}

/// Section filter: `harness T3 T4` runs only those sections; no args runs everything.
struct SectionFilter
{
    int argc;
    char** argv;
    bool operator() (const char* id) const
    {
        if (argc < 2)
            return true;
        for (int i = 1; i < argc; ++i)
            if (std::string (argv[i]) == id)
                return true;
        return false;
    }
};

inline int summarise()
{
    std::printf ("\n%d / %d checks passed\n", gChecks - gFailures, gChecks);
    return gFailures == 0 ? 0 : 1;
}

} // namespace sousa::test

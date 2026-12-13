// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX tank (T-015): 48 delay lines, block lower-triangular (non-normal) feedback, per-sample.
//
// Per sample (y = the oldest sample of each line, read before it is overwritten):
//   core  (32): x_i = g_i y_i;  passive damping one-pole  z_i = (1-a_i) x_i + k_i s_i,  s_i <- a_i s_i + k_i x_i
//               write  U z  +  (1/2) sign_i beta1_{i&7} y1_{i&7}  +  direct input
//   S1    (8):  write  H8 (alpha1 o y1)  +  P (beta0 o y0)
//   S0    (8):  write  H8 (alpha0 o y0)  +  swell input
//   out L/R  =  c_L . z,  c_R . z
// with g_i = exp(-ln1000 m_i / (fs T60)) (Decay), alpha = exp(-ln1000 m / (fs Ts)), beta = sqrt(1 - alpha^2) (Swell),
// and the one-pole fitted per line so the loop gain at 5 kHz decays with T60 * hfRatio (Damping; Jot-style).
//
// Guarantee (rigorous, delay-independent, automation-independent). The damping filter is realised as the symmetric
// state-space map [s'; z] = [a k; k 1-a] [s; x], k = sqrt(a(1-a)), whose matrix has eigenvalues {0, 1}: it is a
// contraction for EVERY a in [0, 1), so s'^2 + z^2 <= s^2 + x^2 even while a changes. With g = max g_i and
// a1 = max alpha1 over the parameter ranges, Young's inequality on the two cross terms (core write, S1 write) gives,
// for zero input and every sample,
//     Delta (p0 E_S0 + p1 E_S1 + E_core + mu |s|^2) <= 0,   mu = 1/g^2, p1 = 2/(1-g^2), p0 > p1 (1+a1^2)/(1-a1^2)
// (E = sum of squares of a stage's delay-line contents). Nothing here depends on the delay lengths or on how the
// gains move, so the tank cannot explode under any automation; B8 checks the inequality sample by sample.
// (Contrast: normalising by the numerical radius w(A) <= r < 1 guarantees ||A^k|| <= 2 r^k only for equal delays and
// a frozen matrix. Unequal delays or switching matrices can diverge; B4 reproduces both counterexamples.)

#pragma once

#include "bloom_topology.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sousa::bloom
{

class BloomTank
{
public:
    static constexpr double kDampRefHz = 5000.0;

    BloomTank() noexcept : layers (makeScattering()), hScale (hadamard8Scale())
    {
        const float inv32 = float (1.0 / std::sqrt (32.0)), inv8 = float (1.0 / std::sqrt (8.0));
        for (int i = 0; i < kCoreLines; ++i)
        {
            const int p = (i * 13) % kCoreLines; // permuted Walsh rows: orthogonal, unaligned with the butterflies
            inL[std::size_t (i)] = walsh (5, p) * inv32;
            inR[std::size_t (i)] = walsh (10, p) * inv32;
            outL[std::size_t (i)] = walsh (19, p) * inv32;
            outR[std::size_t (i)] = walsh (12, p) * inv32;
            shear[std::size_t (i)] = 0.5f * shearCoreSign (i);
        }
        for (int j = 0; j < kSwellWidth; ++j)
        {
            const int p = (j * 3 + 1) & 7;
            swL[std::size_t (j)] = walsh (3, p) * inv8;
            swR[std::size_t (j)] = walsh (6, p) * inv8;
        }
    }

    /// Allocates. `t60Max` / `tsMax` are the parameter limits used for the certificate.
    void prepare (double sampleRate, double t60Max, double tsMax)
    {
        fs = sampleRate;
        delays = designDelays (fs);
        long total = 0;
        auto place = [&] (int line, int m) {
            base[std::size_t (line)] = total;
            len[std::size_t (line)] = m;
            total += m;
        };
        for (int i = 0; i < kCoreLines; ++i)
            place (i, delays.core[std::size_t (i)]);
        for (int j = 0; j < kSwellWidth; ++j)
            place (kCoreLines + j, delays.s0[std::size_t (j)]);
        for (int j = 0; j < kSwellWidth; ++j)
            place (kCoreLines + kSwellWidth + j, delays.s1[std::size_t (j)]);
        buffer.assign (std::size_t (total), 0.0f);

        const double gMax = std::exp (-kLn1000 * delays.maxCore() / (fs * t60Max));
        const double aMax = std::exp (-kLn1000 * delays.minS1() / (fs * tsMax));
        // alpha1 <= the alpha of the SHORTEST S1 line at the longest swell RT: shorter lines recirculate more per pass
        certificate = makeCertificate (gMax, aMax);
        reset();
    }

    void reset() noexcept
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        pos.fill (0);
        lpState.fill (0.0f);
        energyAcc.fill (0.0f);
    }

    /// Recomputes every per-line gain. Control rate (only when Decay / Swell / Damping moved). No allocation.
    void setDecay (double t60, double ts, double hfRatio) noexcept
    {
        const double cw = std::cos (2.0 * std::numbers::pi * std::min (kDampRefHz, 0.45 * fs) / fs);
        maxLoopGain = 0.0;
        for (int i = 0; i < kCoreLines; ++i)
        {
            const double m = delays.core[std::size_t (i)] / fs;
            const double g = std::exp (-kLn1000 * m / t60);
            const double rho = std::exp (-kLn1000 * m * (1.0 / hfRatio - 1.0) / t60); // loop gain ratio at 5 kHz
            double a = 0.0;
            const double r2 = rho * rho;
            if (r2 < 0.999999)
            {
                const double p = 1.0 - r2 * cw, q = 1.0 - r2;
                a = std::clamp ((p - std::sqrt (std::max (0.0, p * p - q * q))) / q, 0.0, 0.999);
            }
            gain[std::size_t (i)] = float (g);
            lpA[std::size_t (i)] = float (a);
            lpB[std::size_t (i)] = float (1.0 - a);
            lpK[std::size_t (i)] = float (std::sqrt (a * (1.0 - a)) * (1.0 - 1.0e-6));
            maxLoopGain = std::max (maxLoopGain, g);
        }
        for (int j = 0; j < kSwellWidth; ++j)
        {
            const double a0 = std::exp (-kLn1000 * delays.s0[std::size_t (j)] / (fs * ts));
            const double a1 = std::exp (-kLn1000 * delays.s1[std::size_t (j)] / (fs * ts));
            alpha0[std::size_t (j)] = float (a0);
            alpha1[std::size_t (j)] = float (a1);
            beta0[std::size_t (j)] = float (std::sqrt (std::max (0.0, 1.0 - a0 * a0)) * (1.0 - 1.0e-7));
            beta1[std::size_t (j)] = float (std::sqrt (std::max (0.0, 1.0 - a1 * a1)) * (1.0 - 1.0e-7));
            maxLoopGain = std::max ({ maxLoopGain, a0, a1 });
        }
    }

    /// One sample. core*/swell* are the wet inputs routed to the core (direct) and to S0 (bloom).
    inline void tick (float coreInL, float coreInR, float swellInL, float swellInR, float& wetL, float& wetR, bool meterEnergy) noexcept
    {
        float* const buf = buffer.data();
        float z[kCoreLines], y0[kSwellWidth], y1[kSwellWidth];
        for (int i = 0; i < kCoreLines; ++i)
        {
            const float y = buf[base[std::size_t (i)] + pos[std::size_t (i)]];
            if (meterEnergy)
                energyAcc[std::size_t (i)] += y * y;
            const float x = gain[std::size_t (i)] * y;
            const float s = lpState[std::size_t (i)];
            z[i] = lpB[std::size_t (i)] * x + lpK[std::size_t (i)] * s;
            lpState[std::size_t (i)] = lpA[std::size_t (i)] * s + lpK[std::size_t (i)] * x;
        }
        for (int j = 0; j < kSwellWidth; ++j)
        {
            y0[j] = buf[base[std::size_t (kCoreLines + j)] + pos[std::size_t (kCoreLines + j)]];
            y1[j] = buf[base[std::size_t (kCoreLines + kSwellWidth + j)] + pos[std::size_t (kCoreLines + kSwellWidth + j)]];
            if (meterEnergy)
            {
                energyAcc[std::size_t (kCoreLines + j)] += y0[j] * y0[j];
                energyAcc[std::size_t (kCoreLines + kSwellWidth + j)] += y1[j] * y1[j];
            }
        }

        float oL = 0.0f, oR = 0.0f;
        for (int i = 0; i < kCoreLines; ++i)
        {
            oL += outL[std::size_t (i)] * z[i];
            oR += outR[std::size_t (i)] * z[i];
        }
        wetL = oL;
        wetR = oR;

        // core write: U z + shear from S1 + direct input
        scatter (layers, z);
        for (int i = 0; i < kCoreLines; ++i)
            z[i] += shear[std::size_t (i)] * beta1[std::size_t (i & 7)] * y1[i & 7]
                    + inL[std::size_t (i)] * coreInL + inR[std::size_t (i)] * coreInR;

        // S1 write: H8 (alpha1 o y1) + P (beta0 o y0)
        float w1[kSwellWidth], w0[kSwellWidth];
        for (int j = 0; j < kSwellWidth; ++j)
        {
            w1[j] = alpha1[std::size_t (j)] * y1[j];
            w0[j] = alpha0[std::size_t (j)] * y0[j];
        }
        hadamard8 (w1, hScale);
        hadamard8 (w0, hScale);
        for (int j = 0; j < kSwellWidth; ++j)
        {
            w1[shearSwellTarget (j)] += beta0[std::size_t (j)] * y0[j];
            w0[j] += swL[std::size_t (j)] * swellInL + swR[std::size_t (j)] * swellInR;
        }

        for (int i = 0; i < kCoreLines; ++i)
            write (i, z[i]);
        for (int j = 0; j < kSwellWidth; ++j)
        {
            write (kCoreLines + j, w0[j]);
            write (kCoreLines + kSwellWidth + j, w1[j]);
        }
    }

    //==============================================================================
    const DelaySet& getDelays() const noexcept { return delays; }
    const Certificate& getCertificate() const noexcept { return certificate; }
    const GivensLayers& getScattering() const noexcept { return layers; }
    double loopGain() const noexcept { return maxLoopGain; }
    float coreGain (int i) const noexcept { return gain[std::size_t (i)]; }
    float swellAlpha (int stage, int j) const noexcept { return (stage == 0 ? alpha0 : alpha1)[std::size_t (j)]; }
    float swellBeta (int stage, int j) const noexcept { return (stage == 0 ? beta0 : beta1)[std::size_t (j)]; }
    float dampingCoeff (int i) const noexcept { return lpA[std::size_t (i)]; }
    const std::array<float, kCoreLines>& outputTaps (int ch) const noexcept { return ch == 0 ? outL : outR; }
    const std::array<float, kCoreLines>& inputTaps (int ch) const noexcept { return ch == 0 ? inL : inR; }
    const std::array<float, kSwellWidth>& swellTaps (int ch) const noexcept { return ch == 0 ? swL : swR; }
    float shearCoeff (int i) const noexcept { return shear[std::size_t (i)]; }
    float hadamardScale() const noexcept { return hScale; }

    /// Mean-square line outputs accumulated since the last call (lines 0..31 core, 32..39 S0, 40..47 S1); resets.
    void takeEnergies (std::array<float, kTotalLines>& out) noexcept
    {
        out = energyAcc;
        energyAcc.fill (0.0f);
    }

    /// Test only (O(total delay)): stage energies and the Lyapunov function of the certificate.
    struct StageEnergy
    {
        double s0 = 0.0, s1 = 0.0, core = 0.0, filter = 0.0;
    };
    StageEnergy stageEnergy() const noexcept
    {
        StageEnergy e;
        auto sum = [this] (int line) {
            double acc = 0.0;
            for (long k = 0; k < len[std::size_t (line)]; ++k)
            {
                const double v = buffer[std::size_t (base[std::size_t (line)] + k)];
                acc += v * v;
            }
            return acc;
        };
        for (int i = 0; i < kCoreLines; ++i)
        {
            e.core += sum (i);
            e.filter += double (lpState[std::size_t (i)]) * lpState[std::size_t (i)];
        }
        for (int j = 0; j < kSwellWidth; ++j)
        {
            e.s0 += sum (kCoreLines + j);
            e.s1 += sum (kCoreLines + kSwellWidth + j);
        }
        return e;
    }
    double lyapunov() const noexcept
    {
        const auto e = stageEnergy();
        return certificate.p0 * e.s0 + certificate.p1 * e.s1 + e.core + certificate.mu * e.filter;
    }

private:
    inline void write (int line, float v) noexcept
    {
        auto& p = pos[std::size_t (line)];
        buffer[std::size_t (base[std::size_t (line)] + p)] = v;
        if (++p == len[std::size_t (line)])
            p = 0;
    }

    double fs = 48000.0;
    GivensLayers layers;
    float hScale;
    DelaySet delays {};
    Certificate certificate {};
    double maxLoopGain = 0.0;

    std::vector<float> buffer;
    std::array<long, kTotalLines> base {};
    std::array<int, kTotalLines> len {}, pos {};

    std::array<float, kCoreLines> gain {}, lpA {}, lpB {}, lpK {}, lpState {};
    std::array<float, kCoreLines> inL {}, inR {}, outL {}, outR {}, shear {};
    std::array<float, kSwellWidth> alpha0 {}, alpha1 {}, beta0 {}, beta1 {}, swL {}, swR {};
    std::array<float, kTotalLines> energyAcc {};
};

} // namespace sousa::bloom

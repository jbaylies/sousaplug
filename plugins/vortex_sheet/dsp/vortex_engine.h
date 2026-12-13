// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VORTEX SHEET stereo engine (T-021). Framework-free; owned by VortexSheetProcessor. Latency 1.5 ms (fixed).
//
//   10 x 10 XY rotor sheet (vortex_lattice.h), one fixed-point Langevin tick every P = round(fs / 1500) samples
//     Heat -> T, Flow -> lattice time per second, Spin -> torque on the top row
//     smoothed phasor field M_x (time constant 3 lattice units) -> steering direction v_x and |grad theta_x|
//
//   per channel:  in ─┬─ raw ring (latency-aligned dry, bit-exact path) ──────────────────────────────── dry ──┐
//                     └─ sanitise + Resonance feedback ─ s_0 ─ AP ─ s_1 ─ AP ─ ... ─ AP ─ s_9                    │
//                        the "dispersion sheet" F(n, m) = s_m(t - n): delay n (samples) x allpass depth m        │
//   per pickup k (3 per side, fixed lattice sites):                                                              │
//        y_k = (1 / pi) sum_{j=1..6} [ F(c - j/6 a_k v_k) - F(c + j/6 a_k v_k) ] / j                              │
//     the discrete short directional Hilbert transform H_{v, a} of Family 083 on the sheet, centred at             │
//     c = (n0 = latency, m0 = 4.5), along the rotor direction v_k, with the Lipschitz horizon                      │
//        a_k = min(aMax, a* / (|grad theta_k| + eps))                                                             │
//   wet = Width(mean of the side's y_k) ─► equal-power Mix with the dry ◄──────────────────────────────────────────┘
//        ─► Output gain ─► bypass crossfade (20 ms, to the latency-aligned dry) ─► out
//
// What the readout does (vortex_validation X5-X7 measure each claim):
//  * F is, per frequency, a plane wave e^{-i(w n + beta(w) m)} on the (n, m) sheet, beta = the allpass phase lag per
//    stage. Along v the Hilbert kernel multiplies it by (2i / pi) sum_j sin(j delta k.v) / j with k = (w, beta(w)):
//    ~ +-i (a 90 degree quadrature shift) where |k.v| is large, and a NOTCH where v is perpendicular to k(w).
//  * So the steering angle places a moving notch (plus comb teeth) in the spectrum, and mixing with the dry adds the
//    phaser notches of the quadrature/allpass phase. A rotor that winds +2 pi sweeps the perpendicular notch DOWN
//    through the band twice, a -2 pi winding sweeps it UP twice: the barberpole direction is the topological charge.
//  * Cold sheet: one coherent, slowly turning direction (Spin) with spin-wave ripple -- a liquid barberpole phaser,
//    near-mono. Hot sheet: free vortices drift sideways (direction set by their charge under Spin) through the left
//    and the right pickups -- rips that cross the stereo field, wide and decorrelated.
//
// Bounds (no L2 explosion, no clicks):
//  * every tap is a bilinear (convex) read of the sheet, whose every point has unit-modulus frequency response
//    (allpasses and delays), so at frozen time |Y_k(w)| <= (2 / pi) H_6 = 1.56 for ANY direction field and horizon:
//    the discrete readout has no singular gain to suppress, with or without the clamp (X6).
//  * what the Family 083 scaling a <= a* / Lip(v) controls here is the tap MOTION. A tap at j/6 a v moves at
//    (j/6) |d(a v)/dt| <= |a'| + a |v'|, and next to a core moving at speed u, |v'| <= u |grad theta|, so
//    a |v'| <= a* u |grad theta| / (|grad theta| + eps) < a* u: the Doppler of every tap stays bounded however sharp
//    the core is (X7 measures it against the unclamped readout).
//  * Resonance feeds the pickup average back BEFORE the wet makeup, through a soft clip x / sqrt(1 + x^2) (slope <= 1,
//    |.| < 1) with gain <= 0.55: frozen-time loop gain <= 0.55 x 1.56 = 0.86 < 1, and bounded under any modulation.
//  * The horizon is also slew-limited (4 lattice units per lattice time unit): that bounds the |a'| term, which the
//    Lipschitz scaling does not.
//
// Threads: prepare() message thread (allocates); setParameter() / process() audio thread (no allocation, no locks);
// telemetry().tryPop() GUI thread. MeteringSnapshot (optional) is max-merged per process() call.

#pragma once

#include "vortex_lattice.h"
#include "vortex_params.h"
#include "vortex_telemetry.h"

#include <sousa_dsp/real_fft.h>
#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>

namespace sousa::vortex
{

class VortexEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<VortexTelemetryFrame, 32>;

    static constexpr double kTickHz = 1500.0;        ///< lattice tick rate (P = round(fs / 1500) samples)
    static constexpr double kGamma = 0.3;            ///< Langevin friction (lattice units)
    static constexpr double kSmoothUnits = 3.0;      ///< phasor-field smoothing time constant (lattice time units)
    static constexpr double kOmegaMax = 0.15;        ///< drive rate at Spin 100 % (rad per lattice time unit)
    static constexpr double kLatencyMs = 1.5;
    static constexpr int kTaps = 6;                  ///< Hilbert taps per side of the centre
    static constexpr double kHorizonLo = 0.25;       ///< aMax at Horizon 0 % (lattice units)
    static constexpr double kHorizonHi = 4.0;        ///< aMax at Horizon 100 %
    static constexpr double kLipschitz = 1.5;        ///< a*: horizon = a* / (|grad theta| + eps) when below aMax
    static constexpr double kEps = 0.05;
    static constexpr double kHorizonSlew = 4.0;      ///< max |da/dt| (lattice units per lattice time unit)
    static constexpr int kSurfaces = 10;             ///< allpass depths m = 0..9
    static constexpr double kStageCentre = 4.5;
    static constexpr double kFeedbackMax = 0.55;
    static constexpr double kPreRollUnits = 300.0;   ///< lattice time run at reset so the sheet starts in equilibrium
    static constexpr double kParamStep = 1.0 / 64.0; ///< Heat / Flow / Spin smoothing per tick (exact: deterministic)
    static constexpr float kMakeup = 2.2f;           ///< wet makeup: pink-noise wet RMS ~ input RMS on a cold sheet
    static constexpr double kHeatComp = 0.6;         ///< + level compensation 1 + 0.6 heat^1.8 (hot: shorter horizons)
    static constexpr int kRipFrames = 28;            ///< rip = a pickup turning by more than pi within 28 frames (~150 ms)
    static constexpr int kFftSize = 2048;

    VortexEngine() : ring (std::make_unique<TelemetryRing>())
    {
        for (int i = 0; i < params::count; ++i)
            target[std::size_t (i)] = params::spec (i).defaultValue;
    }

    /// Allocates. Message thread, audio stopped.
    void prepare (double sampleRate)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        tickPeriod = std::max (1, int (std::lround (fs / kTickHz)));
        latency = std::max (4, int (std::lround (kLatencyMs * 1.0e-3 * fs)));

        std::size_t len = 1;
        while (len < std::size_t (2 * latency + 8))
            len <<= 1;
        ringLen = len;
        ringMask = std::uint32_t (len - 1);
        for (auto& c : chans)
        {
            c.surf.assign (len * std::size_t (kSurfaces), 0.0f);
            c.raw.assign (len, 0.0f);
        }

        fft.prepare (std::size_t (kFftSize));
        fftIn.assign (std::size_t (kFftSize), 0.0f);
        fftRe.assign (std::size_t (kFftSize / 2 + 1), 0.0f);
        fftIm.assign (std::size_t (kFftSize / 2 + 1), 0.0f);
        specBuf.assign (std::size_t (kFftSize), 0.0f);
        hann.resize (std::size_t (kFftSize));
        for (int i = 0; i < kFftSize; ++i)
            hann[std::size_t (i)] = float (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / double (kFftSize)));
        const double binHz = fs / kFftSize;
        for (std::size_t b = 0; b < kSpectrumBands; ++b)
        {
            const double lo = kSpectrumLoHz * std::pow (double (kSpectrumHiHz) / kSpectrumLoHz, double (b) / kSpectrumBands);
            const double hi = kSpectrumLoHz * std::pow (double (kSpectrumHiHz) / kSpectrumLoHz, double (b + 1) / kSpectrumBands);
            bandLo[b] = std::clamp (int (std::floor (lo / binHz)), 1, kFftSize / 2);
            bandHi[b] = std::clamp (int (std::ceil (hi / binHz)), bandLo[b] + 1, kFftSize / 2 + 1);
        }

        for (int i = 0; i < params::count; ++i)
        {
            const double ms = params::spec (i).smoothingMs;
            ctlCoeff[std::size_t (i)] = ms > 0.0 ? 1.0 - std::exp (-double (tickPeriod) / (ms * 1.0e-3 * fs)) : 1.0;
        }
        mixCoeff = perSampleCoeff (params::spec (params::mix).smoothingMs * 1.0e-3, fs);
        gainCoeff = perSampleCoeff (params::spec (params::outputDb).smoothingMs * 1.0e-3, fs);
        bypassStep = float (1.0 / std::max (1.0, params::kBypassFadeMs * 1.0e-3 * fs));
        ripCoeff = 1.0 - std::exp (-double (kFrameSamples) / (2.0 * fs)); // ~2 s window
        corrDecay = std::exp (-double (kFrameSamples) / (0.3 * fs));
        densCoeff = 1.0 - std::exp (-double (kFrameSamples) / (0.1 * fs));
        gainWin = std::max (16, int (std::lround (0.005 * fs)));

        prepared = true;
        reset();
    }

    /// Clears all audio state; restarts the sheet deterministically (ordered, seeded) and pre-rolls it to equilibrium
    /// at the current Heat; every smoother jumps to its target. Message thread.
    void reset() noexcept
    {
        for (auto& c : chans)
        {
            std::fill (c.surf.begin(), c.surf.end(), 0.0f);
            std::fill (c.raw.begin(), c.raw.end(), 0.0f);
            c.ap.fill (0.0f);
            c.fb = 0.0f;
        }
        pos = 0;

        for (int i = 0; i < params::count; ++i)
            smooth[std::size_t (i)] = double (target[std::size_t (i)]);
        mixTargets (target[params::mix]);
        dryG = dryT;
        wetG = wetT;
        gain = gainT = dbToGain (target[params::outputDb]);
        bypassMix = bypassTarget() ? 1.0f : 0.0f;

        lat.reset();
        for (int i = 0; i < kSites; ++i)
        {
            mRe[std::size_t (i)] = 1.0f;
            mIm[std::size_t (i)] = 0.0f;
        }
        heatS = smooth[params::heat];
        flowS = smooth[params::flow];
        spinS = smooth[params::spin] * 0.01;
        updateLatticeControls();
        {
            // pre-roll in lattice time (independent of the sample rate): the sheet starts thermalised at this Heat
            LatticeParams p = latticeParams();
            p.h = 0.05;
            const auto c = p.coefficients();
            const double a = smoothAlpha (p.h);
            for (int n = 0; n < int (kPreRollUnits / p.h); ++n)
            {
                lat.step (c);
                updateField (a);
            }
            lat.rescaleVelocities (p.h, hStep); // hand over to the audio-rate tick at the same temperature
            hUsed = hStep;
        }
        topPhase = bottomPhase = 0.0;
        for (auto& pk : pick)
            pk = {};
        for (auto& h : ripHist)
            h.fill (0.0f);
        ripHistPos = 0;
        ripCool.fill (0);
        ripRate = 0.0;
        unwrapped.fill (0.0f);
        lastAngle.fill (0.0f);
        tickPos = 0;
        applyTick (true);
        for (std::size_t k = 0; k < std::size_t (kPickups); ++k)
            lastAngle[k] = pick[k].angle; // the rip detector starts from the current pose (no phantom first turn)
        corrLL = corrRR = corrLR = 0.0;

        frame = {};
        framePos = 0;
        frameCount = 0;
        specPos = 0;
        std::fill (specBuf.begin(), specBuf.end(), 0.0f);
        sumIn = sumOut = sumWet = sumLL = sumRR = sumLR = 0.0;
        winIn = winWet = 0.0;
        winPos = 0;
        maxTapSpeed = 0.0f;
        maxWetGain = 0.0f;
        densitySmooth = -1.0;
    }

    /// Display-unit value (params::kSpecs). Audio thread; just sets a target.
    void setParameter (int index, float value) noexcept
    {
        if (index < 0 || index >= params::count)
            return;
        const float v = params::legalise (index, value);
        target[std::size_t (index)] = v;
        if (index == params::mix)
            mixTargets (v);
        else if (index == params::outputDb)
            gainT = dbToGain (v);
    }

    float getParameter (int index) const noexcept { return target[std::size_t (index)]; }
    void setHostBypassed (bool b) noexcept { hostBypassed = b; }
    void setMeteringSnapshot (MeteringSnapshot* snapshot) noexcept { meters = snapshot; }
    TelemetryRing& telemetry() noexcept { return *ring; }

    int latencySamples() const noexcept { return latency; }
    /// Longest tap (2 x latency) plus the Resonance ring-out (loop gain <= 0.88: 60 dB in < 60 loop trips of 2 ms).
    int tailSamples() const noexcept { return 2 * latency + int (std::ceil (0.12 * fs)); }
    double sampleRate() const noexcept { return fs; }
    int latticeTickPeriod() const noexcept { return tickPeriod; }

    //==============================================================================
    // Introspection for the harness and telemetry.
    const XYLattice& lattice() const noexcept { return lat; }
    /// Test hook: false = the unclamped readout (a = aMax everywhere), for the clamp comparison (X7). Never in the plugin.
    void setClampEnabled (bool on) noexcept { clampOn = on; }

    struct PickupState
    {
        float ax = 0.0f, ay = 0.0f;   ///< horizon vector a v (lattice units), current (per-sample interpolated)
        float dax = 0.0f, day = 0.0f; ///< per-sample increment until the next tick
        float angle = 0.0f;           ///< steering angle (rad)
        float horizon = 0.0f;         ///< a (lattice units), at the last tick
        float gradient = 0.0f;        ///< |grad theta| of the smoothed field (rad / site)
    };
    const PickupState& pickup (int k) const noexcept { return pick[std::size_t (k)]; }
    double temperature() const noexcept { return tempT; }
    double latticeRate() const noexcept { return rateK; }
    double latticeStep() const noexcept { return hUsed; } ///< lattice time per tick (h)
    double timeAxisSamples() const noexcept { return dtSamples; } ///< samples per lattice unit along the delay axis
    float allpassCoefficient() const noexcept { return apC; }
    std::complex<float> fieldPhasor (int i) const noexcept { return { mRe[std::size_t (i)], mIm[std::size_t (i)] }; }

    /// Frozen-time response of one pickup's readout (before the wet makeup) at `hz` for a given horizon vector (a v) and
    /// the current allpass coefficient: the exact transfer function of the bilinear taps (X5 / X6 use it).
    std::complex<double> readoutResponse (double hz, double ax, double ay) const noexcept
    {
        const double w = 2.0 * std::numbers::pi * hz / fs;
        const std::complex<double> z1 = std::polar (1.0, -w);
        const std::complex<double> ap = (double (apC) + z1) / (1.0 + double (apC) * z1);
        auto sheet = [&] (double n, double m) {
            n = std::clamp (n, 0.0, double (2 * latency));
            m = std::clamp (m, 0.0, double (kSurfaces - 1));
            const int i = std::min (int (n), 2 * latency - 1), k = std::min (int (m), kSurfaces - 2);
            const double fn = n - i, fm = m - k;
            const auto d0 = std::polar (1.0, -w * i), d1 = std::polar (1.0, -w * (i + 1));
            const auto s0 = std::pow (ap, k), s1 = s0 * ap;
            return (1 - fm) * ((1 - fn) * d0 + fn * d1) * s0 + fm * ((1 - fn) * d0 + fn * d1) * s1;
        };
        std::complex<double> y (0.0, 0.0);
        for (int j = 1; j <= kTaps; ++j)
        {
            const double dn = double (j) / kTaps * ax * dtSamples, dm = double (j) / kTaps * ay * stageScale();
            y += (sheet (latency - dn, kStageCentre - dm) - sheet (latency + dn, kStageCentre + dm)) / (std::numbers::pi * j);
        }
        return y;
    }

    /// Wet scale applied after the pickup average: makeup x (1 + 0.6 heat^1.8).
    float wetGain() const noexcept { return wetScale; }

    static constexpr double stageScale() noexcept { return kStageCentre / kHorizonHi; } ///< stages per lattice unit

    //==============================================================================
    /// In-place processing. `right == nullptr`: mono (one sheet, all six pickups averaged).
    void process (float* left, float* right, int n) noexcept
    {
        if (! prepared)
            return; // never prepared: pass the input through untouched
        const bool mono = right == nullptr;
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            if (tickPos == 0)
                applyTick (false);
            tickPos = (tickPos + 1) % tickPeriod;

            for (auto& pk : pick)
            {
                pk.ax += pk.dax;
                pk.ay += pk.day;
            }

            const float inL = left[i];
            const float inR = mono ? inL : right[i];
            const std::uint32_t w = pos & ringMask;
            chans[0].raw[w] = inL;
            if (! mono)
                chans[1].raw[w] = inR;
            const float xL = std::isfinite (inL) ? inL : 0.0f;
            const float xR = mono ? xL : (std::isfinite (inR) ? inR : 0.0f);

            dryG = approach (dryG, dryT, mixCoeff);
            wetG = approach (wetG, wetT, mixCoeff);
            gain = approach (gain, gainT, gainCoeff);

            // --- dispersion sheet + directional Hilbert readout ----------------------------------------------------
            float yL, yR;
            if (mono)
            {
                runChain (chans[0], xL, w);
                float s = 0.0f;
                for (int k = 0; k < kPickups; ++k)
                    s += readout (chans[0], pick[std::size_t (k)]);
                const float raw = s / float (kPickups);
                chans[0].fb = raw; // Resonance feeds back the un-made-up readout: loop gain <= 0.55 x 1.56 < 1
                yL = yR = wetScale * raw;
            }
            else
            {
                runChain (chans[0], xL, w);
                runChain (chans[1], xR, w);
                float sl = 0.0f, sr = 0.0f;
                for (int k = 0; k < kPickupsPerSide; ++k)
                {
                    sl += readout (chans[0], pick[std::size_t (k)]);
                    sr += readout (chans[1], pick[std::size_t (k + kPickupsPerSide)]);
                }
                chans[0].fb = sl / float (kPickupsPerSide);
                chans[1].fb = sr / float (kPickupsPerSide);
                yL = wetScale * chans[0].fb;
                yR = wetScale * chans[1].fb;
            }
            ++pos;

            float wL, wR;
            if (mono)
                wL = wR = yL;
            else
            {
                const float m = 0.5f * (yL + yR), sd = 0.5f * widthS * (yL - yR);
                wL = m + sd;
                wR = m - sd;
                sumLL += double (yL) * yL;
                sumRR += double (yR) * yR;
                sumLR += double (yL) * yR;
            }

            // --- latency-aligned dry, mix, output, bypass ----------------------------------------------------------
            const std::uint32_t d = (pos - 1 - std::uint32_t (latency)) & ringMask;
            const float rawL = chans[0].raw[d];
            const float rawR = mono ? rawL : chans[1].raw[d];
            const float dL = std::isfinite (rawL) ? rawL : 0.0f;
            const float dR = std::isfinite (rawR) ? rawR : 0.0f;
            float ol = gain * (dryG * dL + wetG * wL);
            float orr = gain * (dryG * dR + wetG * wR);
            if (dryG == 1.0f && wetG == 0.0f && gain == 1.0f)
            {
                ol = rawL; // Mix 0 %, 0 dB: the input delayed by exactly the reported latency, bit for bit
                orr = rawR;
            }
            const float bt = bypassTarget() ? 1.0f : 0.0f;
            if (bypassMix != bt)
                bypassMix = bt > bypassMix ? std::min (bt, bypassMix + bypassStep) : std::max (bt, bypassMix - bypassStep);
            if (bypassMix >= 1.0f)
            {
                ol = rawL;
                orr = rawR;
            }
            else if (bypassMix > 0.0f)
            {
                ol += bypassMix * (dL - ol);
                orr += bypassMix * (dR - orr);
            }
            left[i] = ol;
            if (! mono)
                right[i] = orr;

            // --- meters / telemetry ---------------------------------------------------------------------------------
            const float outR = mono ? ol : orr;
            inPkL = std::max (inPkL, std::fabs (xL));
            inPkR = std::max (inPkR, std::fabs (xR));
            outPkL = std::max (outPkL, std::fabs (ol));
            outPkR = std::max (outPkR, std::fabs (outR));
            frame.inputPeak = std::max (frame.inputPeak, std::max (std::fabs (xL), std::fabs (xR)));
            frame.outputPeak = std::max (frame.outputPeak, std::max (std::fabs (ol), std::fabs (outR)));
            const double in2 = 0.5 * (double (dL) * dL + double (dR) * dR), wet2 = 0.5 * (double (wL) * wL + double (wR) * wR);
            sumIn += 0.5 * (double (xL) * xL + double (xR) * xR);
            sumOut += 0.5 * (double (ol) * ol + double (outR) * outR);
            sumWet += wet2;
            winIn += in2;
            winWet += wet2;
            if (++winPos == gainWin)
            {
                if (winIn > 1.0e-8 * gainWin)
                    maxWetGain = std::max (maxWetGain, float (std::sqrt (winWet / winIn)));
                winIn = winWet = 0.0;
                winPos = 0;
            }
            specBuf[std::size_t (specPos)] = 0.5f * (wL + wR);
            specPos = (specPos + 1) & (kFftSize - 1);
            if (++framePos == kFrameSamples)
                emitFrame();
        }

        if (meters != nullptr)
        {
            atomicMax (meters->inputPeakL, inPkL);
            atomicMax (meters->inputPeakR, mono ? inPkL : inPkR);
            atomicMax (meters->outputPeakL, outPkL);
            atomicMax (meters->outputPeakR, mono ? outPkL : outPkR);
            meters->activeVoiceOrModeCount.store (std::uint32_t (frame.vortices + frame.antivortices), std::memory_order_relaxed);
        }
    }

private:
    struct Channel
    {
        std::vector<float> surf;            ///< kSurfaces rings of ringLen: surface m at [m * ringLen]
        std::vector<float> raw;             ///< raw input (dry path, bit-exact)
        std::array<float, kSurfaces - 1> ap {}; ///< allpass states
        float fb = 0.0f;                    ///< last wet (Resonance)
    };

    bool bypassTarget() const noexcept { return hostBypassed || target[params::bypass] >= 0.5f; }
    static float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

    static float approach (float v, float t, float coeff, float snap = 1.0e-7f) noexcept
    {
        v += coeff * (t - v);
        return std::abs (t - v) < snap ? t : v;
    }

    static float perSampleCoeff (double seconds, double rate) noexcept
    {
        return seconds <= 0.0 ? 1.0f : float (1.0 - std::exp (-1.0 / (seconds * rate)));
    }

    void mixTargets (float mixPercent) noexcept
    {
        const float m = 0.5f * 3.14159265f * std::clamp (mixPercent * 0.01f, 0.0f, 1.0f);
        dryT = mixPercent <= 0.0f ? 1.0f : (mixPercent >= 100.0f ? 0.0f : std::cos (m));
        wetT = mixPercent <= 0.0f ? 0.0f : (mixPercent >= 100.0f ? 1.0f : std::sin (m));
    }

    /// s_0 = x + Resonance feedback (soft clipped), s_m = AP(s_{m-1}); all ten written at w.
    void runChain (Channel& c, float x, std::uint32_t w) noexcept
    {
        const float f = c.fb;
        const float clipped = f / std::sqrt (1.0f + f * f); // |.| < 1, slope 1 at 0
        float s = x + fbGain * clipped;
        float* surf = c.surf.data();
        surf[w] = s;
        for (int m = 1; m < kSurfaces; ++m)
        {
            // first-order allpass (c + z^-1) / (1 + c z^-1), transposed direct form II
            float& z = c.ap[std::size_t (m - 1)];
            const float y = apC * s + z;
            z = s - apC * y;
            if (std::abs (z) < 1.0e-20f)
                z = 0.0f;
            s = y;
            surf[std::size_t (m) * ringLen + w] = s;
        }
    }

    /// Bilinear read of the sheet at delay n (samples, from the newest sample) and depth m.
    float sheet (const Channel& c, float n, float m) const noexcept
    {
        const float maxN = float (2 * latency);
        n = n < 0.0f ? 0.0f : (n > maxN ? maxN : n);
        m = m < 0.0f ? 0.0f : (m > float (kSurfaces - 1) ? float (kSurfaces - 1) : m);
        int i = int (n), k = int (m);
        if (i > 2 * latency - 1)
            i = 2 * latency - 1;
        if (k > kSurfaces - 2)
            k = kSurfaces - 2;
        const float fn = n - float (i), fm = m - float (k);
        const std::uint32_t r0 = (pos - std::uint32_t (i)) & ringMask, r1 = (pos - std::uint32_t (i + 1)) & ringMask;
        const float* a = c.surf.data() + std::size_t (k) * ringLen;
        const float* b = a + ringLen;
        const float va = a[r0] + fn * (a[r1] - a[r0]);
        const float vb = b[r0] + fn * (b[r1] - b[r0]);
        return va + fm * (vb - va);
    }

    /// One pickup's directional Hilbert readout (before makeup). `pos` already points at the newest written sample.
    float readout (const Channel& c, const PickupState& pk) const noexcept
    {
        constexpr float invPi = 0.318309886183790672f;
        const float tn = pk.ax * float (dtSamples) / float (kTaps);
        const float tm = pk.ay * float (stageScale()) / float (kTaps);
        const float n0 = float (latency), m0 = float (kStageCentre);
        float y = 0.0f;
        for (int j = 1; j <= kTaps; ++j)
        {
            const float dn = float (j) * tn, dm = float (j) * tm;
            y += (sheet (c, n0 - dn, m0 - dm) - sheet (c, n0 + dn, m0 + dm)) * (invPi / float (j));
        }
        return y;
    }

    // NB: readout() is called after runChain() wrote position `pos` but before ++pos; sheet() uses `pos` as delay 0.

    LatticeParams latticeParams() const noexcept
    {
        LatticeParams p;
        p.h = hStep;
        p.J = 1.0;
        p.T = tempT;
        p.gamma = kGamma;
        p.tau = kGamma * double (kSites / kSide) * (spinS * kOmegaMax);
        return p;
    }

    /// Heat / Flow / Spin -> T, lattice rate, h. Only + - x / (deterministic IEEE ops, no contraction): with the integer
    /// lattice, the sheet's trajectory is a pure function of the parameter values and the sample positions of changes.
    void updateLatticeControls() noexcept
    {
        SOUSA_VORTEX_NO_FP_CONTRACT
        const double tc = params::kHeatLo + params::kHeatSpan * (heatS * 0.01);
        tempT = tc * kCriticalT;
        rateK = flowS * (2.0 * 3.14159265358979323846) / kOmegaMax;
        hStep = std::min (0.2, rateK * double (tickPeriod) / fs);
    }

    /// Heat / Flow / Spin smoothing: s += (t - s) / 64 per tick (an exact power of two, no contraction).
    static void smoothLattice (double& s, double t) noexcept
    {
        SOUSA_VORTEX_NO_FP_CONTRACT
        const double d = t - s;
        s = s + d * kParamStep;
        if (std::abs (t - s) < 1.0e-6 * (1.0 + std::abs (t)))
            s = t;
    }

    static double smoothAlpha (double h) noexcept { return h / (kSmoothUnits + 0.5 * h); }

    void updateField (double alpha) noexcept
    {
        const float a = float (alpha);
        for (int i = 0; i < kSites; ++i)
        {
            const std::uint32_t t = lat.theta[std::size_t (i)];
            const float c = float (cosQ30 (t)) * (1.0f / 1073741824.0f), s = float (sinQ30 (t)) * (1.0f / 1073741824.0f);
            mRe[std::size_t (i)] += a * (c - mRe[std::size_t (i)]);
            mIm[std::size_t (i)] += a * (s - mIm[std::size_t (i)]);
        }
    }

    /// arg(M_b conj M_a): the wrapped angle difference of the smoothed field from site a to site b.
    float fieldDiff (int a, int b) const noexcept
    {
        const float ar = mRe[std::size_t (a)], ai = mIm[std::size_t (a)], br = mRe[std::size_t (b)], bi = mIm[std::size_t (b)];
        return std::atan2 (bi * ar - br * ai, br * ar + bi * ai);
    }

    /// Lattice-rate control: parameter smoothing, one lattice tick, field update, pickup horizon targets.
    void applyTick (bool force) noexcept
    {
        for (int i = 0; i < params::count; ++i)
        {
            auto& s = smooth[std::size_t (i)];
            const double t = target[std::size_t (i)];
            if (force)
                s = t;
            else if (s != t)
            {
                if (i == params::heat || i == params::flow || i == params::spin)
                    smoothLattice (s, t);
                else
                {
                    s += ctlCoeff[std::size_t (i)] * (t - s);
                    if (std::abs (t - s) < 1.0e-6 * (1.0 + std::abs (t)))
                        s = t;
                }
            }
        }
        heatS = smooth[params::heat];
        flowS = smooth[params::flow];
        spinS = smooth[params::spin] * 0.01;
        updateLatticeControls();

        if (! force)
        {
            const auto p = latticeParams();
            if (hStep != hUsed)
            {
                lat.rescaleVelocities (hUsed, hStep); // Flow moved: same angular velocities, new tick length
                hUsed = hStep;
            }
            lat.step (p.coefficients());
            updateField (smoothAlpha (hStep));

            // slip meter: accumulated phase of the top (driven) and bottom rows
            double top = 0.0, bot = 0.0;
            for (int x = 0; x < kSide; ++x)
            {
                top += double (lat.vel[std::size_t (site (x, 0))]);
                bot += double (lat.vel[std::size_t (site (x, kSide - 1))]);
            }
            topPhase += top / (kSide * kUnitsPerRad);
            bottomPhase += bot / (kSide * kUnitsPerRad);
        }
        wetScale = float (double (kMakeup) * (1.0 + kHeatComp * std::pow (std::clamp (heatS * 0.01, 0.0, 1.0), 1.8)));

        // audio-side controls
        apCoeffFromTone (smooth[params::toneHz]);
        fbGain = float (kFeedbackMax * std::clamp (smooth[params::resonance] * 0.01, 0.0, 1.0));
        widthS = float (smooth[params::width] * 0.01);
        dtSamples = smooth[params::size] * 1.0e-3 * fs / kHorizonHi;
        aMax = kHorizonLo + (kHorizonHi - kHorizonLo) * std::clamp (smooth[params::horizon] * 0.01, 0.0, 1.0);

        // pickups: steering direction from the smoothed field, Lipschitz horizon from its gradient
        for (int k = 0; k < kPickups; ++k)
        {
            auto& pk = pick[std::size_t (k)];
            const int x = kPickupX[std::size_t (k)], y = kPickupY[std::size_t (k)];
            const int c0 = site (x, y);
            const float re = mRe[std::size_t (c0)], im = mIm[std::size_t (c0)];
            if (re * re + im * im > 1.0e-12f)
                pk.angle = std::atan2 (im, re);
            const float d1 = fieldDiff (c0, site (x + 1, y)), d2 = fieldDiff (site (x - 1, y), c0);
            const float d3 = fieldDiff (c0, site (x, y + 1)), d4 = fieldDiff (site (x, y - 1), c0);
            pk.gradient = std::sqrt (0.5f * (d1 * d1 + d2 * d2 + d3 * d3 + d4 * d4));
            double a = aMax;
            if (clampOn)
                a = std::min (aMax, kLipschitz / (double (pk.gradient) + kEps));
            // the horizon itself moves taps radially: |da/dt| <= kHorizonSlew lattice units per lattice time unit
            // (a vortex crosses about one site per unit, so the clamp still tracks it)
            if (! force)
            {
                const double step = kHorizonSlew * hStep;
                a = std::clamp (a, double (pk.horizon) - step, double (pk.horizon) + step);
            }
            pk.horizon = float (a);
            const float tx = float (a) * std::cos (pk.angle), ty = float (a) * std::sin (pk.angle);
            if (force)
            {
                pk.ax = tx;
                pk.ay = ty;
                pk.dax = pk.day = 0.0f;
            }
            else
            {
                pk.dax = (tx - pk.ax) / float (tickPeriod);
                pk.day = (ty - pk.ay) / float (tickPeriod);
                maxTapSpeed = std::max (maxTapSpeed, std::abs (pk.dax) * float (dtSamples));
            }
        }
    }

    void apCoeffFromTone (double hz) noexcept
    {
        const double t = std::tan (std::numbers::pi * std::min (hz, 0.45 * fs) / fs);
        apC = float ((t - 1.0) / (t + 1.0));
    }

    static void atomicMax (std::atomic<float>& a, float v) noexcept
    {
        float prev = a.load (std::memory_order_relaxed);
        while (v > prev && ! a.compare_exchange_weak (prev, v, std::memory_order_relaxed))
        {
        }
    }

    void computeSpectrum() noexcept
    {
        for (int i = 0; i < kFftSize; ++i)
            fftIn[std::size_t (i)] = specBuf[std::size_t ((specPos + i) & (kFftSize - 1))] * hann[std::size_t (i)];
        fft.forward (fftIn.data(), fftRe.data(), fftIm.data());
        const float scale = 4.0f / (float (kFftSize) * float (kFftSize));
        for (std::size_t b = 0; b < kSpectrumBands; ++b)
        {
            float mx = 0.0f;
            for (int k = bandLo[b]; k < bandHi[b]; ++k)
                mx = std::max (mx, fftRe[std::size_t (k)] * fftRe[std::size_t (k)] + fftIm[std::size_t (k)] * fftIm[std::size_t (k)]);
            const float p = mx * scale;
            const float db = p > 1.0e-14f ? 10.0f * std::log10 (p) : -140.0f;
            frame.spectrum[b] = std::clamp ((db - kSpectrumFloorDb) / -kSpectrumFloorDb, 0.0f, 1.0f);
        }
    }

public:
    /// Plaquette winding map of the raw lattice and the unbound mask (exact integers; telemetry and tests).
    void vortexMap (std::array<float, kPlaquettes>& q, std::array<float, kPlaquettes>& freeMask) const noexcept
    {
        for (int py = 0; py < kPlaqSide; ++py)
            for (int px = 0; px < kPlaqSide; ++px)
                q[std::size_t (py * kPlaqSide + px)] = float (lat.winding (px, py));
        for (int py = 0; py < kPlaqSide; ++py)
            for (int px = 0; px < kPlaqSide; ++px)
            {
                const float v = q[std::size_t (py * kPlaqSide + px)];
                bool bound = false;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const int x = px + dx, y = py + dy;
                        if ((dx != 0 || dy != 0) && x >= 0 && y >= 0 && x < kPlaqSide && y < kPlaqSide)
                            bound = bound || q[std::size_t (y * kPlaqSide + x)] == -v;
                    }
                freeMask[std::size_t (py * kPlaqSide + px)] = (v != 0.0f && ! bound) ? 1.0f : 0.0f;
            }
    }

private:
    void emitFrame() noexcept
    {
        frame.sequence = ++sequence;
        frame.sampleRate = float (fs);
        frame.latencySamples = float (latency);
        frame.heat = float (heatS * 0.01);
        frame.temperature = float (tempT);
        frame.tOverTc = float (tempT / kCriticalT);
        frame.flowHz = float (flowS);
        frame.latticeRate = float (rateK);
        frame.spin = float (spinS);
        frame.horizonMax = float (aMax);
        frame.lipschitz = float (kLipschitz);
        frame.sizeMs = float (smooth[params::size]);
        frame.toneHz = float (smooth[params::toneHz]);
        frame.resonance = float (smooth[params::resonance] * 0.01);
        frame.width = widthS;
        frame.mix = target[params::mix] * 0.01f;

        vortexMap (frame.vortex, frame.vortexFree);
        int nv = 0, na = 0, nf = 0;
        for (std::size_t p = 0; p < std::size_t (kPlaquettes); ++p)
        {
            nv += frame.vortex[p] > 0.0f ? 1 : 0;
            na += frame.vortex[p] < 0.0f ? 1 : 0;
            nf += frame.vortexFree[p] > 0.0f ? 1 : 0;
        }
        frame.vortices = float (nv);
        frame.antivortices = float (na);
        frame.freeVortices = float (nf);
        const double dens = double (nv + na) / kPlaquettes;
        densitySmooth = densitySmooth < 0.0 ? dens : densitySmooth + densCoeff * (dens - densitySmooth);
        frame.vortexDensity = float (densitySmooth);
        frame.bondOrder = float (lat.meanBondCos());

        double cx = 0.0, sy = 0.0;
        for (std::size_t i = 0; i < std::size_t (kSites); ++i)
        {
            const std::uint32_t t = lat.theta[i];
            cx += cosQ30 (t);
            sy += sinQ30 (t);
            frame.theta[i] = float (double (t) * (1.0 / 4294967296.0));
            const float re = mRe[i], im = mIm[i];
            float ang = std::atan2 (im, re) * 0.159154943f;
            if (ang < 0.0f)
                ang += 1.0f;
            frame.field[i] = ang >= 1.0f ? 0.0f : ang;
            frame.coherence[i] = std::min (1.0f, std::sqrt (re * re + im * im));
        }
        frame.magnetisation = float (std::sqrt (cx * cx + sy * sy) / (1073741824.0 * kSites));
        frame.slipTurns = float ((topPhase - bottomPhase) / kTwoPi);

        // rips: a pickup's steering turned by more than pi within kRipFrames frames (unwrapped at frame rate)
        int rips = 0;
        const double frameSec = double (kFrameSamples) / fs;
        for (std::size_t k = 0; k < std::size_t (kPickups); ++k)
        {
            const float d = std::remainder (pick[k].angle - lastAngle[k], 6.2831853f);
            lastAngle[k] = pick[k].angle;
            frame.pickupSpin[k] = float (double (d) / frameSec);
            unwrapped[k] += d;
            auto& h = ripHist[k];
            const float old = h[std::size_t ((ripHistPos + 1) % kRipFrames)];
            h[std::size_t (ripHistPos)] = unwrapped[k];
            if (ripCool[k] > 0)
                --ripCool[k];
            else if (std::abs (unwrapped[k] - old) > 3.14159265f && frameCount >= std::uint32_t (kRipFrames))
            {
                ++rips;
                ripCool[k] = kRipFrames;
            }
        }
        ripHistPos = (ripHistPos + 1) % kRipFrames;
        ripRate += ripCoeff * (double (rips) / frameSec - ripRate);
        frame.ripRate = float (ripRate);
        frame.ripsNow = float (rips);

        int clamped = 0;
        for (std::size_t k = 0; k < std::size_t (kPickups); ++k)
        {
            const auto& pk = pick[k];
            float ang = pk.angle * 0.159154943f;
            if (ang < 0.0f)
                ang += 1.0f;
            frame.pickupAngle[k] = ang >= 1.0f ? 0.0f : ang;
            frame.pickupHorizon[k] = pk.horizon;
            frame.pickupGradient[k] = pk.gradient;
            frame.pickupClamp[k] = aMax > 0.0 ? float (pk.horizon / aMax) : 1.0f;
            clamped += pk.horizon < float (aMax) * 0.999f ? 1 : 0;
        }
        frame.clampActive = float (clamped) / float (kPickups);
        frame.tapSpeed = maxTapSpeed;
        frame.wetGainMax = maxWetGain;

        const double samples = double (kFrameSamples);
        corrLL = corrDecay * corrLL + sumLL; // ~0.3 s exponential window: a steady stereo-coherence meter
        corrRR = corrDecay * corrRR + sumRR;
        corrLR = corrDecay * corrLR + sumLR;
        const double den = std::sqrt (corrLL * corrRR);
        frame.wetCorrelation = den > 1.0e-20 ? float (std::clamp (corrLR / den, -1.0, 1.0)) : 1.0f;
        frame.inputRms = float (std::sqrt (sumIn / samples));
        frame.outputRms = float (std::sqrt (sumOut / samples));
        frame.wetRms = float (std::sqrt (sumWet / samples));
        frame.wetDb = frame.wetRms > 1.0e-6f ? 20.0f * std::log10 (frame.wetRms) : -120.0f;
        frame.bypassed = bypassTarget() ? 1 : 0;
        if (frameCount++ % kSpectrumEvery == 0)
            computeSpectrum();
        ring->tryPush (frame); // drops if the GUI is not draining: never blocks

        frame.inputPeak = frame.outputPeak = 0.0f;
        sumIn = sumOut = sumWet = sumLL = sumRR = sumLR = 0.0;
        maxTapSpeed = 0.0f;
        maxWetGain = 0.0f;
        framePos = 0;
    }

    double fs = 48000.0;
    bool prepared = false, hostBypassed = false, clampOn = true;
    std::array<float, std::size_t (params::count)> target {};
    std::array<double, std::size_t (params::count)> smooth {}, ctlCoeff {};
    int tickPeriod = 32, tickPos = 0, latency = 72;

    // sheet
    XYLattice lat {};
    std::array<float, kSites> mRe {}, mIm {};
    double heatS = 35.0, flowS = 0.4, spinS = 0.3, tempT = 0.5, rateK = 1.0, hStep = 0.01, hUsed = 0.01;
    double topPhase = 0.0, bottomPhase = 0.0;
    std::array<PickupState, kPickups> pick {};
    std::array<std::array<float, kRipFrames>, kPickups> ripHist {};
    std::array<int, kPickups> ripCool {};
    std::array<float, kPickups> unwrapped {}, lastAngle {};
    int ripHistPos = 0;
    double ripRate = 0.0, ripCoeff = 0.01;
    float wetScale = kMakeup;

    // audio
    std::array<Channel, 2> chans {};
    std::size_t ringLen = 0;
    std::uint32_t ringMask = 0, pos = 0;
    float apC = 0.0f, fbGain = 0.0f, widthS = 1.0f;
    double dtSamples = 7.2, aMax = 3.0;

    // per-sample smoothers
    float dryG = 1.0f, wetG = 0.0f, dryT = 1.0f, wetT = 0.0f, gain = 1.0f, gainT = 1.0f;
    float mixCoeff = 0.001f, gainCoeff = 0.001f;
    float bypassMix = 0.0f, bypassStep = 0.001f;

    // telemetry
    MeteringSnapshot* meters = nullptr;
    std::unique_ptr<TelemetryRing> ring;
    VortexTelemetryFrame frame {};
    std::uint32_t sequence = 0, framePos = 0, frameCount = 0;
    double sumIn = 0.0, sumOut = 0.0, sumWet = 0.0, sumLL = 0.0, sumRR = 0.0, sumLR = 0.0;
    double winIn = 0.0, winWet = 0.0, densCoeff = 0.1, densitySmooth = -1.0;
    double corrLL = 0.0, corrRR = 0.0, corrLR = 0.0, corrDecay = 0.98;
    int winPos = 0, gainWin = 240;
    float maxTapSpeed = 0.0f, maxWetGain = 0.0f;
    dsp::RealFft fft;
    std::vector<float> fftIn, fftRe, fftIm, specBuf, hann;
    int specPos = 0;
    std::array<int, kSpectrumBands> bandLo {}, bandHi {};
};

} // namespace sousa::vortex

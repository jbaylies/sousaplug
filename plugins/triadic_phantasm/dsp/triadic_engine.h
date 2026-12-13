// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// TRIADIC PHANTASM stereo engine (T-013). Framework-free; owned by TriadicPhantasmProcessor.
//
// Signal flow (per host sample; reported latency = latencySamples(), ~4.1 ms at 48 kHz, < 5 ms at every rate):
//
//   main L/R ─┬──────────────────────────────── dry delay (exactly latencySamples) ─────────────────────┐
//             └─ Low Cut (2-pole SVF) ─┬─ level detector e_M (floor -80 dBFS) *                         │
//                                      └─ 2x half-band up ─► history M ─┐                                 │
//   sidechain ─── Low Cut ─────────────┬─ level detector e_S (floor -50 dBFS: the cross-mode gate)        │
//   (optional)                         └─ 2x half-band up ─► history S ─┤                                 │
//                                                                       ▼                                 │
//       trilinear Hilbert block (triadic_operator.h), 16 operator samples at a time:                      │
//         u, v, w = (M, M, M) Self | (M, S, S) Ghost | (M, M, S) Imprint                                  │
//         D = P- - P+ (trilinear Hilbert),  S = P- + P+ (resonant companion)                              │
//         y = g * fade * (kD cos(rho pi/2) D + kS sin(rho pi/2) S),  g = e_M^law e_ref^(1-law) / (e_u e_v e_w)│
//         safety limiter (linear below 0 dBFS, soft ceiling +6 dBFS)                                      │
//       ─► 2x half-band down ─► DC block ─► Width (M/S) ─► equal-power Mix ◄───────────────────────────────┘
//       ─► Output gain ─► bypass crossfade (20 ms, to the latency-aligned dry) ─► out
//
//   * detector: mean square -> linear 2 ms one-pole -> asymmetric 3 ms attack / 150 ms release -> linear 2 ms
//     one-pole. The linear pre-stage matters: x^2 has components up to Nyquist whose sampled beats an asymmetric
//     stage demodulates into slow gain AM (measured -54 dB sidebands at Law 1 without it, -91 dB with it).
//
// Level law: the trilinear product scales as A^3. Dividing by the three operand envelopes makes it scale-free, and
// e_M^law restores a chosen law: Law 1 = the wet follows the input level 1:1 (a -60 dBFS input gives a -60 dBFS-class
// wet, not -180), Law 3 = the raw cubic with unity gain at -18 dBFS (loud passages bloom, quiet ones vanish). The
// detectors read the NEWEST input sample, i.e. one look-ahead window before the operator centre, so the
// normalisation has already caught a transient by the time it reaches the heavy central taps.
//
// Aliasing: u v w carries up to 3x the input bandwidth. Below 64 kHz the operator runs at 2x: products of a
// <= 24 kHz input reach <= 72 kHz and fold at 48 kHz to >= 24 kHz, above the decimator's stopband edge (28.4 kHz at
// 48k), so 2x removes every fold-back of a full-band input (the (N+1)/2 rule for a cubic). At >= 64 kHz host rates
// the fold-backs already land above 20 kHz and the operator runs at 1x.
//
// Determinism: every smoother runs per host sample or per operator block (a fixed number of operator samples), and
// targets change only through setParameter(), so the output is bit-identical for any host block size.
//
// Threads: prepare() message thread (allocates); setParameter() / process() audio thread (no allocation, no
// locks); telemetry().tryPop() GUI thread. MeteringSnapshot (optional) is max-merged per process() call.

#pragma once

#include "triadic_operator.h"
#include "triadic_params.h"
#include "triadic_telemetry.h"

#include <sousa_dsp/halfband.h>
#include <sousa_dsp/real_fft.h>
#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numbers>
#include <vector>

namespace sousa::triadic
{

class TriadicEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<TriadicTelemetryFrame, 64>;

    /// Wet calibration (T-013 report §3.4): at Law 1 a harmonic chord gives wet RMS ~= input RMS at Resonance 0 % (kD)
    /// and at 100 % (kS). White noise of the same RMS then gives ~7 dB (D) / ~15 dB (S) less wet.
    static constexpr float kNormD = 0.6744f;
    static constexpr float kNormS = 0.2611f;
    /// Detector level at which every Law gives the same wet: the reading of a -18 dBFS-RMS chord (the detector's
    /// 3 ms attack on the smoothed mean square reads ~+2.9 dB over RMS on tonal material).
    static constexpr double kRefLevel = 0.1748;
    static constexpr double kMainFloor = 1.0e-4;             ///< -80 dBFS: below, the wet fades cubically
    static constexpr double kSideFloor = 3.1622776601683794e-3; ///< -50 dBFS: sidechain gate for the cross modes
    static constexpr float kSideDetect = 3.1622776e-5f;      ///< |sample| > -90 dBFS latches the sidechain
    static constexpr double kWindowTargetMs = 3.4;           ///< one-sided operator window (look-ahead)
    static constexpr double kModeFadeMs = 10.0;              ///< wet fade out / in around a routing change
    static constexpr double kEnvAttackMs = 3.0;              ///< level detector (on the mean square)
    static constexpr double kEnvReleaseMs = 150.0;
    static constexpr double kEnvSmoothMs = 2.0;              ///< linear pre- and post-stages of the detector
    static constexpr int kFftSize = 1024;

    TriadicEngine() : ring (std::make_unique<TelemetryRing>())
    {
        for (int i = 0; i < params::count; ++i)
            target[std::size_t (i)] = params::spec (i).defaultValue;
        kernel = Kernel::make();
        const auto hb = dsp::HalfbandDesign::kaiser (16, 90.0);
        for (auto& u : up)
            u.setDesign (hb);
        for (auto& d : down)
            d.setDesign (hb);
        hbDelay2x = hb.delay2x();
    }

    /// Allocates. Message thread, audio stopped. `oversamplingOverride` (tests): 0 = automatic, 1 or 2 = forced.
    void prepare (double sampleRate, int oversamplingOverride = 0)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        os = oversamplingOverride == 1 || oversamplingOverride == 2 ? oversamplingOverride : (fs < 64000.0 ? 2 : 1);
        opRate = fs * os;
        lagStep = std::max (1, int (std::lround (kWindowTargetMs * 1.0e-3 * opRate / double (kMaxLag))));
        window = kMaxLag * lagStep;

        if (os == 2)
        {
            // Output at host n is the decimator fed up to op index 2n + 1 - readBack (FIR delay 2J-1 at 2x); the
            // history holds the upsampled input delayed by 2J-1. readBack >= kOpBlock - 2 (data ready), parity makes
            // the total delay an even number of op samples (a whole host sample).
            readBack = kOpBlock - 2;
            if (((readBack + window) & 1) == 0)
                ++readBack;
            latency = (readBack + window + 2 * hbDelay2x - 1) / 2;
        }
        else
        {
            readBack = kOpBlock - 1;
            latency = window + readBack;
        }

        histKeep = 2 * window + 4;
        histCap = histKeep + 2048;
        for (auto& src : hist)
            for (auto& h : src)
                h.assign (std::size_t (histCap), 0.0f);

        std::size_t dl = 1;
        while (dl < std::size_t (latency) + 1)
            dl <<= 1;
        for (auto& d : dryLine)
            d.assign (dl, 0.0f);
        dryMask = std::uint32_t (dl - 1);

        fft.prepare (std::size_t (kFftSize));
        fftRe.assign (std::size_t (kFftSize / 2 + 1), 0.0f);
        fftIm.assign (std::size_t (kFftSize / 2 + 1), 0.0f);
        fftIn.assign (std::size_t (kFftSize), 0.0f);
        hann.resize (std::size_t (kFftSize));
        for (int i = 0; i < kFftSize; ++i)
            hann[std::size_t (i)] = float (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / double (kFftSize)));
        for (std::size_t b = 0; b < kBands; ++b)
        {
            const double lo = kBandLowHz * std::pow (double (kBandHighHz) / kBandLowHz, double (b) / kBands);
            const double hi = kBandLowHz * std::pow (double (kBandHighHz) / kBandLowHz, double (b + 1) / kBands);
            const double binHz = fs / kFftSize;
            int b0 = int (std::floor (lo / binHz + 0.5)), b1 = int (std::floor (hi / binHz + 0.5));
            if (b1 <= b0)
            {
                b0 = int (std::floor (0.5 * (lo + hi) / binHz + 0.5));
                b1 = b0 + 1;
            }
            bandLo[b] = std::clamp (b0, 1, kFftSize / 2);
            bandHi[b] = std::clamp (b1, bandLo[b] + 1, kFftSize / 2 + 1);
        }

        auto tau = [this] (int index) { return perSampleCoeff (params::spec (index).smoothingMs * 1.0e-3); };
        mixCoeff = tau (params::mix);
        widthCoeff = tau (params::width);
        gainCoeff = tau (params::outputDb);
        cutCoeff = tau (params::lowCutHz);
        bypassStep = float (1.0 / std::max (1.0, params::kBypassFadeMs * 1.0e-3 * fs));
        envAttack = 1.0 - std::exp (-1.0 / (kEnvAttackMs * 1.0e-3 * fs));
        envRelease = 1.0 - std::exp (-1.0 / (kEnvReleaseMs * 1.0e-3 * fs));
        envSmooth = 1.0 - std::exp (-1.0 / (kEnvSmoothMs * 1.0e-3 * fs));
        dcCoeff = float (std::exp (-2.0 * std::numbers::pi * 10.0 / fs));
        const double blockSeconds = double (kOpBlock) / opRate;
        fadeStep = float (std::min (1.0, blockSeconds / (kModeFadeMs * 1.0e-3)));
        triadAlpha = float (1.0 - std::exp (-double (kFrameSamples) / (0.1 * fs)));

        prepared = true;
        sideLatched = false;
        reset();
    }

    /// Clears all audio state and jumps every smoother to its target. Keeps the sidechain latch (see prepare()).
    void reset() noexcept
    {
        for (auto& src : hist)
            for (auto& h : src)
                std::fill (h.begin(), h.end(), 0.0f);
        wp = histKeep;
        opFill = 0;
        opIndex = 0;
        for (auto& u : up)
            u.reset();
        for (auto& d : down)
            d.reset();
        for (auto& r : yRing)
            r.fill (0.0f);
        for (auto& d : dryLine)
            std::fill (d.begin(), d.end(), 0.0f);
        dryPos = 0;
        for (auto& f : cut)
            f = {};
        dcX.fill (0.0f);
        dcY.fill (0.0f);
        envM = envS = envMs = envSs = msM = msS = 0.0;

        morphS = target[params::morph] * 0.01f;
        resS = target[params::resonance] * 0.01f;
        lawS = target[params::law];
        cutS = target[params::lowCutHz];
        widthS = target[params::width] * 0.01f;
        mixTargets (target[params::mix]);
        dryG = dryT;
        wetG = wetT;
        gain = gainT = dbToGain (target[params::outputDb]);
        bypassMix = bypassTarget() ? 1.0f : 0.0f;
        updateCut();
        cutCountdown = 0;

        rebuildTaps();
        activeMode = desiredMode();
        fade = 1.0f;
        gPrev = computeGain();
        blendCoeffs (resS, cDPrev, cSPrev);

        frame = {};
        framePos = 0;
        frameCount = 0;
        sumIn = sumOut = sumWet = sumSide = 0.0;
        accD = accS = 0.0;
        limitCount = limitTotal = 0;
        triadR = 0.5f;
        sideSeenFrame = false;
        specPos = 0;
        std::fill (specDry.begin(), specDry.end(), 0.0f);
        std::fill (specWet.begin(), specWet.end(), 0.0f);
        dryBandMs.fill (0.0f);
        wetBandMs.fill (0.0f);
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

    /// Optional host-block meters (max-merged; the GUI exchanges them with 0 when it reads).
    void setMeteringSnapshot (MeteringSnapshot* snapshot) noexcept { meters = snapshot; }

    TelemetryRing& telemetry() noexcept { return *ring; }

    int latencySamples() const noexcept { return latency; }
    /// After the input stops, the wet still drains the look-ahead window and the filters.
    int tailSamples() const noexcept { return latency + int (std::ceil (0.01 * fs)); }
    int oversampling() const noexcept { return os; }
    double operatorRate() const noexcept { return opRate; }
    int lagStepSamples() const noexcept { return lagStep; }
    int windowSamples() const noexcept { return window; }
    double sampleRate() const noexcept { return fs; }
    bool sidechainActive() const noexcept { return sideLatched; }
    int effectiveMode() const noexcept { return activeMode; }
    const Kernel& getKernel() const noexcept { return kernel; }
    const TapTable& getTaps() const noexcept { return taps; }
    Slopes currentSlopes() const noexcept { return Slopes::forMorph (morphS); }

    /// In-place processing. `right == nullptr`: mono. `sideL == nullptr`: no sidechain audio this call (inactive bus,
    /// or a host that flags the bus silent); `sideR == nullptr` with `sideL` set: mono sidechain.
    void process (float* left, float* right, const float* sideL, const float* sideR, int n) noexcept
    {
        if (! prepared)
            return; // never prepared: pass the input through untouched
        const bool mono = right == nullptr;
        const int chans = mono ? 1 : 2;
        const bool hasSide = sideL != nullptr;
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const float inL = left[i];
            const float inR = mono ? inL : right[i];
            float sL = 0.0f, sR = 0.0f;
            if (hasSide)
            {
                sideSeenFrame = true; // per sample: a frame may be emitted mid-call
                sL = sideL[i];
                sR = sideR != nullptr ? sideR[i] : sL;
                if (! std::isfinite (sL))
                    sL = 0.0f;
                if (! std::isfinite (sR))
                    sR = 0.0f;
                if (! sideLatched && (std::fabs (sL) > kSideDetect || std::fabs (sR) > kSideDetect))
                    sideLatched = true;
            }

            // --- per-sample smoothers ---------------------------------------------------------------------------
            widthS += widthCoeff * (target[params::width] * 0.01f - widthS);
            dryG = approach (dryG, dryT, mixCoeff);
            wetG = approach (wetG, wetT, mixCoeff);
            gain = approach (gain, gainT, gainCoeff);
            if (cutS != target[params::lowCutHz])
            {
                cutS += cutCoeff * (target[params::lowCutHz] - cutS);
                if (std::abs (target[params::lowCutHz] - cutS) < 1.0e-3f)
                    cutS = target[params::lowCutHz];
                if (++cutCountdown >= 16 || cutS == target[params::lowCutHz])
                {
                    cutCountdown = 0;
                    updateCut();
                }
            }

            // --- operator inputs: Low Cut, level detectors -----------------------------------------------------
            // A non-finite sample never enters the operator histories (it would poison 2 windows of output).
            const float mL = highpass (cut[0], std::isfinite (inL) ? inL : 0.0f);
            const float mR = mono ? mL : highpass (cut[1], std::isfinite (inR) ? inR : 0.0f);
            const float xL = highpass (cut[2], sL);
            const float xR = highpass (cut[3], sR);
            // Linear pre-smoothing of the mean square BEFORE the asymmetric (nonlinear) attack/release stage: x^2 carries
            // components up to Nyquist (2 f), whose sampled beats the attack stage would otherwise demodulate into slow
            // gain AM (intermodulation sidebands at Law < 3). Then a short linear post-stage for the stage's own ripple.
            msM += envSmooth * (0.5 * (double (mL) * mL + double (mR) * mR) - msM);
            msS += envSmooth * (0.5 * (double (xL) * xL + double (xR) * xR) - msS);
            follow (envM, msM);
            follow (envS, msS);
            envMs += envSmooth * (envM - envMs);
            envSs += envSmooth * (envS - envSs);

            // --- into the operator histories (2x up or 1x) and the operator blocks ------------------------------
            const std::uint32_t j0 = opIndex;
            float upM[2][2], upS[2][2];
            if (os == 2)
            {
                up[0].process (mL, upM[0]);
                up[2].process (xL, upS[0]);
                if (! mono)
                {
                    up[1].process (mR, upM[1]);
                    up[3].process (xR, upS[1]);
                }
            }
            else
            {
                upM[0][0] = mL;
                upM[1][0] = mR;
                upS[0][0] = xL;
                upS[1][0] = xR;
            }
            for (int k = 0; k < os; ++k)
            {
                for (int c = 0; c < chans; ++c)
                {
                    hist[0][std::size_t (c)][std::size_t (wp)] = upM[c][k];
                    hist[1][std::size_t (c)][std::size_t (wp)] = upS[c][k];
                }
                ++wp;
                ++opIndex;
                if (++opFill == kOpBlock)
                    runBlock (chans);
            }

            // --- out of the operator rate ----------------------------------------------------------------------
            float wet[2] = { 0.0f, 0.0f };
            for (int c = 0; c < chans; ++c)
            {
                const auto& yr = yRing[std::size_t (c)];
                float y;
                if (os == 2)
                    y = down[std::size_t (c)].process (yr[(j0 - std::uint32_t (readBack)) & kYMask],
                                                       yr[(j0 + 1u - std::uint32_t (readBack)) & kYMask]);
                else
                    y = yr[(j0 - std::uint32_t (readBack)) & kYMask];
                // DC block (the product of three band-passed signals still has sum-to-zero combinations near 0 Hz)
                const float dc = y - dcX[std::size_t (c)] + dcCoeff * dcY[std::size_t (c)];
                dcX[std::size_t (c)] = y;
                dcY[std::size_t (c)] = dc;
                wet[c] = dc;
            }
            float wl = wet[0], wr = mono ? wet[0] : wet[1];
            if (! mono)
            {
                const float m = 0.5f * (wl + wr), s = 0.5f * (wl - wr) * widthS;
                wl = m + s;
                wr = m - s;
            }

            // --- latency-aligned dry ---------------------------------------------------------------------------
            dryLine[0][dryPos & dryMask] = inL;
            dryLine[1][dryPos & dryMask] = inR;
            const float dL = dryLine[0][(dryPos - std::uint32_t (latency)) & dryMask];
            const float dR = dryLine[1][(dryPos - std::uint32_t (latency)) & dryMask];
            ++dryPos;

            float ol, orr;
            if (wetG == 0.0f)
            {
                ol = gain * (dryG * dL);
                orr = gain * (dryG * dR);
            }
            else
            {
                ol = gain * (dryG * dL + wetG * wl);
                orr = gain * (dryG * dR + wetG * wr);
            }

            // Bypass crossfade (linear, kBypassFadeMs) into the latency-aligned dry; settled = bit-exact delayed input.
            const float bt = bypassTarget() ? 1.0f : 0.0f;
            if (bypassMix != bt)
                bypassMix = bt > bypassMix ? std::min (bt, bypassMix + bypassStep) : std::max (bt, bypassMix - bypassStep);
            if (bypassMix >= 1.0f)
            {
                ol = dL;
                orr = dR;
            }
            else if (bypassMix > 0.0f)
            {
                ol += bypassMix * (dL - ol);
                orr += bypassMix * (dR - orr);
            }

            left[i] = ol;
            if (! mono)
                right[i] = orr;

            // --- meters / telemetry -----------------------------------------------------------------------------
            const float outL = ol, outR = mono ? ol : orr;
            inPkL = std::max (inPkL, std::fabs (inL));
            inPkR = std::max (inPkR, std::fabs (inR));
            outPkL = std::max (outPkL, std::fabs (outL));
            outPkR = std::max (outPkR, std::fabs (outR));
            frame.inputPeak = std::max (frame.inputPeak, std::max (std::fabs (inL), std::fabs (inR)));
            frame.outputPeak = std::max (frame.outputPeak, std::max (std::fabs (outL), std::fabs (outR)));
            frame.sidechainPeak = std::max (frame.sidechainPeak, std::max (std::fabs (sL), std::fabs (sR)));
            sumIn += 0.5 * (double (inL) * inL + double (inR) * inR);
            sumOut += 0.5 * (double (outL) * outL + double (outR) * outR);
            sumWet += 0.5 * (double (wl) * wl + double (wr) * wr);
            sumSide += 0.5 * (double (sL) * sL + double (sR) * sR);
            specDry[std::size_t (specPos)] = 0.5f * (dL + dR);
            specWet[std::size_t (specPos)] = 0.5f * (wl + wr);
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
            meters->activeVoiceOrModeCount.store (std::uint32_t (activeMode), std::memory_order_relaxed);
        }
    }

private:
    struct Svf
    {
        float ic1 = 0.0f, ic2 = 0.0f;
    };

    static constexpr std::uint32_t kYSize = 64, kYMask = kYSize - 1;
    static constexpr float kSvfK = 1.41421356f; // Butterworth

    bool bypassTarget() const noexcept { return hostBypassed || target[params::bypass] >= 0.5f; }

    static float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

    static float approach (float v, float t, float coeff) noexcept
    {
        v += coeff * (t - v);
        return std::abs (t - v) < 1.0e-7f ? t : v;
    }

    float perSampleCoeff (double seconds) const noexcept
    {
        return seconds <= 0.0 ? 1.0f : float (1.0 - std::exp (-1.0 / (seconds * fs)));
    }

    void mixTargets (float mixPercent) noexcept
    {
        const float m = 0.5f * 3.14159265f * std::clamp (mixPercent * 0.01f, 0.0f, 1.0f);
        dryT = mixPercent <= 0.0f ? 1.0f : (mixPercent >= 100.0f ? 0.0f : std::cos (m));
        wetT = mixPercent <= 0.0f ? 0.0f : (mixPercent >= 100.0f ? 1.0f : std::sin (m));
    }

    void updateCut() noexcept
    {
        const double fc = std::min (double (cutS), 0.45 * fs);
        const double g = std::tan (std::numbers::pi * fc / fs);
        const double a1 = 1.0 / (1.0 + g * (g + kSvfK));
        svfA1 = float (a1);
        svfA2 = float (g * a1);
        svfA3 = float (g * g * a1);
    }

    float highpass (Svf& f, float x) const noexcept
    {
        const float v3 = x - f.ic2;
        const float v1 = svfA1 * f.ic1 + svfA2 * v3;
        const float v2 = f.ic2 + svfA2 * f.ic1 + svfA3 * v3;
        f.ic1 = 2.0f * v1 - f.ic1;
        f.ic2 = 2.0f * v2 - f.ic2;
        return x - kSvfK * v1 - v2;
    }

    void follow (double& e2, double ms) const noexcept
    {
        e2 += (ms > e2 ? envAttack : envRelease) * (ms - e2);
    }

    int desiredMode() const noexcept
    {
        const int m = int (target[params::mode]);
        return params::modeUsesSidechain (m) && ! sideLatched ? int (params::self) : m;
    }

    void rebuildTaps() noexcept
    {
        const auto s = Slopes::forMorph (morphS);
        taps.build (s.r1(), s.r2(), lagStep);
    }

    /// g = e_M^law e_ref^(1-law) / (e_u e_v e_w) for the active routing.
    float computeGain() const noexcept
    {
        const double lnM = 0.5 * std::log (std::max (envMs, kMainFloor * kMainFloor));
        const double lnS = 0.5 * std::log (std::max (envSs, kSideFloor * kSideFloor));
        const double lnRef = std::log (kRefLevel);
        const double law = lawS;
        double e;
        switch (activeMode)
        {
            case params::ghost:   e = (law - 1.0) * lnM - 2.0 * lnS; break;
            case params::imprint: e = (law - 2.0) * lnM - lnS; break;
            default:              e = (law - 3.0) * lnM; break;
        }
        return float (std::exp (e + (1.0 - law) * lnRef));
    }

    static void blendCoeffs (float rho, float& cD, float& cS) noexcept
    {
        const float a = 0.5f * 3.14159265f * std::clamp (rho, 0.0f, 1.0f);
        cD = kNormD * std::cos (a);
        cS = kNormS * std::sin (a);
    }

    /// One operator block: block-rate smoothing, routing fade, the trilinear forms, level normalisation, limiter.
    void runBlock (int chans) noexcept
    {
        opFill = 0;
        const double blockSeconds = double (kOpBlock) / opRate;
        auto smooth = [blockSeconds] (float& v, float t, int index, float snap)
        {
            if (v == t)
                return;
            const double tau = params::spec (index).smoothingMs * 1.0e-3;
            v += float (1.0 - std::exp (-blockSeconds / tau)) * (t - v);
            if (std::abs (t - v) < snap)
                v = t;
        };
        const float morphBefore = morphS;
        smooth (morphS, target[params::morph] * 0.01f, params::morph, 1.0e-6f);
        smooth (resS, target[params::resonance] * 0.01f, params::resonance, 1.0e-6f);
        smooth (lawS, target[params::law], params::law, 1.0e-6f);
        if (morphS != morphBefore)
            rebuildTaps();

        // Routing change (mode, or the sidechain latching): fade the wet out with the old routing, switch, fade in.
        const int want = desiredMode();
        const float fadeStart = fade;
        if (want != activeMode)
        {
            fade = std::max (0.0f, fade - fadeStep);
        }
        else if (fade < 1.0f)
        {
            fade = std::min (1.0f, fade + fadeStep);
        }

        const float gEnd = computeGain();
        float cDEnd, cSEnd;
        blendCoeffs (resS, cDEnd, cSEnd);

        float pm[kOpBlock], pp[kOpBlock];
        const int e0 = wp - kOpBlock;      // window end (newest sample) of the first output, history index
        const int c0 = e0 - window;        // its centre
        const std::uint32_t o0 = opIndex - std::uint32_t (kOpBlock); // absolute op index of the first output
        const float inv = 1.0f / float (kOpBlock);
        for (int c = 0; c < chans; ++c)
        {
            const float* M = hist[0][std::size_t (c)].data() + c0;
            const float* S = hist[1][std::size_t (c)].data() + c0;
            const float* u = M;
            const float* v = activeMode == params::ghost ? S : M;
            const float* w = activeMode == params::self ? M : S;
            evaluateBlock (taps, kernel, u, v, w, pm, pp);

            auto& yr = yRing[std::size_t (c)];
            for (int i = 0; i < kOpBlock; ++i)
            {
                const float t = float (i + 1) * inv;
                const float g = gPrev + t * (gEnd - gPrev);
                const float f = fadeStart + t * (fade - fadeStart);
                const float cd = cDPrev + t * (cDEnd - cDPrev);
                const float cs = cSPrev + t * (cSEnd - cSPrev);
                const float d = pm[i] - pp[i];
                const float s = pm[i] + pp[i];
                accD += double (d) * d;
                accS += double (s) * s;
                float y = g * f * (cd * d + cs * s);
                // safety limiter: linear to 0 dBFS, then a tanh shoulder to a +6 dBFS ceiling
                const float ay = std::fabs (y);
                if (ay > 1.0f)
                {
                    ++limitCount;
                    y = std::copysign (1.0f + std::tanh (ay - 1.0f), y);
                }
                yr[(o0 + std::uint32_t (i)) & kYMask] = y;
            }
        }
        limitTotal += long (kOpBlock * chans);
        gPrev = gEnd;
        cDPrev = cDEnd;
        cSPrev = cSEnd;
        if (fade <= 0.0f && want != activeMode)
            activeMode = want; // switch at silence; the next blocks fade in

        // History: keep the look-back of the next block, slide when the buffer is full.
        if (wp + kOpBlock > histCap)
        {
            const int from = wp - histKeep;
            for (auto& src : hist)
                for (int c = 0; c < chans; ++c)
                {
                    auto& h = src[std::size_t (c)];
                    std::memmove (h.data(), h.data() + from, std::size_t (histKeep) * sizeof (float));
                }
            wp = histKeep;
        }
    }

    static void atomicMax (std::atomic<float>& a, float v) noexcept
    {
        float prev = a.load (std::memory_order_relaxed);
        while (v > prev && ! a.compare_exchange_weak (prev, v, std::memory_order_relaxed))
        {
        }
    }

    void bands (const std::vector<float>& ringBuf, std::array<float, kBands>& out) noexcept
    {
        for (int i = 0; i < kFftSize; ++i)
            fftIn[std::size_t (i)] = ringBuf[std::size_t ((specPos + i) & (kFftSize - 1))] * hann[std::size_t (i)];
        fft.forward (fftIn.data(), fftRe.data(), fftIm.data());
        // band mean-square: 2 sum |X|^2 / (N sum w^2), sum w^2 = 3N/8 for Hann
        const float scale = 16.0f / (3.0f * float (kFftSize) * float (kFftSize));
        for (std::size_t b = 0; b < kBands; ++b)
        {
            float e = 0.0f;
            for (int k = bandLo[b]; k < bandHi[b]; ++k)
                e += fftRe[std::size_t (k)] * fftRe[std::size_t (k)] + fftIm[std::size_t (k)] * fftIm[std::size_t (k)];
            out[b] = e * scale;
        }
    }

    static float bandLevel (float ms) noexcept
    {
        if (! (ms > 1.0e-12f))
            return 0.0f;
        const float db = 10.0f * std::log10 (ms);
        return std::clamp ((db - kBandFloorDb) / -kBandFloorDb, 0.0f, 1.0f);
    }

    void emitFrame() noexcept
    {
        ++frameCount;
        if ((frameCount & 3u) == 1u)
            bands (specDry, dryBandMs);
        else if ((frameCount & 3u) == 3u)
            bands (specWet, wetBandMs);
        for (std::size_t b = 0; b < kBands; ++b)
        {
            frame.inputBands[b] = bandLevel (dryBandMs[b]);
            frame.wetBands[b] = bandLevel (wetBandMs[b]);
            const float tot = dryBandMs[b] + wetBandMs[b];
            frame.phantomBands[b] = tot > 1.0e-12f ? wetBandMs[b] / tot : 0.0f;
        }

        if (accD + accS > 1.0e-30)
            triadR += triadAlpha * (float (accS / (accD + accS)) - triadR);
        else
            triadR += triadAlpha * (0.5f - triadR);
        accD = accS = 0.0;

        const auto sl = Slopes::forMorph (morphS);
        const double samples = double (kFrameSamples);
        frame.sequence = ++sequence;
        frame.sampleRate = float (fs);
        frame.operatorRate = float (opRate);
        frame.latencySamples = float (latency);
        frame.windowMs = float (1000.0 * window / opRate);
        frame.oversampling = float (os);
        frame.mode = target[params::mode];
        frame.effectiveMode = float (activeMode);
        frame.alpha1 = float (sl.a1);
        frame.alpha2 = float (sl.a2);
        frame.alpha3 = float (sl.a3);
        frame.morph = morphS;
        frame.resonance = resS;
        frame.law = lawS;
        frame.lowCutHz = cutS;
        frame.mix = target[params::mix] * 0.01f;
        frame.width = widthS;
        frame.inputRms = float (std::sqrt (sumIn / samples));
        frame.outputRms = float (std::sqrt (sumOut / samples));
        frame.wetRms = float (std::sqrt (sumWet / samples));
        frame.sidechainRms = float (std::sqrt (sumSide / samples));
        frame.envelopeDb = float (10.0 * std::log10 (std::max (envMs, kMainFloor * kMainFloor)));
        frame.sidechainEnvDb = float (10.0 * std::log10 (std::max (envSs, kSideFloor * kSideFloor)));
        frame.normGainDb = float (std::clamp (20.0 * std::log10 (std::max (double (gPrev), 1.0e-12)), -240.0, 240.0));
        frame.triadRatio = triadR;
        frame.triadResonance = std::clamp (2.0f * triadR - 1.0f, 0.0f, 1.0f);
        frame.limiter = limitTotal > 0 ? float (std::min (1.0, double (limitCount) / double (limitTotal))) : 0.0f;
        frame.bypassed = bypassTarget() ? 1 : 0;
        frame.sidechainConnected = sideSeenFrame ? 1 : 0;
        frame.sidechainActive = sideLatched ? 1 : 0;
        frame.sidechainFallback = (params::modeUsesSidechain (int (target[params::mode])) && ! sideLatched) ? 1 : 0;
        ring->tryPush (frame); // drops if the GUI is not draining: never blocks

        frame.inputPeak = frame.outputPeak = frame.sidechainPeak = 0.0f;
        sumIn = sumOut = sumWet = sumSide = 0.0;
        limitCount = limitTotal = 0;
        sideSeenFrame = false;
        framePos = 0;
    }

    double fs = 48000.0, opRate = 96000.0;
    int os = 2, lagStep = 5, window = 315, latency = 0, readBack = 14, hbDelay2x = 31;
    bool prepared = false;
    std::array<float, std::size_t (params::count)> target {};
    bool hostBypassed = false;

    // operator
    Kernel kernel;
    TapTable taps;
    std::array<std::array<std::vector<float>, 2>, 2> hist; ///< [source M/S][channel]
    int wp = 0, histKeep = 0, histCap = 0, opFill = 0;
    std::uint32_t opIndex = 0;
    std::array<dsp::HalfbandUpsampler, 4> up;              ///< M L, M R, S L, S R
    std::array<dsp::HalfbandDecimator, 2> down;
    std::array<std::array<float, kYSize>, 2> yRing {};
    int activeMode = 0;
    float fade = 1.0f, fadeStep = 0.1f, gPrev = 1.0f, cDPrev = 0.0f, cSPrev = 0.0f;
    bool sideLatched = false;

    // filters, detectors, dry
    std::array<Svf, 4> cut {};
    float svfA1 = 1.0f, svfA2 = 0.0f, svfA3 = 0.0f;
    int cutCountdown = 0;
    double msM = 0.0, msS = 0.0, envM = 0.0, envS = 0.0, envMs = 0.0, envSs = 0.0, envAttack = 0.02, envRelease = 0.0001, envSmooth = 0.01;
    std::array<float, 2> dcX {}, dcY {};
    float dcCoeff = 0.999f;
    std::array<std::vector<float>, 2> dryLine;
    std::uint32_t dryPos = 0, dryMask = 0;

    // smoothed values
    float morphS = 0.0f, resS = 0.3f, lawS = 1.0f, cutS = 120.0f, widthS = 1.0f;
    float dryG = 1.0f, wetG = 0.0f, dryT = 1.0f, wetT = 0.0f, gain = 1.0f, gainT = 1.0f;
    float mixCoeff = 0.001f, widthCoeff = 0.001f, gainCoeff = 0.001f, cutCoeff = 0.001f;
    float bypassMix = 0.0f, bypassStep = 0.001f;

    // telemetry
    MeteringSnapshot* meters = nullptr;
    std::unique_ptr<TelemetryRing> ring;
    TriadicTelemetryFrame frame {};
    std::uint32_t sequence = 0, framePos = 0, frameCount = 0;
    double sumIn = 0.0, sumOut = 0.0, sumWet = 0.0, sumSide = 0.0, accD = 0.0, accS = 0.0;
    long limitCount = 0, limitTotal = 0;
    float triadR = 0.5f, triadAlpha = 0.1f;
    bool sideSeenFrame = false;
    dsp::RealFft fft;
    std::vector<float> fftRe, fftIm, fftIn, hann, specDry = std::vector<float> (std::size_t (kFftSize), 0.0f),
                                                    specWet = std::vector<float> (std::size_t (kFftSize), 0.0f);
    int specPos = 0;
    std::array<int, kBands> bandLo {}, bandHi {};
    std::array<float, kBands> dryBandMs {}, wetBandMs {};
};

} // namespace sousa::triadic

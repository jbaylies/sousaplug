// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SALEM FRACTALIZER stereo engine (T-017). Framework-free; owned by SalemFractalizerProcessor.
//
//   in L/R ─┬──────────────────────────────────── dry delay (exactly latencySamples) ─────────────────────────┐
//           └─ sanitise ─ halfband up x M (M = 4 below 64 kHz, 2 below 128 kHz, else 1) ─┐                     │
//     ┌───────────────────────────────────────────────────────────────────────────────────┘                     │
//     │  envelope env (1 ms / 80 ms)                                                                            │
//     │  1-bit beta-encoder:  eps = sgn(x - y/beta),  y <- y/beta + eps * c (1 - 1/beta) env                    │
//     │      y is a Bernoulli-convolution partial sum  sum_j eps_{n-j} delta beta^-j  (Family 153's object),     │
//     │      steered by the input; dust = y - x is the 1-bit error. Silence -> env = 0 -> y = dust = 0 exactly. │
//     │  crushed = x + blend (y - x)                         (Crush: blend 0..1, then step c 1.25 .. 4)         │
//     │  Galois choir: 5 phase-coherent phasors at Root * beta^k (k = -2..2), voiced by the input envelope       │
//     │      (attack 5 ms, release = Ring); the right channel reads voice k phase-rotated by +k theta Spread / 2, │
//     │      the left by -k theta Spread / 2, where e^{i theta} is the unit-circle conjugate of beta's reciprocal │
//     │      quartic (the Galois image of beta). The fold intermodulates the voices: their combination-tone       │
//     │      lattice collapses to rank deg(beta) at algebraic beta -- an exact, measurable lock at rationals,     │
//     │      quadratic and Pisot landmarks; only rank 5 -> 4 at the two quartic Salem numbers (T-017 report).    │
//     │  fold:  f(u) = sin(pi A u) / min(pi A, 1),  u = crushed + Crystal * choir,  1st-order ADAA              │
//     └─ halfband down x M ─ DC block (5 Hz) ─ equal-power Mix ◄──────────────────────────────────────────────┘
//        ─► Output gain ─► bypass crossfade (20 ms, to the latency-aligned dry) ─► out
//
//   * Latency (host samples): M = 4: 38 (0.79 ms at 48 kHz); M = 2: 31; M = 1: 0. A halfband up + down pair delays
//     by 2J - 3/2 samples of its base rate; one alignment sample at the internal rate makes the total integral.
//   * Beta: the knob target goes through the detent magnet (salem_landmarks.h) and is then smoothed in the log
//     domain at control rate, so a snap glides (30 ms) instead of jumping. Root, Ring, Spread and Fold depth are
//     also control-rate; Crush, Crystal, Mix and Output are per-sample. Control ticks count host samples globally,
//     so the output is bit-identical for any host block size.
//   * Non-finite input never enters the wet path (replaced by 0); the dry path passes it.
//
// Threads: prepare() message thread (allocates); setParameter() / process() audio thread (no allocation, no locks);
// telemetry().tryPop() GUI thread. MeteringSnapshot (optional) is max-merged per process() call.

#pragma once

#include "salem_landmarks.h"
#include "salem_params.h"
#include "salem_telemetry.h"

#include <sousa_dsp/halfband.h>
#include <sousa_dsp/real_fft.h>
#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>

namespace sousa::salem
{

class SalemEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<SalemTelemetryFrame, 64>;

    static constexpr int kControl = 16;          ///< control-rate period (host samples)
    static constexpr int kMaxOs = 4;
    static constexpr int kHalfTaps2x = 16;       ///< host <-> 2x stage
    static constexpr int kHalfTaps4x = 8;        ///< 2x <-> 4x stage
    static constexpr double kStepMin = 1.25;     ///< encoder step c at Crush <= 50 % (c >= 1 tracks a full envelope)
    static constexpr double kStepMax = 4.0;      ///< encoder step c at Crush 100 %
    static constexpr double kFoldMax = 3.0;      ///< A at Fold 100 % (A = kFoldMax Fold^1.5)
    /// Five unit sines sum to RMS sqrt(5/2): at Crystal 100 % the choir RMS is 0.7 x the input envelope (about the
    /// RMS of a sine input at the same peak).
    static constexpr double kChoirLevel = 0.7 / 1.5811388300841898;
    static constexpr double kChoirAttackMs = 5.0;
    static constexpr double kAttackMs = 1.0, kReleaseMs = 80.0;
    static constexpr double kDcHz = 5.0;
    static constexpr int kFftSize = 2048;

    SalemEngine() : ring (std::make_unique<TelemetryRing>())
    {
        for (int i = 0; i < params::count; ++i)
            target[std::size_t (i)] = params::spec (i).defaultValue;
    }

    /// Allocates. Message thread, audio stopped.
    void prepare (double sampleRate)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        os = fs < 64000.0 ? 4 : (fs < 128000.0 ? 2 : 1);
        fi = fs * os;
        // Up + down through one halfband stage = 4J - 3 samples of its 2x rate; one alignment sample at the fastest rate
        // (see downsample()). 4x: (4 J2 - 3) + (4 J4 - 3 + 1) / 2 = 61 + 15 = 76 at 2x = 38 host; 2x: (61 + 1) / 2 = 31.
        latency = os == 4 ? ((4 * kHalfTaps2x - 3) + (4 * kHalfTaps4x - 2) / 2) / 2 : (os == 2 ? (4 * kHalfTaps2x - 2) / 2 : 0);

        const auto hb2 = dsp::HalfbandDesign::kaiser (kHalfTaps2x, 90.0);
        const auto hb4 = dsp::HalfbandDesign::kaiser (kHalfTaps4x, 90.0);
        for (auto& c : ch)
        {
            c.up2.setDesign (hb2);
            c.down2.setDesign (hb2);
            c.up4.setDesign (hb4);
            c.down4.setDesign (hb4);
        }

        std::size_t dl = 1;
        while (dl < std::size_t (latency) + 2)
            dl <<= 1;
        for (auto& d : dryLine)
            d.assign (dl, 0.0f);
        dryMask = std::uint32_t (dl - 1);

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

        auto tau = [this] (int index) { return perSampleCoeff (params::spec (index).smoothingMs * 1.0e-3, fs); };
        crushCoeff = tau (params::crush);
        crystalCoeff = tau (params::crystal);
        mixCoeff = tau (params::mix);
        gainCoeff = tau (params::outputDb);
        auto ctl = [this] (int index) { return 1.0 - std::exp (-double (kControl) / (params::spec (index).smoothingMs * 1.0e-3 * fs)); };
        betaCoeff = ctl (params::beta);
        rootCoeff = ctl (params::rootHz);
        ringCoeff = ctl (params::ringMs);
        spreadCoeff = ctl (params::spread);
        foldCoeff = ctl (params::fold);
        atk = 1.0 - std::exp (-1.0 / (kAttackMs * 1.0e-3 * fi));
        rel = 1.0 - std::exp (-1.0 / (kReleaseMs * 1.0e-3 * fi));
        choirAtk = 1.0 - std::exp (-1.0 / (kChoirAttackMs * 1.0e-3 * fi));
        dcR = float (1.0 - 2.0 * std::numbers::pi * kDcHz / fs);
        bypassStep = float (1.0 / std::max (1.0, params::kBypassFadeMs * 1.0e-3 * fs));

        prepared = true;
        reset();
    }

    /// Clears all audio state and jumps every smoother to its target.
    void reset() noexcept
    {
        for (auto& c : ch)
            c.clear();
        for (auto& d : dryLine)
            std::fill (d.begin(), d.end(), 0.0f);
        dryPos = 0;

        logBeta = std::log (effectiveBetaTarget());
        logRoot = std::log (double (target[params::rootHz]));
        ringS = target[params::ringMs];
        spreadS = target[params::spread] * 0.01;
        foldS = target[params::fold] * 0.01;
        crushS = target[params::crush] * 0.01f;
        crystalS = target[params::crystal] * 0.01f;
        mixTargets (target[params::mix]);
        dryG = dryT;
        wetG = wetT;
        gain = gainT = dbToGain (target[params::outputDb]);
        bypassMix = bypassTarget() ? 1.0f : 0.0f;
        controlPos = 0;
        applyControl (true);

        frame = {};
        framePos = 0;
        frameCount = 0;
        specPos = 0;
        std::fill (specBuf.begin(), specBuf.end(), 0.0f);
        sumIn = sumOut = sumWet = sumDust = 0.0;
        plusBits = totalBits = 0;
        hist.fill (0);
        choirAmpSum = 0.0;
        bitReg = 0;
        for (std::size_t k = 0; k < std::size_t (kVoices); ++k)
        {
            // Fixed, deterministic start phases (golden-angle spaced: no common zero crossing at onset).
            const double p = 2.399963229728653 * double (k);
            zr[k] = std::cos (p);
            zi[k] = std::sin (p);
        }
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
    int oversampling() const noexcept { return os; }
    /// Latency plus the choir ring-out to -90 dB (1.5 x Ring) plus the envelope release.
    int tailSamples() const noexcept { return latency + int (std::ceil ((1.5e-3 * ringS + 6.0 * kReleaseMs * 1.0e-3) * fs)); }
    double sampleRate() const noexcept { return fs; }
    double currentBeta() const noexcept { return std::exp (logBeta); }
    double foldDepth() const noexcept { return foldA; }

    /// The fold transfer for depth A (identity at A = 0). Exposed for tests and the telemetry curve.
    static double foldShape (double u, double A) noexcept
    {
        const double pa = std::numbers::pi * A;
        if (pa < 1.0e-9)
            return u;
        return std::sin (pa * u) / std::min (pa, 1.0);
    }

    /// In-place processing. `right == nullptr`: mono (left channel only, no Spread).
    void process (float* left, float* right, int n) noexcept
    {
        if (! prepared)
            return; // never prepared: pass the input through untouched
        const bool mono = right == nullptr;
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            if (controlPos == 0)
                applyControl (false);
            controlPos = (controlPos + 1) % kControl;

            const float inL = left[i];
            const float inR = mono ? inL : right[i];

            crushS = approach (crushS, target[params::crush] * 0.01f, crushCoeff);
            crystalS = approach (crystalS, target[params::crystal] * 0.01f, crystalCoeff);
            dryG = approach (dryG, dryT, mixCoeff);
            wetG = approach (wetG, wetT, mixCoeff);
            gain = approach (gain, gainT, gainCoeff);
            updateCrushShape();

            // --- wet: oversampled encoder / choir / fold per channel ---------------------------------------------
            float wL, wR;
            processWet (std::isfinite (inL) ? inL : 0.0f, std::isfinite (inR) ? inR : 0.0f, mono, wL, wR);

            // --- latency-aligned dry ---------------------------------------------------------------------------
            dryLine[0][dryPos & dryMask] = inL;
            dryLine[1][dryPos & dryMask] = inR;
            const float dL = dryLine[0][(dryPos - std::uint32_t (latency)) & dryMask];
            const float dR = dryLine[1][(dryPos - std::uint32_t (latency)) & dryMask];
            ++dryPos;

            // --- mix, output, bypass ----------------------------------------------------------------------------
            // Mixed path: a non-finite dry sample counts as 0 (0 x NaN would poison Mix 100 %). The Mix 0 % path and
            // the bypass pass the input bit-exactly, whatever it is.
            const float mL = std::isfinite (dL) ? dL : 0.0f, mR = std::isfinite (dR) ? dR : 0.0f;
            float ol = gain * (dryG * mL + wetG * wL);
            float orr = gain * (dryG * mR + wetG * wR);
            if (dryG == 1.0f && wetG == 0.0f && gain == 1.0f)
            {
                ol = dL; // Mix 0 %, 0 dB: bit-exact delayed input
                orr = dR;
            }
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
            const float outR = mono ? ol : orr;
            inPkL = std::max (inPkL, std::fabs (inL));
            inPkR = std::max (inPkR, std::fabs (inR));
            outPkL = std::max (outPkL, std::fabs (ol));
            outPkR = std::max (outPkR, std::fabs (outR));
            frame.inputPeak = std::max (frame.inputPeak, std::max (std::fabs (inL), std::fabs (inR)));
            frame.outputPeak = std::max (frame.outputPeak, std::max (std::fabs (ol), std::fabs (outR)));
            sumIn += 0.5 * (double (inL) * inL + double (inR) * inR);
            sumOut += 0.5 * (double (ol) * ol + double (outR) * outR);
            sumWet += 0.5 * (double (wL) * wL + double (wR) * wR);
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
            meters->activeVoiceOrModeCount.store (activeVoices, std::memory_order_relaxed);
        }
    }

private:
    struct Channel
    {
        dsp::HalfbandUpsampler up2, up4;
        dsp::HalfbandDecimator down2, down4;
        float align = 0.0f;                  ///< 1-sample delay at the internal rate (latency alignment)
        double env = 0.0, y = 0.0;           ///< envelope, encoder state
        double choirAmp = 0.0;               ///< choir envelope (attack 5 ms, release = Ring)
        double uPrev = 0.0, fPrev = 0.0;     ///< ADAA: previous fold input and its antiderivative
        float dcX = 0.0f, dcY = 0.0f;

        void clear() noexcept
        {
            up2.reset();
            up4.reset();
            down2.reset();
            down4.reset();
            align = 0.0f;
            env = y = 0.0;
            uPrev = fPrev = choirAmp = 0.0;
            dcX = dcY = 0.0f;
        }
    };

    bool bypassTarget() const noexcept { return hostBypassed || target[params::bypass] >= 0.5f; }
    static float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

    static float approach (float v, float t, float coeff, float snap = 1.0e-7f) noexcept
    {
        v += coeff * (t - v);
        return std::abs (t - v) < snap ? t : v;
    }

    static double approachD (double v, double t, double coeff, double snap) noexcept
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

    double effectiveBetaTarget() const noexcept
    {
        return applyDetent (double (target[params::beta]), double (target[params::detent]) * 0.01);
    }

    /// Crush 0..50 %: blend in the 1-bit reconstruction at c = kStepMin; 50..100 %: full blend, step c -> kStepMax.
    void updateCrushShape() noexcept
    {
        const double c = double (crushS);
        blend = std::min (1.0, 2.0 * c);
        step = kStepMin + (kStepMax - kStepMin) * std::max (0.0, 2.0 * c - 1.0);
        stepScale = step * (1.0 - lambda);
    }

    /// Advances the shared choir phasors by one oversampled tick (called once per tick, before both channels).
    void advancePhasors() noexcept
    {
        for (std::size_t k = 0; k < std::size_t (kVoices); ++k)
        {
            const double r = rotRe[k] * zr[k] - rotIm[k] * zi[k];
            zi[k] = rotIm[k] * zr[k] + rotRe[k] * zi[k];
            zr[k] = r;
        }
    }

    /// Control-rate smoothing of beta / Root / Ring / Spread / Fold; recomputes the resonator and fold constants.
    void applyControl (bool force) noexcept
    {
        const double lbT = std::log (effectiveBetaTarget());
        const double lrT = std::log (double (target[params::rootHz]));
        const double ringT = target[params::ringMs], spreadT = target[params::spread] * 0.01, foldT = target[params::fold] * 0.01;
        bool moved = force;
        if (logBeta != lbT)
        {
            logBeta = approachD (logBeta, lbT, betaCoeff, 1.0e-9);
            moved = true;
        }
        if (logRoot != lrT)
        {
            logRoot = approachD (logRoot, lrT, rootCoeff, 1.0e-7);
            moved = true;
        }
        if (ringS != ringT)
        {
            ringS = approachD (ringS, ringT, ringCoeff, 1.0e-3);
            moved = true;
        }
        if (spreadS != spreadT)
        {
            spreadS = approachD (spreadS, spreadT, spreadCoeff, 1.0e-6);
            moved = true;
        }
        if (foldS != foldT)
        {
            foldS = approachD (foldS, foldT, foldCoeff, 1.0e-6);
            moved = true;
        }

        // Phasor hygiene: renormalise to |z| = 1 (rounding drift of the per-sample rotation).
        for (std::size_t k = 0; k < std::size_t (kVoices); ++k)
        {
            const double m = 1.0 / std::sqrt (zr[k] * zr[k] + zi[k] * zi[k]);
            zr[k] *= m;
            zi[k] *= m;
        }

        if (! moved)
            return;

        const double beta = std::exp (logBeta);
        lambda = 1.0 / beta;
        quartic = reciprocalQuartic (beta);
        choirRel = 1.0 - std::exp (-std::log (1000.0) / (ringS * 1.0e-3 * fi)); // amplitude -60 dB in Ring
        const double root = std::exp (logRoot);
        for (int k = 0; k < kVoices; ++k)
        {
            const int e = kVoiceExponent0 + k;
            const double hz = root * std::pow (beta, double (e));
            voiceHz[std::size_t (k)] = hz;
            const double w = 2.0 * std::numbers::pi * std::min (hz, 0.45 * fs) / fi;
            rotRe[std::size_t (k)] = std::cos (w);
            rotIm[std::size_t (k)] = std::sin (w);
            const double ph = 0.5 * double (e) * quartic.theta * spreadS;
            phCos[std::size_t (k)] = std::cos (ph);
            phSin[std::size_t (k)] = std::sin (ph);
        }

        const double newA = kFoldMax * std::pow (foldS, 1.5);
        if (newA != foldA || force)
        {
            foldA = newA;
            const double pa = std::numbers::pi * foldA;
            foldNorm = 1.0 / std::min (pa, 1.0);
            // Re-anchor the ADAA antiderivative to the new shape (never mix two shapes in one difference quotient).
            for (auto& c : ch)
                c.fPrev = residualAntiderivative (c.uPrev);
        }
        updateCrushShape();
    }

    /// F(u) = (1 - cos(pi A u)) / (pi A min(pi A, 1)) = 2 sin^2(pi A u / 2) / (...): no cancellation at small A.
    double antiderivative (double u) const noexcept
    {
        const double pa = std::numbers::pi * foldA;
        if (pa < 1.0e-9)
            return 0.5 * u * u;
        const double s = std::sin (0.5 * pa * u);
        return 2.0 * s * s * foldNorm / pa;
    }

    /// u + ADAA1[f - id](u): the identity passes exactly (Fold 0 = no droop, no half-sample delay); only the
    /// generated harmonics (the residual) are anti-aliased. fPrev holds the residual's antiderivative F - u^2 / 2.
    double residualAntiderivative (double u) const noexcept { return foldA * std::numbers::pi < 1.0e-6 ? 0.0 : antiderivative (u) - 0.5 * u * u; }

    double foldAdaa (Channel& c, double u) noexcept
    {
        if (foldA * std::numbers::pi < 1.0e-6)
        {
            c.uPrev = u;
            c.fPrev = 0.0;
            return u;
        }
        const double H = residualAntiderivative (u);
        const double du = u - c.uPrev;
        double h;
        if (std::abs (du) > 1.0e-7)
            h = (H - c.fPrev) / du;
        else
        {
            const double m = 0.5 * (u + c.uPrev);
            h = foldShape (m, foldA) - m;
        }
        c.uPrev = u;
        c.fPrev = H;
        return u + h;
    }

    /// One oversampled sample through encoder, choir and fold. `phaseSign` = -1 left, +1 right, 0 mono.
    float core (Channel& c, double x, double phaseSign, bool meter) noexcept
    {
        // envelope (input-proportional step: silence -> exactly zero 1-bit activity)
        const double ax = std::abs (x);
        c.env += (ax > c.env ? atk : rel) * (ax - c.env);
        if (c.env < 1.0e-20) // -400 dB: denormal guard only (keeps the engine exactly homogeneous at any level)
            c.env = 0.0;

        // 1-bit beta-encoder (greedy sign, Bernoulli-convolution reconstruction)
        const double pred = lambda * c.y;
        const bool bit = x >= pred;
        const double delta = stepScale * c.env;
        c.y = bit ? pred + delta : pred - delta;
        if (std::abs (c.y) < 1.0e-30)
            c.y = 0.0;
        const double dust = c.y - x;
        const double crushed = x + blend * dust;

        // Galois choir: five phase-coherent phasors (shared by both channels, advanced once per oversampled tick by
        // advancePhasors) voiced by this channel's choir envelope: attack kChoirAttackMs, release = Ring (T60).
        // Pure partials are what make the combination-tone lattice of the fold collapse exactly at algebraic beta;
        // noise-rung resonators smear it (T-017 report, section 3). Silence -> env -> amp -> exactly 0.
        c.choirAmp += (c.env > c.choirAmp ? choirAtk : choirRel) * (c.env - c.choirAmp);
        if (c.choirAmp < 1.0e-20)
            c.choirAmp = 0.0;
        double choir = 0.0;
        for (std::size_t k = 0; k < std::size_t (kVoices); ++k)
        {
            // Re(z e^{i s phi}) = zr cos phi - s zi sin phi (mono: s = 0, no rotation)
            const double v = phaseSign == 0.0 ? zr[k] : zr[k] * phCos[k] - phaseSign * zi[k] * phSin[k];
            choir += v;
        }
        choir *= kChoirLevel * c.choirAmp;
        if (meter)
            choirAmpSum += c.choirAmp * c.choirAmp;

        const double u = crushed + double (crystalS) * choir;
        const double out = foldAdaa (c, u);

        if (meter)
        {
            bitReg = (bitReg << 1) | (bit ? 1u : 0u);
            plusBits += bit ? 1u : 0u;
            ++totalBits;
            sumDust += dust * dust;
            if (c.env > 1.0e-6)
            {
                const double v = c.y / (step * c.env);
                const int b = std::clamp (int ((v + 1.0) * 0.5 * double (kHistogramBins)), 0, int (kHistogramBins) - 1);
                ++hist[std::size_t (b)];
            }
        }
        return float (out);
    }

    /// Host sample -> os samples at the internal rate.
    void upsample (Channel& c, float x, float* out) noexcept
    {
        if (os == 4)
        {
            float a2[2];
            c.up2.process (x, a2);
            c.up4.process (a2[0], out);
            c.up4.process (a2[1], out + 2);
        }
        else if (os == 2)
            c.up2.process (x, out);
        else
            out[0] = x;
    }

    /// os internal-rate samples -> one host sample, DC-blocked.
    float downsample (Channel& c, const float* in) noexcept
    {
        float wet;
        // A halfband up + down pair delays by 2J - 3/2 samples of its base rate (the decimator output is aligned to the
        // second input): one alignment sample at the fastest rate makes the total an integer number of host samples.
        if (os == 4)
        {
            // 1-sample alignment at 4x, then 4x -> 2x -> host: 2 x (61 + (29 + 1) / 2) / 2 = 38 host samples
            const float d = c.align;
            c.align = in[3];
            const float b0 = c.down4.process (d, in[0]);
            const float b1 = c.down4.process (in[1], in[2]);
            wet = c.down2.process (b0, b1);
        }
        else if (os == 2)
        {
            // 1-sample alignment at 2x: (61 + 1) / 2 = 31 host samples
            const float d = c.align;
            c.align = in[1];
            wet = c.down2.process (d, in[0]);
        }
        else
            wet = in[0];

        const float yv = wet - c.dcX + dcR * c.dcY;
        c.dcX = wet;
        c.dcY = std::abs (yv) < 1.0e-30f ? 0.0f : yv;
        return c.dcY;
    }

    /// The wet path for one host sample of both channels (mono: left only). The shared choir phasors advance once
    /// per internal tick, before either channel reads them.
    void processWet (float xL, float xR, bool mono, float& wL, float& wR) noexcept
    {
        float aL[kMaxOs], aR[kMaxOs], oL[kMaxOs], oR[kMaxOs];
        upsample (ch[0], xL, aL);
        if (! mono)
            upsample (ch[1], xR, aR);
        for (int s = 0; s < os; ++s)
        {
            advancePhasors();
            oL[s] = core (ch[0], double (aL[s]), mono ? 0.0 : -1.0, true);
            if (! mono)
                oR[s] = core (ch[1], double (aR[s]), 1.0, false);
        }
        wL = downsample (ch[0], oL);
        wR = mono ? wL : downsample (ch[1], oR);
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
        // Hann coherent gain 1/2: a full-scale sine reads 0 dB at its bin.
        const float scale = 4.0f / (float (kFftSize) * float (kFftSize)) * 4.0f;
        for (std::size_t b = 0; b < kSpectrumBands; ++b)
        {
            float mx = 0.0f;
            for (int k = bandLo[b]; k < bandHi[b]; ++k)
                mx = std::max (mx, fftRe[std::size_t (k)] * fftRe[std::size_t (k)] + fftIm[std::size_t (k)] * fftIm[std::size_t (k)]);
            const float p = mx * scale * 0.25f;
            const float db = p > 1.0e-14f ? 10.0f * std::log10 (p) : -140.0f;
            frame.spectrum[b] = std::clamp ((db - kSpectrumFloorDb) / -kSpectrumFloorDb, 0.0f, 1.0f);
        }
    }

    void emitFrame() noexcept
    {
        const double beta = std::exp (logBeta);
        const int li = nearestLandmark (beta);
        const auto& L = kLandmarks[std::size_t (li)];
        const double off = beta - L.beta;
        const double r = captureRadius (li);
        const double near = std::max (0.0, 1.0 - std::abs (off) / r);

        frame.sequence = ++sequence;
        frame.sampleRate = float (fs);
        frame.latencySamples = float (latency);
        frame.oversampling = float (os);
        frame.betaKnob = target[params::beta];
        frame.beta = float (beta);
        frame.lambda = float (lambda);
        frame.detent = target[params::detent] * 0.01f;
        frame.crush = crushS;
        frame.fold = float (foldS);
        frame.foldDepth = float (foldA);
        frame.crystal = crystalS;
        frame.rootHz = float (std::exp (logRoot));
        frame.ringMs = float (ringS);
        frame.spread = float (spreadS);
        frame.mix = target[params::mix] * 0.01f;
        frame.landmarkIndex = float (li);
        frame.landmarkBeta = float (L.beta);
        frame.landmarkClass = float (int (L.kind));
        frame.landmarkOffset = float (off);
        frame.lock = float (near * near);
        frame.captured = std::abs (off) < 1.0e-9 ? 1.0f : 0.0f;
        frame.quarticA = float (quartic.a);
        frame.quarticB = float (quartic.b);
        frame.salemResidual = float (quartic.residual);
        frame.cosTheta = float (quartic.cosTheta);
        frame.theta = float (quartic.theta);
        const double st = std::sin (quartic.theta);
        frame.rootRe = { float (beta), float (lambda), float (quartic.cosTheta), float (quartic.cosTheta) };
        frame.rootIm = { 0.0f, 0.0f, float (st), float (-st) };

        // Voice levels: every voice is a unit phasor x kChoirLevel x choir envelope x Crystal (left), RMS = / sqrt 2.
        const double perOs = 1.0 / double (std::max<std::uint32_t> (1, totalBits));
        const double voiceRms = std::sqrt (choirAmpSum * perOs) * kChoirLevel * double (crystalS) * 0.7071067811865476;
        std::uint32_t active = 0;
        for (std::size_t k = 0; k < std::size_t (kVoices); ++k)
        {
            frame.voiceHz[k] = float (voiceHz[k]);
            const double rms = voiceRms;
            const float db = rms > 1.0e-7 ? float (20.0 * std::log10 (rms)) : -140.0f;
            frame.voiceLevel[k] = std::clamp ((db - kVoiceFloorDb) / -kVoiceFloorDb, 0.0f, 1.0f);
            active += frame.voiceLevel[k] > 0.0f ? 1u : 0u;
        }
        activeVoices = active;

        frame.bitDensity = totalBits > 0 ? float (double (plusBits) / double (totalBits)) : 0.5f;
        frame.dustRms = float (std::sqrt (sumDust * perOs));
        frame.dustDb = frame.dustRms > 1.0e-6f ? 20.0f * std::log10 (frame.dustRms) : -120.0f;
        std::uint32_t hmax = 0;
        for (auto h : hist)
            hmax = std::max (hmax, h);
        for (std::size_t b = 0; b < kHistogramBins; ++b)
            frame.histogram[b] = hmax > 0 ? float (hist[b]) / float (hmax) : 0.0f;
        for (std::size_t p = 0; p < kFoldCurvePoints; ++p)
        {
            const double u = -double (kFoldCurveSpan) + 2.0 * double (kFoldCurveSpan) * double (p) / double (kFoldCurvePoints - 1);
            frame.foldCurve[p] = float (foldShape (u, foldA) / double (kFoldCurveSpan));
        }
        frame.bits = bitReg;

        const double samples = double (kFrameSamples);
        frame.inputRms = float (std::sqrt (sumIn / samples));
        frame.outputRms = float (std::sqrt (sumOut / samples));
        frame.wetRms = float (std::sqrt (sumWet / samples));
        frame.wetDb = frame.wetRms > 1.0e-6f ? 20.0f * std::log10 (frame.wetRms) : -120.0f;
        frame.bypassed = bypassTarget() ? 1 : 0;
        if (frameCount++ % kSpectrumEvery == 0)
            computeSpectrum();
        ring->tryPush (frame); // drops if the GUI is not draining: never blocks

        frame.inputPeak = frame.outputPeak = 0.0f;
        sumIn = sumOut = sumWet = sumDust = 0.0;
        plusBits = totalBits = 0;
        hist.fill (0);
        choirAmpSum = 0.0;
        framePos = 0;
    }

    double fs = 48000.0, fi = 192000.0;
    int os = 4, latency = 38;
    bool prepared = false, hostBypassed = false;
    std::array<float, std::size_t (params::count)> target {};

    std::array<Channel, 2> ch;
    std::array<std::vector<float>, 2> dryLine;
    std::uint32_t dryPos = 0, dryMask = 0;
    int controlPos = 0;

    // control-rate state
    double logBeta = 0.5435, logRoot = 5.39, ringS = 800.0, spreadS = 0.5, foldS = 0.4, foldA = 0.0, foldNorm = 1.0;
    double betaCoeff = 0.01, rootCoeff = 0.01, ringCoeff = 0.01, spreadCoeff = 0.01, foldCoeff = 0.01;
    double lambda = 0.58, choirRel = 1.0e-4;
    Quartic quartic {};
    std::array<double, kVoices> voiceHz {}, rotRe {}, rotIm {}, phCos {}, phSin {};
    std::array<double, kVoices> zr {}, zi {}; ///< shared choir phasors

    // per-sample state
    float crushS = 0.7f, crystalS = 0.5f;
    double blend = 1.0, step = 1.25, stepScale = 0.5, atk = 0.005, rel = 1.0e-4, choirAtk = 0.001;
    float dryG = 1.0f, wetG = 0.0f, dryT = 1.0f, wetT = 0.0f, gain = 1.0f, gainT = 1.0f, dcR = 0.9993f;
    float crushCoeff = 0.001f, crystalCoeff = 0.001f, mixCoeff = 0.001f, gainCoeff = 0.001f;
    float bypassMix = 0.0f, bypassStep = 0.001f;

    // telemetry
    MeteringSnapshot* meters = nullptr;
    std::unique_ptr<TelemetryRing> ring;
    SalemTelemetryFrame frame {};
    std::uint32_t sequence = 0, framePos = 0, frameCount = 0, activeVoices = 0;
    double sumIn = 0.0, sumOut = 0.0, sumWet = 0.0, sumDust = 0.0;
    std::uint32_t plusBits = 0, totalBits = 0;
    std::uint64_t bitReg = 0;
    std::array<std::uint32_t, kHistogramBins> hist {};
    double choirAmpSum = 0.0;
    dsp::RealFft fft;
    std::vector<float> fftIn, fftRe, fftIm, specBuf, hann;
    int specPos = 0;
    std::array<int, kSpectrumBands> bandLo {}, bandHi {};
};

} // namespace sousa::salem

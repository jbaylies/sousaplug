// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX stereo engine (T-015). Framework-free; owned by BloomMatrixProcessor. Zero latency.
//
//   in L/R ─┬──────────────────────────────────────────────────────────────────────── dry ──────────┐
//           └─ sanitise ─ Low Cut (2-pole SVF HP) ─ Pre-Delay ─┬─ sqrt(1 - Bloom) ─► core (direct)    │
//                                                               └─ sqrt(Bloom) ─────► S0 (swell)      │
//        tank (bloom_tank.h): S0 ─shear─► S1 ─shear─► Ramanujan core ─► c_L, c_R ─► wet scale        │
//        ─► Width (M/S) ─► equal-power Mix ◄───────────────────────────────────────────────────────┘
//        ─► Output gain ─► bypass crossfade (20 ms, to the dry input) ─► out
//
//   * Decay sets the core RT60 (per-line gains exp(-ln1000 m / (fs T60))). Damping sets the RT60 at 5 kHz to
//     T60 (1 - 0.8 Damping). Swell is the CREST TIME of the swell path: the energy model (bloom_model.h) picks the
//     swell-stage RT60 Ts that puts the crest there, clamped to Ts <= T60 (a swell slower than the tail would
//     lengthen the tail beyond Decay), so a swell can crest at most ~0.15 T60 + 28 ms after the hit.
//   * Wet level: unit energy injection with a partial Decay compensation (T60 / 2 s)^(-1/4), calibrated so that
//     white noise gives wet RMS ~= input RMS at Decay 2 s, Bloom 0.
//   * Control rate: Decay / Swell / Damping are smoothed in the log domain every kControl samples, and the tank's
//     per-line gains are recomputed only when they moved. Everything else is smoothed per sample. Control ticks
//     count host samples globally, so the output is bit-identical for any host block size.
//   * Non-finite input never enters the tank (it is replaced by 0 on the wet path); the dry path passes it.
//
// Threads: prepare() message thread (allocates); setParameter() / process() audio thread (no allocation, no locks);
// telemetry().tryPop() GUI thread. MeteringSnapshot (optional) is max-merged per process() call.

#pragma once

#include "bloom_model.h"
#include "bloom_params.h"
#include "bloom_radius_table.h"
#include "bloom_tank.h"
#include "bloom_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>

namespace sousa::bloom
{

class BloomEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<BloomTelemetryFrame, 64>;

    static constexpr int kControl = 32;          ///< control-rate period (host samples)
    static constexpr double kWetCalibration = 2.108; ///< see header: wet ~= input RMS on noise at Decay 2 s, Bloom 0
    static constexpr double kHfSpan = 0.8;       ///< Damping 100 % -> 5 kHz RT60 = 0.2 x Decay

    BloomEngine() : ring (std::make_unique<TelemetryRing>()), model (std::make_unique<BloomModel>())
    {
        for (int i = 0; i < params::count; ++i)
            target[std::size_t (i)] = params::spec (i).defaultValue;
    }

    /// Allocates. Message thread, audio stopped.
    void prepare (double sampleRate)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        tank.prepare (fs, double (params::spec (params::decayS).maxValue), double (params::spec (params::decayS).maxValue));

        std::size_t pd = 1;
        while (pd < std::size_t (std::ceil (double (params::spec (params::predelayMs).maxValue) * 1.0e-3 * fs)) + 4)
            pd <<= 1;
        for (auto& d : preLine)
            d.assign (pd, 0.0f);
        preMask = std::uint32_t (pd - 1);

        auto tau = [this] (int index) { return perSampleCoeff (params::spec (index).smoothingMs * 1.0e-3); };
        bloomCoeff = tau (params::bloom);
        mixCoeff = tau (params::mix);
        widthCoeff = tau (params::width);
        gainCoeff = tau (params::outputDb);
        cutCoeff = tau (params::lowCutHz);
        preCoeff = tau (params::predelayMs);
        auto ctl = [this] (int index) { return float (1.0 - std::exp (-double (kControl) / (params::spec (index).smoothingMs * 1.0e-3 * fs))); };
        decayCoeff = ctl (params::decayS);
        swellCoeff = ctl (params::swellMs);
        dampCoeff = ctl (params::damping);
        bypassStep = float (1.0 / std::max (1.0, params::kBypassFadeMs * 1.0e-3 * fs));

        prepared = true;
        reset();
    }

    /// Clears all audio state and jumps every smoother to its target.
    void reset() noexcept
    {
        tank.reset();
        for (auto& d : preLine)
            std::fill (d.begin(), d.end(), 0.0f);
        prePos = 0;
        cut = {};
        bloomS = target[params::bloom] * 0.01f;
        cutS = target[params::lowCutHz];
        preS = target[params::predelayMs];
        widthS = target[params::width] * 0.01f;
        mixTargets (target[params::mix]);
        dryG = dryT;
        wetG = wetT;
        gain = gainT = dbToGain (target[params::outputDb]);
        bypassMix = bypassTarget() ? 1.0f : 0.0f;
        logDecayS = std::log (double (target[params::decayS]));
        swellS = target[params::swellMs];
        dampS = target[params::damping] * 0.01f;
        updateCut();
        cutCountdown = 0;
        controlPos = 0;
        applyDecay();

        frame = {};
        framePos = 0;
        sumIn = sumOut = sumWet = 0.0;
        predictionDirty = true;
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

    int latencySamples() const noexcept { return 0; }
    /// Time for the tail to fall 90 dB at the current Decay (plus the pre-delay and the swell).
    int tailSamples() const noexcept
    {
        return int (std::ceil ((1.5 * std::exp (logDecayS) + 1.0e-3 * (preS + swellS)) * fs));
    }
    double sampleRate() const noexcept { return fs; }
    const BloomTank& getTank() const noexcept { return tank; }
    BloomTank& getTank() noexcept { return tank; }
    const BloomModel& getModel() const noexcept { return *model; }
    double swellRt() const noexcept { return tsCurrent; }
    double decaySmoothed() const noexcept { return std::exp (logDecayS); }
    double wetScale() const noexcept { return wetScaleS; }

    /// In-place processing. `right == nullptr`: mono (the wet is the mid of the tank's stereo output).
    void process (float* left, float* right, int n) noexcept
    {
        if (! prepared)
            return; // never prepared: pass the input through untouched
        const bool mono = right == nullptr;
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            if (controlPos == 0)
                controlTick();
            controlPos = (controlPos + 1) % kControl;

            const float inL = left[i];
            const float inR = mono ? inL : right[i];

            // --- per-sample smoothers ---------------------------------------------------------------------------
            bloomS = approach (bloomS, target[params::bloom] * 0.01f, bloomCoeff);
            widthS += widthCoeff * (target[params::width] * 0.01f - widthS);
            preS = approach (preS, target[params::predelayMs], preCoeff, 1.0e-4f);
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

            // --- wet input: sanitise, Low Cut, Pre-Delay ---------------------------------------------------------
            const float xL = highpass (cut[0], std::isfinite (inL) ? inL : 0.0f);
            const float xR = mono ? xL : highpass (cut[1], std::isfinite (inR) ? inR : 0.0f);
            preLine[0][prePos & preMask] = xL;
            preLine[1][prePos & preMask] = xR;
            const float pdl = preS * 1.0e-3f * float (fs);
            const int pi0 = int (pdl);
            const float pf = pdl - float (pi0);
            auto tap = [&] (const std::vector<float>& d) {
                const float a = d[(prePos - std::uint32_t (pi0)) & preMask];
                const float b = d[(prePos - std::uint32_t (pi0) - 1u) & preMask];
                return a + pf * (b - a);
            };
            const float pL = tap (preLine[0]), pR = tap (preLine[1]);
            ++prePos;

            // --- tank -------------------------------------------------------------------------------------------
            const float direct = std::sqrt (std::max (0.0f, 1.0f - bloomS)), swell = std::sqrt (bloomS);
            float tL, tR;
            tank.tick (direct * pL, direct * pR, swell * pL, swell * pR, tL, tR, (framePos & 3u) == 0u);
            float wl = float (wetScaleS) * tL, wr = float (wetScaleS) * tR;
            if (mono)
                wl = wr = 0.5f * (wl + wr) * 1.41421356f;
            else
            {
                const float m = 0.5f * (wl + wr), s = 0.5f * (wl - wr) * widthS;
                wl = m + s;
                wr = m - s;
            }

            // --- mix, output, bypass ----------------------------------------------------------------------------
            float ol = gain * (dryG * inL + wetG * wl);
            float orr = gain * (dryG * inR + wetG * wr);
            const float bt = bypassTarget() ? 1.0f : 0.0f;
            if (bypassMix != bt)
                bypassMix = bt > bypassMix ? std::min (bt, bypassMix + bypassStep) : std::max (bt, bypassMix - bypassStep);
            if (bypassMix >= 1.0f)
            {
                ol = inL;
                orr = inR;
            }
            else if (bypassMix > 0.0f)
            {
                ol += bypassMix * (inL - ol);
                orr += bypassMix * (inR - orr);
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
            sumWet += 0.5 * (double (wl) * wl + double (wr) * wr);
            if (++framePos == kFrameSamples)
                emitFrame();
        }

        if (meters != nullptr)
        {
            atomicMax (meters->inputPeakL, inPkL);
            atomicMax (meters->inputPeakR, mono ? inPkL : inPkR);
            atomicMax (meters->outputPeakL, outPkL);
            atomicMax (meters->outputPeakR, mono ? outPkL : outPkR);
            meters->activeVoiceOrModeCount.store (activeNodes, std::memory_order_relaxed);
        }
    }

private:
    struct Svf
    {
        float ic1 = 0.0f, ic2 = 0.0f;
    };
    static constexpr float kSvfK = 1.41421356f; // Butterworth

    bool bypassTarget() const noexcept { return hostBypassed || target[params::bypass] >= 0.5f; }
    static float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

    static float approach (float v, float t, float coeff, float snap = 1.0e-7f) noexcept
    {
        v += coeff * (t - v);
        return std::abs (t - v) < snap ? t : v;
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

    /// Control-rate smoothing of Decay / Swell / Damping; tank gains recomputed only when they moved.
    void controlTick() noexcept
    {
        const double logT = std::log (double (target[params::decayS]));
        const float swellT = target[params::swellMs], dampT = target[params::damping] * 0.01f;
        bool moved = false;
        if (logDecayS != logT)
        {
            logDecayS += decayCoeff * (logT - logDecayS);
            if (std::abs (logT - logDecayS) < 1.0e-5)
                logDecayS = logT;
            moved = true;
        }
        if (swellS != swellT)
        {
            swellS += swellCoeff * (swellT - swellS);
            if (std::abs (swellT - swellS) < 1.0e-3f)
                swellS = swellT;
            moved = true;
        }
        if (dampS != dampT)
        {
            dampS += dampCoeff * (dampT - dampS);
            if (std::abs (dampT - dampS) < 1.0e-5f)
                dampS = dampT;
            moved = true;
        }
        if (moved)
            applyDecay();
    }

    void applyDecay() noexcept
    {
        const double t60 = std::exp (logDecayS);
        tsCurrent = model->swellRtFor (1.0e-3 * swellS, t60);
        tank.setDecay (t60, tsCurrent, 1.0 - kHfSpan * double (dampS));
        wetScaleS = kWetCalibration * std::pow (t60 / 2.0, -0.25);
        predictionDirty = true;
    }

    static void atomicMax (std::atomic<float>& a, float v) noexcept
    {
        float prev = a.load (std::memory_order_relaxed);
        while (v > prev && ! a.compare_exchange_weak (prev, v, std::memory_order_relaxed))
        {
        }
    }

    static float energyLevel (float ms) noexcept
    {
        if (! (ms > 1.0e-14f))
            return 0.0f;
        const float db = 10.0f * std::log10 (ms);
        return std::clamp ((db - kEnergyFloorDb) / -kEnergyFloorDb, 0.0f, 1.0f);
    }

    void emitFrame() noexcept
    {
        const double t60 = std::exp (logDecayS);
        if (predictionDirty || bloomS != lastPredBloom)
        {
            prediction = model->predict (double (bloomS), tsCurrent, t60);
            swellPrediction = model->crestSeconds (tsCurrent, t60);
            const auto r = RadiusTable::lookup (tsCurrent, t60);
            radius = r;
            lastPredBloom = bloomS;
            predictionDirty = false;
        }

        std::array<float, kTotalLines> e {};
        tank.takeEnergies (e);
        const float perSample = 4.0f / float (kFrameSamples); // metered every 4th sample
        double eCore = 0.0, eSwell = 0.0;
        std::uint32_t active = 0;
        for (int i = 0; i < kTotalLines; ++i)
        {
            const float ms = e[std::size_t (i)] * perSample;
            const float lvl = energyLevel (ms);
            if (i < kCoreLines)
            {
                frame.coreEnergy[std::size_t (i)] = lvl;
                eCore += ms;
            }
            else
            {
                frame.swellEnergy[std::size_t (i - kCoreLines)] = lvl;
                eSwell += ms;
            }
            active += lvl > 0.0f ? 1u : 0u;
        }
        activeNodes = active;

        const double samples = double (kFrameSamples);
        frame.sequence = ++sequence;
        frame.sampleRate = float (fs);
        frame.bloom = bloomS;
        frame.swellMs = target[params::swellMs];
        frame.decayS = float (t60);
        frame.damping = dampS;
        frame.predelayMs = preS;
        frame.lowCutHz = cutS;
        frame.mix = target[params::mix] * 0.01f;
        frame.width = widthS;
        frame.swellRtS = float (tsCurrent);
        frame.crestMs = float (1000.0 * prediction.crestSeconds);
        frame.swellCrestMs = float (1000.0 * swellPrediction);
        frame.swellDepthDb = float (prediction.depthDb);
        frame.numericalRadius = radius.w;
        frame.matrixNorm = radius.norm;
        frame.transientGainDb = 20.0f * std::log10 (std::max (radius.peak, 1.0e-6f));
        frame.loopGain = float (tank.loopGain());
        frame.guaranteeDb = float (tank.getCertificate().boundDb());
        frame.swellShare = eCore + eSwell > 1.0e-20 ? float (eSwell / (eCore + eSwell)) : 0.0f;
        frame.inputRms = float (std::sqrt (sumIn / samples));
        frame.outputRms = float (std::sqrt (sumOut / samples));
        frame.wetRms = float (std::sqrt (sumWet / samples));
        frame.wetDb = frame.wetRms > 1.0e-6f ? 20.0f * std::log10 (frame.wetRms) : -120.0f;
        frame.bypassed = bypassTarget() ? 1 : 0;
        frame.bloomCurve = prediction.curve;
        ring->tryPush (frame); // drops if the GUI is not draining: never blocks

        frame.inputPeak = frame.outputPeak = 0.0f;
        sumIn = sumOut = sumWet = 0.0;
        framePos = 0;
    }

    double fs = 48000.0;
    bool prepared = false, hostBypassed = false;
    std::array<float, std::size_t (params::count)> target {};

    BloomTank tank;
    std::array<std::vector<float>, 2> preLine;
    std::uint32_t prePos = 0, preMask = 0;
    std::array<Svf, 2> cut {};
    float svfA1 = 1.0f, svfA2 = 0.0f, svfA3 = 0.0f;
    int cutCountdown = 0, controlPos = 0;

    // smoothed values
    float bloomS = 0.7f, cutS = 80.0f, preS = 0.0f, widthS = 1.0f, swellS = 200.0f, dampS = 0.35f;
    double logDecayS = 1.386, tsCurrent = 0.5, wetScaleS = 1.0;
    float dryG = 1.0f, wetG = 0.0f, dryT = 1.0f, wetT = 0.0f, gain = 1.0f, gainT = 1.0f;
    float bloomCoeff = 0.001f, mixCoeff = 0.001f, widthCoeff = 0.001f, gainCoeff = 0.001f, cutCoeff = 0.001f, preCoeff = 0.001f;
    float decayCoeff = 0.01f, swellCoeff = 0.01f, dampCoeff = 0.01f;
    float bypassMix = 0.0f, bypassStep = 0.001f;

    // telemetry
    MeteringSnapshot* meters = nullptr;
    std::unique_ptr<TelemetryRing> ring;
    std::unique_ptr<BloomModel> model;
    BloomModel::Prediction prediction {};
    double swellPrediction = 0.0;
    RadiusTable::Value radius { 0.0f, 0.0f, 1.0f };
    float lastPredBloom = -1.0f;
    bool predictionDirty = true;
    BloomTelemetryFrame frame {};
    std::uint32_t sequence = 0, framePos = 0, activeNodes = 0;
    double sumIn = 0.0, sumOut = 0.0, sumWet = 0.0;
};

} // namespace sousa::bloom

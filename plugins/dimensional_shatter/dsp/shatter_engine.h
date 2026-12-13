// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// DIMENSIONAL SHATTER stereo engine (T-011). Framework-free; owned by DimensionalShatterProcessor.
//
// Signal flow (per host sample, zero reported latency: the dry path is untouched):
//   dry L/R ─┬─────────────────────────────────────────────────────────────┐
//            └─ 2 x one-pole anti-alias LP ─► resample to the mesh clock ──► WaveguideMesh (16-tick blocks)
//                 fm = 48 kHz / Size, phase accumulator,   linear interp       │ pan-weighted pickups
//               ◄── Catmull-Rom interp at (now - 18 mesh ticks) ◄── 2 x one-pole LP (mesh rate) ◄─┘
//   wet ─► Width (M/S) ─► equal-power Mix with dry ─► Output gain ─► bypass crossfade (20 ms) ─► out
//
// Size changes the mesh CLOCK, never a delay length: the mesh keeps fixed integer lines (and its passivity proof,
// shatter_mesh.h), the room scales in time like a tape-speed change (Doppler glide while Size moves), and the CPU
// cost is independent of the host sample rate (mesh ticks/s = 48000 / Size). Everything outside the mesh loop is a
// convex-combination one-pole or an interpolator: bounded input -> bounded output under any automation.
//
// Determinism: all smoothing runs per host sample or per mesh block (a fixed number of mesh ticks), parameter
// targets change only through setParameter(), so the output does not depend on the host block size.
//
// Threads: prepare() message thread (allocates); setParameter() / process() audio thread (no allocation, no
// locks); telemetry().tryPop() GUI thread. MeteringSnapshot (optional) is max-merged per process() call.

#pragma once

#include "shatter_mesh.h"
#include "shatter_params.h"
#include "shatter_telemetry.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>

namespace sousa::shatter
{

class ShatterEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<ShatterTelemetryFrame, 64>;

    /// Wet pickup calibration: white noise in -> wet RMS ~ input RMS at the defaults (2.0D, 50 %, 2.5 s, 100 %; 3.0D ~ -1.3 dB).
    static constexpr float kWetGain = 1.10f;
    /// Wet path delay in mesh ticks (block fill + interpolation look-ahead). Pure pre-delay of the reverb (0.4 ms).
    static constexpr int kOutputLag = 18;

    ShatterEngine() : ring (std::make_unique<TelemetryRing>())
    {
        for (int i = 0; i < params::count; ++i)
            target[std::size_t (i)] = params::spec (i).defaultValue;
    }

    /// Allocates (mesh lines). Message thread, audio stopped.
    void prepare (double sampleRate)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        mesh.prepare();
        prepared = true;
        auto tau = [this] (int index) { return perSampleCoeff (params::spec (index).smoothingMs * 1.0e-3); };
        sizeCoeff = tau (params::size);
        mixCoeff = tau (params::mix);
        widthCoeff = tau (params::width);
        gainCoeff = tau (params::outputDb);
        bypassStep = float (1.0 / std::max (1.0, params::kBypassFadeMs * 1.0e-3 * fs));
        frameAlpha = float (1.0 - std::exp (-double (kFrameSamples) / (0.08 * fs)));
        reset();
    }

    /// Clears all audio state and jumps every smoother to its target.
    void reset() noexcept
    {
        mesh.reset();
        dimS = target[params::dimension];
        disS = target[params::disorder] * 0.01f;
        rtS = target[params::decayS];
        dampS = target[params::damp] * 0.01f;
        sizeS = target[params::size] * 0.01f;
        widthS = target[params::width] * 0.01f;
        mixTargets (target[params::mix]);
        dryG = dryT;
        wetG = wetT;
        gain = gainT = dbToGain (target[params::outputDb]);
        bypassMix = bypassTarget () ? 1.0f : 0.0f;
        acc = 0.0;
        ticksIn = 0;
        fill = 0;
        prevInL = prevInR = 0.0f;
        inLp[0] = inLp[1] = inLp[2] = inLp[3] = 0.0f;
        outLp[0] = outLp[1] = outLp[2] = outLp[3] = 0.0f;
        histL.fill (0.0f);
        histR.fill (0.0f);
        nodeSmooth.fill (0.0f);
        frame = {};
        framePos = 0;
        frameTicks = 0;
        sumIn = sumOut = wetEL = wetER = 0.0;
        updateRates();
        pushMeshParams();
        mesh.clearEnergy();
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
    const WaveguideMesh& getMesh() const noexcept { return mesh; }
    double sampleRate() const noexcept { return fs; }
    double meshRate() const noexcept { return kDesignRate / double (sizeS); }

    /// The reverb tail: RT60 plus the slowest line round trip, in host samples.
    int tailSamples() const noexcept { return int (std::ceil ((double (target[params::decayS]) * 1.25 + 0.05) * fs)); }

    /// In-place processing. `right == nullptr`: mono (L feeds both mesh inputs, the output is the L/R mean).
    void process (float* left, float* right, int n) noexcept
    {
        if (! prepared)
            return; // never prepared: pass the input through untouched
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;
        const bool mono = right == nullptr;

        for (int i = 0; i < n; ++i)
        {
            const float dryL = left[i];
            const float dryR = mono ? dryL : right[i];

            // --- per-sample smoothers -----------------------------------------------------------------------
            const float sizeT = target[params::size] * 0.01f;
            if (sizeS != sizeT)
            {
                sizeS += sizeCoeff * (sizeT - sizeS);
                if (std::abs (sizeT - sizeS) < 1.0e-6f)
                    sizeS = sizeT;
                if (++rateCountdown >= 16 || sizeS == sizeT)
                    updateRates();
            }
            widthS += widthCoeff * (target[params::width] * 0.01f - widthS);
            dryG += mixCoeff * (dryT - dryG);
            wetG += mixCoeff * (wetT - wetG);
            gain += gainCoeff * (gainT - gain);

            // --- into the mesh clock ---------------------------------------------------------------------------
            // A non-finite sample must never enter the recirculating mesh (it would never decay): replace by 0.
            const float meshL = std::isfinite (dryL) ? dryL : 0.0f;
            const float meshR = std::isfinite (dryR) ? dryR : 0.0f;
            inLp[0] += inK * (meshL - inLp[0]);
            inLp[1] += inK * (inLp[0] - inLp[1]);
            inLp[2] += inK * (meshR - inLp[2]);
            inLp[3] += inK * (inLp[2] - inLp[3]);
            const float curL = inLp[1], curR = inLp[3];

            acc += ratio;
            while (acc >= 1.0)
            {
                acc -= 1.0;
                const float f = float (acc / ratio); // tick lies f host samples before this one
                blockInL[fill] = curL - f * (curL - prevInL);
                blockInR[fill] = curR - f * (curR - prevInR);
                ++ticksIn;
                if (++fill == kBlock)
                    runMeshBlock();
            }
            prevInL = curL;
            prevInR = curR;

            // --- out of the mesh clock: Catmull-Rom at mesh time (now - kOutputLag) --------------------------------
            const std::uint32_t base = ticksIn - 1u - std::uint32_t (kOutputLag);
            const float t = float (acc);
            float wl = kWetGain * catmullRom (histL, base, t);
            float wr = kWetGain * catmullRom (histR, base, t);

            const float m = 0.5f * (wl + wr), s = 0.5f * (wl - wr) * widthS;
            wl = m + s;
            wr = m - s;

            float ol = gain * (dryG * dryL + wetG * wl);
            float orr = gain * (dryG * dryR + wetG * wr);

            // Bypass crossfade (linear, kBypassFadeMs); a settled bypass outputs the input bit-exactly.
            const float bt = bypassTarget() ? 1.0f : 0.0f;
            if (bypassMix != bt)
                bypassMix = bt > bypassMix ? std::min (bt, bypassMix + bypassStep) : std::max (bt, bypassMix - bypassStep);
            if (bypassMix >= 1.0f)
            {
                ol = dryL;
                orr = dryR;
            }
            else if (bypassMix > 0.0f)
            {
                ol += bypassMix * (dryL - ol);
                orr += bypassMix * (dryR - orr);
            }

            if (mono)
                left[i] = bypassMix >= 1.0f ? dryL : 0.5f * (ol + orr);
            else
            {
                left[i] = ol;
                right[i] = orr;
            }

            // --- meters / telemetry -------------------------------------------------------------------------
            const float outL = left[i], outR = mono ? left[i] : right[i];
            inPkL = std::max (inPkL, std::fabs (dryL));
            inPkR = std::max (inPkR, std::fabs (dryR));
            outPkL = std::max (outPkL, std::fabs (outL));
            outPkR = std::max (outPkR, std::fabs (outR));
            frame.inputPeak = std::max (frame.inputPeak, std::max (std::fabs (dryL), std::fabs (dryR)));
            frame.outputPeak = std::max (frame.outputPeak, std::max (std::fabs (outL), std::fabs (outR)));
            sumIn += 0.5 * (double (dryL) * dryL + double (dryR) * dryR);
            sumOut += 0.5 * (double (outL) * outL + double (outR) * outR);
            wetEL += double (wl) * wl;
            wetER += double (wr) * wr;
            if (++framePos == kFrameSamples)
                emitFrame();
        }

        if (meters != nullptr)
        {
            atomicMax (meters->inputPeakL, inPkL);
            atomicMax (meters->inputPeakR, mono ? inPkL : inPkR);
            atomicMax (meters->outputPeakL, outPkL);
            atomicMax (meters->outputPeakR, mono ? outPkL : outPkR);
            meters->activeVoiceOrModeCount.store (std::uint32_t (std::lround (frame.activeNodes)), std::memory_order_relaxed);
        }
    }

private:
    bool bypassTarget() const noexcept { return hostBypassed || target[params::bypass] >= 0.5f; }

    static float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

    float perSampleCoeff (double seconds) const noexcept
    {
        return seconds <= 0.0 ? 1.0f : float (1.0 - std::exp (-1.0 / (seconds * fs)));
    }

    void mixTargets (float mixPercent) noexcept
    {
        const float m = 0.5f * 3.14159265f * std::clamp (mixPercent * 0.01f, 0.0f, 1.0f);
        dryT = mixPercent <= 0.0f ? 1.0f : std::cos (m);
        wetT = mixPercent >= 100.0f ? 1.0f : std::sin (m);
    }

    /// Mesh clock ratio and anti-alias corners from the smoothed Size.
    void updateRates() noexcept
    {
        rateCountdown = 0;
        const double fm = kDesignRate / double (sizeS);
        ratio = fm / fs;
        const double fc = 0.45 * std::min (fs, fm);
        inK = float (1.0 - std::exp (-2.0 * 3.14159265358979323846 * fc / fs));
        outK = float (1.0 - std::exp (-2.0 * 3.14159265358979323846 * fc / fm));
    }

    void pushMeshParams() noexcept
    {
        MeshParams p;
        p.coupling = params::couplingForDimension (dimS);
        p.disorder = disS;
        p.rt60 = rtS;
        p.damp = dampS;
        p.meshRate = kDesignRate / double (sizeS);
        mesh.updateCoefficients (p);
    }

    /// Mesh-rate smoothing (per block of kBlock ticks), then the block itself.
    void runMeshBlock() noexcept
    {
        fill = 0;
        const double blockSeconds = double (kBlock) / (kDesignRate / double (sizeS));
        auto smooth = [blockSeconds] (float& v, float t, int index, float snap)
        {
            if (v == t)
                return;
            const double tau = params::spec (index).smoothingMs * 1.0e-3;
            v += float (1.0 - std::exp (-blockSeconds / tau)) * (t - v);
            if (std::abs (t - v) < snap)
                v = t;
        };
        smooth (dimS, target[params::dimension], params::dimension, 1.0e-5f);
        smooth (disS, target[params::disorder] * 0.01f, params::disorder, 1.0e-5f);
        smooth (rtS, target[params::decayS], params::decayS, 1.0e-4f);
        smooth (dampS, target[params::damp] * 0.01f, params::damp, 1.0e-5f);
        pushMeshParams();

        float yL[kBlock], yR[kBlock];
        mesh.processBlock (blockInL, blockInR, yL, yR);
        frameTicks += kBlock;

        // Mesh-rate anti-alias LP, then into the history ring at the ticks' indices.
        std::uint32_t idx = ticksIn - std::uint32_t (kBlock);
        for (int i = 0; i < kBlock; ++i, ++idx)
        {
            outLp[0] += outK * (yL[i] - outLp[0]);
            outLp[1] += outK * (outLp[0] - outLp[1]);
            outLp[2] += outK * (yR[i] - outLp[2]);
            outLp[3] += outK * (outLp[2] - outLp[3]);
            histL[idx & kHistMask] = outLp[1];
            histR[idx & kHistMask] = outLp[3];
        }
    }

    static constexpr std::uint32_t kHistSize = 64, kHistMask = kHistSize - 1;

    static float catmullRom (const std::array<float, kHistSize>& h, std::uint32_t base, float t) noexcept
    {
        const float y0 = h[(base - 1u) & kHistMask], y1 = h[base & kHistMask];
        const float y2 = h[(base + 1u) & kHistMask], y3 = h[(base + 2u) & kHistMask];
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }

    static void atomicMax (std::atomic<float>& a, float v) noexcept
    {
        float prev = a.load (std::memory_order_relaxed);
        while (v > prev && ! a.compare_exchange_weak (prev, v, std::memory_order_relaxed))
        {
        }
    }

    void emitFrame() noexcept
    {
        // Node energy: mean pressure^2 per mesh tick since the last frame, smoothed over ~80 ms.
        const auto& e = mesh.nodeEnergy();
        const float perTick = frameTicks > 0 ? 1.0f / float (frameTicks) : 0.0f;
        double sum = 0.0, sum2 = 0.0, ci = 0.0, cj = 0.0, cz = 0.0;
        float peak = 0.0f;
        for (int n = 0; n < kNodes; ++n)
        {
            auto& sm = nodeSmooth[std::size_t (n)];
            sm += frameAlpha * (e[std::size_t (n)] * perTick - sm);
            if (! (sm > 1.0e-30f)) // also clears NaN (cannot happen; belt and braces for the GUI)
                sm = 0.0f;
            sum += sm;
            sum2 += double (sm) * sm;
            peak = std::max (peak, sm);
            const auto c = nodeCoords (n);
            ci += double (sm) * c.i;
            cj += double (sm) * c.j;
            cz += double (sm) * c.z;
        }
        mesh.clearEnergy();
        frameTicks = 0;

        const bool silent = sum < 1.0e-24;
        const double pr = silent ? 0.0 : (sum * sum) / (double (kNodes) * sum2);
        frame.participation = float (pr);
        frame.activeNodes = float (pr * kNodes);
        frame.localization = silent ? 0.0f : float (std::clamp (1.0 - (pr * kNodes - 1.0) / double (kNodes - 1), 0.0, 1.0));
        frame.meshEnergyDb = silent ? -120.0f : float (std::max (-120.0, 10.0 * std::log10 (sum / kNodes)));
        frame.centroidI = silent ? 5.5f : float (ci / sum);
        frame.centroidJ = silent ? 5.5f : float (cj / sum);
        frame.centroidZ = silent ? 1.5f : float (cz / sum);
        const float invPeak = peak > 0.0f ? 1.0f / peak : 0.0f;
        for (int n = 0; n < kNodes; ++n)
            frame.nodeLevel[std::size_t (n)] = std::sqrt (nodeSmooth[std::size_t (n)] * invPeak);

        frame.sequence = ++sequence;
        frame.sampleRate = float (fs);
        frame.meshRate = float (kDesignRate / double (sizeS));
        frame.dimension = dimS;
        frame.disorder = disS;
        frame.decaySeconds = rtS;
        frame.size = sizeS;
        frame.damp = dampS;
        frame.mix = target[params::mix] * 0.01f;
        frame.inputRms = float (std::sqrt (sumIn / double (kFrameSamples)));
        frame.outputRms = float (std::sqrt (sumOut / double (kFrameSamples)));
        frame.wetRms = float (std::sqrt (0.5 * (wetEL + wetER) / double (kFrameSamples)));
        frame.stereoBalance = (wetEL + wetER) > 1.0e-20 ? float ((wetER - wetEL) / (wetER + wetEL)) : 0.0f;
        frame.bypassed = bypassTarget() ? 1 : 0;
        ring->tryPush (frame); // drops if the GUI is not draining: never blocks

        frame.inputPeak = frame.outputPeak = 0.0f;
        sumIn = sumOut = wetEL = wetER = 0.0;
        framePos = 0;
    }

    double fs = 48000.0;
    bool prepared = false;
    WaveguideMesh mesh;
    std::array<float, std::size_t (params::count)> target {};
    bool hostBypassed = false;

    // smoothed values
    float dimS = 2.0f, disS = 0.5f, rtS = 2.5f, dampS = 0.4f, sizeS = 1.0f, widthS = 1.0f;
    float dryG = 1.0f, wetG = 0.0f, dryT = 1.0f, wetT = 0.0f, gain = 1.0f, gainT = 1.0f;
    float sizeCoeff = 0.001f, mixCoeff = 0.001f, widthCoeff = 0.001f, gainCoeff = 0.001f;
    float bypassMix = 0.0f, bypassStep = 0.001f;
    int rateCountdown = 0;

    // resampling
    double ratio = 1.0, acc = 0.0;
    float inK = 1.0f, outK = 1.0f;
    float inLp[4] {}, outLp[4] {};
    float prevInL = 0.0f, prevInR = 0.0f;
    float blockInL[kBlock] {}, blockInR[kBlock] {};
    int fill = 0;
    std::uint32_t ticksIn = 0;
    std::array<float, kHistSize> histL {}, histR {};

    // telemetry
    MeteringSnapshot* meters = nullptr;
    std::unique_ptr<TelemetryRing> ring;
    ShatterTelemetryFrame frame {};
    std::array<float, kNodes> nodeSmooth {};
    float frameAlpha = 0.05f;
    std::uint32_t sequence = 0, framePos = 0;
    int frameTicks = 0;
    double sumIn = 0.0, sumOut = 0.0, wetEL = 0.0, wetER = 0.0;
};

} // namespace sousa::shatter

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION 24-voice structure-of-arrays SIMD bank (T-002, ADR-006).
//
//  * 24 voices = 6 groups x 4 float lanes (sousa::dsp::F4: NEON on Apple Silicon, SSE on x86-64).
//  * Same implicit trapezoidal step as QuinticLienardCore (shared ImplicitCoeffs / solveImplicit), same
//    three brackets, edge-step and slow-progress rules, vectorised with lane masks. The far-field root
//    bound (one pow) is computed per far lane, then the vector Newton continues. Lanes still unconverged
//    after kSimdIterations go to the scalar solveImplicit (0 lanes in T10 normal playing *and* in the
//    T10 hostile-input stress run).
//  * Loop order is sample-outer / group-inner so the out-of-order core overlaps the 6 independent
//    per-group dependency chains (measured 0.45 % of one M4 core for 24 voices at 48 kHz, T15).
//  * Chord mode: mono-sum input (L+R)/2 into every voice, each voice equal-power panned (alternating fan,
//    adjacent pitches on opposite sides). Output scaled by 1/sqrt(L + 1), L = sum min(1, r_v^2): equal to
//    the ADR-006 "latched count" when voices are latched or silent, continuous through Quench/ignition.
//    Single mode: voice 0 = left channel, voice 1 = right channel (hard-panned), constant 1/sqrt(2) so a
//    single latched voice has the same level in both modes.
//  * Input protection: C1-smooth rational soft clip 2 * tanh_pade(u / 2) before the core (T6).
//  * Control rate: all smoothing and coefficient updates happen on a fixed 16-sample grid counted in
//    absolute samples, and pan / gain move by per-sample linear ramps inside each sub-block, so output is
//    bit-identical for any host block size (T10 checks 1, 7, 16, 64, 333).
//  * Telemetry: one IgnitionTelemetryFrame every kFrameSamples (256) samples into an optional
//    LockFreeTelemetryRing (tryPush only; never blocks).
//
// Real-time safety: no allocation (all std::array), no locks, no I/O. process() is noexcept.

#pragma once

#include "ignition_telemetry.h"
#include "quintic_lienard.h"

#include <sousa_dsp/simd4.h>
#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace sousa::ignition
{

using TelemetryRing = sousa::LockFreeTelemetryRing<IgnitionTelemetryFrame, 64>;

/// Contract-level controls (T-001 report §3, ADR-006). These are *targets*; the bank smooths them.
struct IgnitionControls
{
    double igniteDb = -24.0;  ///< HostID 3, [-60, 0] dBFS
    double hysteresis = 0.5;  ///< HostID 4, [0, 1]
    double bloom = 0.03;      ///< HostID 5, mu in [0.005, 0.2]
    double quench = 0.0;      ///< HostID 6, [0, 1]
};

/// Closed-form contract mapping (pure functions so tests and the GUI read-outs share them).
namespace mapping
{
    inline double rhoFromHysteresis (double h) noexcept
    {
        return 0.85 * std::pow (0.25 / 0.85, std::clamp (h, 0.0, 1.0));
    }

    inline double muFromBloom (double bloom) noexcept { return std::clamp (bloom, 0.005, 0.2); }

    /// 0-50 %: kappa ramps linearly to the saddle-node Delta (drone becomes fragile).
    /// 50-100 %: kappa = Delta + (kappa_kill - Delta) t^2, kappa_kill = 0.55 / mu (~ -60 dB in 4 cycles).
    inline double kappaFromQuench (double q, double rho, double mu) noexcept
    {
        q = std::clamp (q, 0.0, 1.0);
        const double delta = saddleNodeKappa (rho, 1.0);
        if (q <= 0.5)
            return delta * (q / 0.5);
        const double t = (q - 0.5) / 0.5;
        const double kill = 0.55 / mu;
        return delta + (kill - delta) * t * t;
    }

    /// g such that a steady sine at igniteDb (at f0) sits exactly on the ignition threshold (kappa = 0).
    inline double inputGainFromIgniteDb (double igniteDb, double rho, double mu) noexcept
    {
        const double uth = std::pow (10.0, std::clamp (igniteDb, -60.0, 0.0) / 20.0);
        return mu * steadyToneIgnitionThreshold (rho, 1.0, 0.0, 1.0) / uth; // Phi(rho) = U_th(mu=1, g=1)
    }

    inline LienardDesign designFor (const IgnitionControls& c) noexcept
    {
        LienardDesign d;
        d.r1 = rhoFromHysteresis (c.hysteresis);
        d.r2 = 1.0;
        d.mu = muFromBloom (c.bloom);
        d.kappa = kappaFromQuench (c.quench, d.r1, d.mu);
        d.inputGain = inputGainFromIgniteDb (c.igniteDb, d.r1, d.mu);
        d.compensateWarp = true;
        return d;
    }
} // namespace mapping

/// C1-smooth, monotone rational approximation of tanh on [-3, 3], exactly +-1 beyond (slope 0 at +-3).
/// p(z) = z (27 + z^2) / (27 + 9 z^2);  p'(z) = 9 (z^2 - 9)^2 / (27 + 9 z^2)^2 >= 0.
inline float tanhPade (float z) noexcept
{
    z = std::clamp (z, -3.0f, 3.0f);
    const float z2 = z * z;
    // Output clamp: near |z| = 3 the slope is ~0 and float rounding could overshoot 1 by an ulp.
    return std::clamp (z * (27.0f + z2) / (27.0f + 9.0f * z2), -1.0f, 1.0f);
}

/// Input soft clip used before the core: 2 tanh(u / 2) (|out| <= 2; -0.18 dB at -6 dBFS). NaN/Inf -> 0.
inline float inputSoftClip (float u) noexcept
{
    if (! (std::abs (u) <= 3.4e38f))
        return 0.0f;
    return 2.0f * tanhPade (0.5f * u);
}

class IgnitionVoiceBank
{
public:
    enum class Mode : std::uint8_t
    {
        Single = 0,
        Chord = 1
    };

    static constexpr int kLanes = 4;
    static constexpr int kVoices = int (kMaxVoices);
    static constexpr int kGroups = kVoices / kLanes;
    static constexpr int kSubBlock = 16;
    static constexpr int kSimdIterations = 8;
    static_assert (kVoices % kLanes == 0);
    static_assert (kFrameSamples % kSubBlock == 0 && kSubBlock % (kFrameSamples / kTracePoints) == 0);

    struct Stats
    {
        std::uint64_t laneSolves = 0;       ///< voice-samples solved (active groups x 4 lanes)
        std::uint64_t scalarFallbacks = 0;  ///< lanes sent to the scalar solver
        std::uint64_t farFieldLanes = 0;    ///< of which: far-field entry
        std::uint64_t bisectionLanes = 0;   ///< SIMD-path lanes that needed a bisection
        int maxSimdIterations = 0;          ///< max vector corrections in one group-sample
        std::uint64_t simdIterationSum = 0; ///< sum over group-samples (mean = sum / (laneSolves / 4))
    };

    // ---------------------------------------------------------------------------------------------
    // Setup (message thread or prepareToPlay; no allocation anywhere)
    // ---------------------------------------------------------------------------------------------
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        const auto alpha = [&] (double tauSeconds) {
            return 1.0 - std::exp (-double (kSubBlock) / (tauSeconds * fs));
        };
        aIgnite = alpha (0.030);
        aShape = alpha (0.050);
        aQuench = alpha (0.005);
        aFreq = alpha (0.020);
        aPan = alpha (0.020);
        aGain = alpha (0.020);
        reset();
        snapSmoothers();
    }

    void reset() noexcept
    {
        x.fill (0.0f);
        y.fill (0.0f);
        uPrev.fill (0.0f);
        subPos = 0;
        framePos = 0;
        frameMaxR2.fill (0.0f);
        prevAboveMask = 0;
        frameIgnite = frameRelease = 0;
        frameInPeak = frameOutPeak = 0.0f;
        stats = {};
    }

    void setMode (Mode m) noexcept
    {
        if (m == mode)
            return;
        mode = m;
        // A mode switch re-routes every lane: start from rest (the processor crossfades outputs, 20 ms).
        x.fill (0.0f);
        y.fill (0.0f);
        uPrev.fill (0.0f);
        updateRouting();
    }

    void setControls (const IgnitionControls& c) noexcept { target = c; }

    /// Chord: number of active voices (1..24). New voices start at rest; removed voices fade out (20 ms).
    void setNumVoices (int n) noexcept
    {
        numVoices = std::clamp (n, 1, kVoices);
        updateRouting();
    }

    /// Target pitch of voice v (glides 20 ms in log2). In Single mode use setSingleFrequency.
    void setVoiceFrequency (int v, double hz) noexcept
    {
        if (v >= 0 && v < kVoices)
            logFreqTarget[std::size_t (v)] = std::log2 (std::clamp (hz, 1.0, 0.45 * fs));
    }

    void setSingleFrequency (double hz) noexcept
    {
        setVoiceFrequency (0, hz);
        setVoiceFrequency (1, hz);
    }

    void setFocusVoice (int v) noexcept { focusVoice = std::clamp (v, 0, kVoices - 1); }
    void setTelemetryRing (TelemetryRing* r) noexcept { ring = r; }

    /// Jump every smoothed quantity to its target (prepare(), tests, preset load while stopped).
    void snapSmoothers() noexcept
    {
        cur = target;
        logFreqCur = logFreqTarget;
        panLCur = panLTarget;
        panRCur = panRTarget;
        gainCur = gainTarget();
        recomputeAll();
        updateGroupActivity();
    }

    // ---------------------------------------------------------------------------------------------
    // Audio thread
    // ---------------------------------------------------------------------------------------------
    /// Stereo in -> stereo out. inR may equal inL (mono host bus). Output buffers may alias inputs.
    void process (const float* inL, const float* inR, float* outL, float* outR, int numSamples) noexcept
    {
        int n = 0;
        while (n < numSamples)
        {
            if (subPos == 0)
                beginSubBlock();
            const int len = std::min (kSubBlock - subPos, numSamples - n);
            renderChunk (inL + n, inR + n, outL + n, outR + n, len);
            subPos += len;
            n += len;
            if (subPos == kSubBlock)
            {
                subPos = 0;
                endSubBlock();
            }
        }
    }

    // ---------------------------------------------------------------------------------------------
    // Diagnostics / tests
    // ---------------------------------------------------------------------------------------------
    float laneX (int v) const noexcept { return x[std::size_t (v)]; }
    float laneY (int v) const noexcept { return y[std::size_t (v)]; }
    void setLaneState (int v, float nx, float ny) noexcept
    {
        x[std::size_t (v)] = nx;
        y[std::size_t (v)] = ny;
        updateGroupActivity();
    }
    float laneRadius (int v) const noexcept { return std::sqrt (x[std::size_t (v)] * x[std::size_t (v)] + y[std::size_t (v)] * y[std::size_t (v)]); }
    float currentGain() const noexcept { return gainCur; }
    int latchedCount() const noexcept { return countLatched(); }
    float lanePanL (int v) const noexcept { return panLCur[std::size_t (v)]; }
    float lanePanR (int v) const noexcept { return panRCur[std::size_t (v)]; }
    const LienardDesign& currentDesign() const noexcept { return design; }
    const Stats& getStats() const noexcept { return stats; }
    void clearStats() noexcept { stats = {}; }
    int activeGroups() const noexcept
    {
        int c = 0;
        for (bool a : groupActive)
            c += a ? 1 : 0;
        return c;
    }

private:
    using F4 = sousa::dsp::F4;
    using M4 = sousa::dsp::M4;
    template <typename T>
    using Lanes = std::array<T, std::size_t (kVoices)>;

    // ---- control rate -----------------------------------------------------------------------------
    static double smooth (double& c, double t, double a) noexcept
    {
        const double prev = c;
        c += a * (t - c);
        if (std::abs (t - c) < 1e-9 * (1.0 + std::abs (t)))
            c = t;
        return c - prev;
    }

    /// 1 / sqrt(L + 1) with L = sum over chord voices of min(1, r^2): exactly the "latched count" when every
    /// voice is either latched (r ~ r2 = 1) or silent, and continuous in between. A hard class count would
    /// jump when Quench crosses the saddle node (every voice leaves "latched" at once while still ringing at
    /// r ~ 0.8) and pump the output by up to +9.5 dB (8 voices) during the release.
    float gainTarget() const noexcept
    {
        if (mode == Mode::Single)
            return float (1.0 / std::sqrt (2.0));
        double energy = 0.0;
        for (int v = 0; v < numVoices; ++v)
        {
            const auto i = std::size_t (v);
            energy += std::min (1.0, double (x[i]) * x[i] + double (y[i]) * y[i]);
        }
        return float (1.0 / std::sqrt (energy + 1.0));
    }

    int countLatched() const noexcept
    {
        const int lanes = (mode == Mode::Single) ? 2 : numVoices;
        int c = 0;
        for (int v = 0; v < lanes; ++v)
            c += (x[std::size_t (v)] * x[std::size_t (v)] + y[std::size_t (v)] * y[std::size_t (v)] >= latchedR2) ? 1 : 0;
        return c;
    }

    /// "Latched" = within 0.9 of the *current* attracting cycle. Quench moves it inward: averaged roots
    /// S = m +- sqrt(Delta - kappa), m = (1 + rho^2)/2, so r_out = sqrt(m + sqrt(Delta - kappa)) (= 1 at
    /// kappa = 0, sqrt(m) at the saddle). Past the saddle there is no cycle and nothing is latched.
    void updateLatchThreshold() noexcept
    {
        const double delta = saddleNodeKappa (design.r1, 1.0);
        const double m = 0.5 * (1.0 + design.r1 * design.r1);
        latchedR2 = design.kappa < delta ? float (0.81 * (m + std::sqrt (delta - design.kappa)))
                                         : std::numeric_limits<float>::infinity();
    }

    void updateRouting() noexcept
    {
        constexpr double kPanWidth = 0.7; // fixed (not a contract parameter)
        for (int v = 0; v < kVoices; ++v)
        {
            const auto i = std::size_t (v);
            float wl = 0.0f, wr = 0.0f, pl = 0.0f, pr = 0.0f;
            if (mode == Mode::Single)
            {
                if (v == 0)
                    wl = pl = 1.0f;
                else if (v == 1)
                    wr = pr = 1.0f;
            }
            else if (v < numVoices)
            {
                wl = wr = 0.5f;
                double p = 0.0;
                if (numVoices > 1)
                {
                    // Alternating fan: even voices fill the left half, odd voices the right half, so
                    // neighbouring pitches land on opposite sides.
                    const int half = (numVoices + 1) / 2;
                    const int j = (v % 2 == 0) ? v / 2 : half + v / 2;
                    p = kPanWidth * (2.0 * j / double (numVoices - 1) - 1.0);
                }
                const double ang = 0.25 * std::numbers::pi * (p + 1.0);
                pl = float (std::cos (ang));
                pr = float (std::sin (ang));
            }
            inWL[i] = wl;
            inWR[i] = wr;
            panLTarget[i] = pl;
            panRTarget[i] = pr;
            if (wl == 0.0f && wr == 0.0f)
                uPrev[i] = 0.0f;
        }
        updateGroupActivity();
    }

    void recomputeLane (int v) noexcept
    {
        const auto i = std::size_t (v);
        ImplicitCoeffs<double> cd;
        computeImplicitCoeffs (design, std::exp2 (logFreqCur[i]), fs, cd);
        const auto cf = cd.as<float>();
        c1[i] = cf.c1;
        c3[i] = cf.c3;
        c5[i] = cf.c5;
        c3x3[i] = 3.0f * cf.c3;
        c5x5[i] = 5.0f * cf.c5;
        kA[i] = cf.k;
        oneMinusKK[i] = 1.0f - cf.kk;
        twoK[i] = 2.0f * cf.k;
        AA[i] = cf.A;
        kgA[i] = cf.kg;
        invMarginA[i] = cf.invMargin;
        laneCoeffs[i] = cf;
    }

    void recomputeAll() noexcept
    {
        design = mapping::designFor (cur);
        updateLatchThreshold();
        for (int v = 0; v < kVoices; ++v)
            recomputeLane (v);
    }

    bool laneLive (std::size_t i) const noexcept
    {
        return inWL[i] != 0.0f || inWR[i] != 0.0f || panLCur[i] != 0.0f || panRCur[i] != 0.0f
               || panLTarget[i] != 0.0f || panRTarget[i] != 0.0f || x[i] != 0.0f || y[i] != 0.0f;
    }

    void updateGroupActivity() noexcept
    {
        for (int g = 0; g < kGroups; ++g)
        {
            bool a = false;
            for (int l = 0; l < kLanes; ++l)
                a = a || laneLive (std::size_t (g * kLanes + l));
            groupActive[std::size_t (g)] = a;
        }
    }

    void beginSubBlock() noexcept
    {
        // Shared controls.
        double moved = 0.0;
        moved += std::abs (smooth (cur.igniteDb, target.igniteDb, aIgnite));
        moved += std::abs (smooth (cur.hysteresis, target.hysteresis, aShape));
        moved += std::abs (smooth (cur.bloom, target.bloom, aShape));
        moved += std::abs (smooth (cur.quench, target.quench, aQuench));
        const bool sharedChanged = moved > 0.0;
        if (sharedChanged)
        {
            design = mapping::designFor (cur);
            updateLatchThreshold();
        }

        for (int v = 0; v < kVoices; ++v)
        {
            const auto i = std::size_t (v);
            const bool freqMoved = smooth (logFreqCur[i], logFreqTarget[i], aFreq) != 0.0;
            if (sharedChanged || freqMoved)
                recomputeLane (v);

            // Pan ramps: one-pole target per sub-block, linear per-sample ramp inside it.
            double pl = panLCur[i], pr = panRCur[i];
            smooth (pl, panLTarget[i], aPan);
            smooth (pr, panRTarget[i], aPan);
            // -80 dB: a fading lane is cut (and returned to rest) ~185 ms after removal.
            if (std::abs (pl) < 1e-4 && panLTarget[i] == 0.0f)
                pl = 0.0;
            if (std::abs (pr) < 1e-4 && panRTarget[i] == 0.0f)
                pr = 0.0;
            panLInc[i] = (float (pl) - panLCur[i]) / float (kSubBlock);
            panRInc[i] = (float (pr) - panRCur[i]) / float (kSubBlock);
            panLEnd[i] = float (pl);
            panREnd[i] = float (pr);

            // A lane that has faded out and receives no input is returned to rest.
            if (inWL[i] == 0.0f && inWR[i] == 0.0f && panLCur[i] == 0.0f && panRCur[i] == 0.0f && pl == 0.0
                && pr == 0.0)
                x[i] = y[i] = uPrev[i] = 0.0f;
        }

        double g = gainCur;
        smooth (g, double (gainTarget()), aGain);
        gainInc = (float (g) - gainCur) / float (kSubBlock);
        gainEnd = float (g);

        updateGroupActivity();
    }

    void endSubBlock() noexcept
    {
        // Snap ramps to their exact end values (no float drift accumulation).
        panLCur = panLEnd;
        panRCur = panREnd;
        gainCur = gainEnd;

        // Telemetry bookkeeping at 16-sample resolution.
        const float rho2 = float (design.r1 * design.r1);
        std::uint32_t above = 0;
        for (int v = 0; v < kVoices; ++v)
        {
            const auto i = std::size_t (v);
            if (x[i] * x[i] + y[i] * y[i] >= rho2)
                above |= (1u << v);
        }
        frameIgnite |= above & ~prevAboveMask;
        frameRelease |= prevAboveMask & ~above;
        prevAboveMask = above;

        framePos += kSubBlock;
        if (framePos >= int (kFrameSamples))
        {
            emitFrame (above);
            framePos = 0;
        }
    }

    void emitFrame (std::uint32_t above) noexcept
    {
        if (ring != nullptr)
        {
            IgnitionTelemetryFrame f;
            f.sequence = frameSequence;
            f.sampleRate = float (fs);
            f.rho = float (design.r1);
            f.quench = float (cur.quench);
            f.quenchSaddleNode = 0.5f; // by construction of kappaFromQuench
            f.inputPeak = frameInPeak;
            f.outputPeak = frameOutPeak;
            f.mode = std::uint8_t (mode);
            f.numVoices = std::uint8_t (mode == Mode::Single ? 2 : numVoices);
            f.focusVoice = std::uint8_t (focusVoice);
            const double delta = saddleNodeKappa (design.r1, 1.0);
            const float rho = float (design.r1);
            for (int v = 0; v < kVoices; ++v)
            {
                const auto i = std::size_t (v);
                const float r = std::sqrt (x[i] * x[i] + y[i] * y[i]);
                const float rMax = std::sqrt (frameMaxR2[i]);
                f.voiceRadius[i] = rMax;
                // Unassigned slots (no input routing) report 0 Hz; the GUI only reads slots < numVoices.
                const bool assigned = inWL[i] != 0.0f || inWR[i] != 0.0f;
                f.voiceFreqHz[i] = assigned ? float (std::exp2 (logFreqCur[i])) : 0.0f;
                VoiceState s;
                if (rMax < 1e-6f)
                    s = VoiceState::Silent;
                else if (design.kappa > delta && r > rho)
                    s = VoiceState::Quenching;
                else if (r * r >= latchedR2)
                    s = VoiceState::Latched;
                else if (r >= rho)
                    s = VoiceState::Igniting;
                else
                    s = VoiceState::Resonating;
                f.voiceState[i] = s;
                if (s == VoiceState::Latched)
                    f.latchedMask |= (1u << v);
            }
            f.aboveThresholdMask = above;
            f.ignitionEventMask = frameIgnite;
            f.releaseEventMask = frameRelease;
            f.traceX = traceX;
            f.traceY = traceY;
            ring->tryPush (f); // drops (never blocks) if the GUI is behind
        }
        ++frameSequence;
        frameMaxR2.fill (0.0f);
        frameIgnite = frameRelease = 0;
        frameInPeak = frameOutPeak = 0.0f;
    }

    // ---- audio rate -------------------------------------------------------------------------------
    struct GroupStats
    {
        std::uint64_t iterSum = 0, fallbacks = 0, farLanes = 0, bisLanes = 0;
        int iterMax = 0;
    };

    // Loop order: sample-outer, group-inner. One group's per-sample solve is a long dependent chain
    // (polynomial -> divide -> polynomial -> divide -> ...). Running the independent group chains back to
    // back lets the out-of-order core overlap them; group-outer/sample-inner was latency-bound at
    // ~23 ns per group-sample on M4 (T-002 report §3).
    void renderChunk (const float* inL, const float* inR, float* outL, float* outR, int len) noexcept
    {
        using namespace sousa::dsp;
        int active[kGroups];
        int numActive = 0;
        for (int g = 0; g < kGroups; ++g)
            if (groupActive[std::size_t (g)])
                active[numActive++] = g;

        constexpr int dec = int (kFrameSamples / kTracePoints);
        const int pos0 = framePos + subPos;
        const auto fv = std::size_t (focusVoice);
        GroupStats gs;

        for (int j = 0; j < len; ++j)
        {
            frameInPeak = std::max (frameInPeak, std::max (std::abs (inL[j]), std::abs (inR[j])));
            const F4 SL = F4::broadcast (inputSoftClip (inL[j]));
            const F4 SR = F4::broadcast (inputSoftClip (inR[j]));
            F4 accL = F4::zero(), accR = F4::zero();
            for (int q = 0; q < numActive; ++q)
                stepGroup (std::size_t (active[q] * kLanes), SL, SR, accL, accR, gs);

            const int pos = pos0 + j;
            if (pos % dec == 0)
            {
                traceX[std::size_t (pos / dec)] = x[fv];
                traceY[std::size_t (pos / dec)] = y[fv];
            }
            const float l = gainCur * hsum (accL);
            const float r = gainCur * hsum (accR);
            gainCur += gainInc;
            outL[j] = l;
            outR[j] = r;
            frameOutPeak = std::max (frameOutPeak, std::max (std::abs (l), std::abs (r)));
        }
        stats.laneSolves += std::uint64_t (len) * std::uint64_t (numActive) * std::uint64_t (kLanes);
        stats.simdIterationSum += gs.iterSum;
        stats.maxSimdIterations = std::max (stats.maxSimdIterations, gs.iterMax);
        stats.scalarFallbacks += gs.fallbacks;
        stats.farFieldLanes += gs.farLanes;
        stats.bisectionLanes += gs.bisLanes;
    }

    /// One sample of one 4-lane group. State and per-lane coefficients live in the SoA arrays (L1-resident).
    SOUSA_DSP_FORCE_INLINE void stepGroup (std::size_t o, F4 SL, F4 SR, F4& accL, F4& accR, GroupStats& gs) noexcept
    {
        using namespace sousa::dsp;
        const F4 C1 = F4::load (&c1[o]), C3 = F4::load (&c3[o]), C5 = F4::load (&c5[o]);
        const F4 C3x3 = F4::load (&c3x3[o]), C5x5 = F4::load (&c5x5[o]);
        const F4 K = F4::load (&kA[o]), A = F4::load (&AA[o]);
        const F4 zero = F4::zero(), one = F4::broadcast (1.0f), half = F4::broadcast (0.5f);
        const F4 tol = F4::broadcast (SolverLimits<float>::tol);

        auto fEval = [&] (F4 v) noexcept {
            const F4 v2 = v * v;
            return v * (C1 + v2 * (C5 * v2 - C3));
        };
        auto dfEval = [&] (F4 v) noexcept {
            const F4 v2 = v * v;
            return C1 + v2 * (C5x5 * v2 - C3x3);
        };
        auto resConv = [&] (F4 xv, F4 fx, F4 r, F4 b) noexcept {
            return abs (r) <= tol * (A * abs (xv) + K * abs (fx) + abs (b));
        };

        const F4 X0 = F4::load (&x[o]);
        const F4 Y0 = F4::load (&y[o]);
        const F4 UP = F4::load (&uPrev[o]);
        const F4 U = F4::load (&inWL[o]) * SL + F4::load (&inWR[o]) * SR;
        const F4 fx0 = fEval (X0);
        const F4 dfx0 = dfEval (X0);
        const F4 B = F4::load (&oneMinusKK[o]) * X0 + F4::load (&twoK[o]) * Y0 - K * fx0
                     + F4::load (&kgA[o]) * (U + UP);

        // Predictor + brackets 1 (a priori) and 2 (sign of b), exactly as solveImplicit.
        F4 xn = (B - K * (fx0 - dfx0 * X0)) / (A + K * dfx0);
        F4 fxn = fEval (xn);
        F4 r = A * xn + K * fxn - B;
        const F4 w = F4::broadcast (2.0f) * abs (r) * F4::load (&invMarginA[o]);
        F4 lo = xn - w, hi = xn + w;
        lo = select (B > zero, max (lo, zero), lo);
        hi = select (B < zero, min (hi, zero), hi);

        // Bracket 3 (far field, rare): per-lane closed-form root bound, restart from +-B, then the vector
        // Newton below takes over (monotone descent; <= 6 corrections in T4).
        const M4 far = w > F4::broadcast (SolverLimits<float>::kFarFieldWidth) * (one + abs (xn));
        if (any (far))
        {
            F4 bound = F4::broadcast (3.0e38f);
            for (int l = 0; l < kLanes; ++l)
                if (far.lane (l))
                {
                    bound.set (l, laneCoeffs[o + std::size_t (l)].rootMagnitudeBound (std::abs (B[l])));
                    ++gs.farLanes;
                }
            const M4 bpos = B >= zero;
            hi = select (far & bpos, min (hi, bound), hi);
            lo = select (far & ~bpos, max (lo, -bound), lo);
            xn = select (far, select (bpos, hi, lo), xn);
        }
        if (any (far | (xn < lo) | (xn > hi)))
        {
            xn = clamp (xn, lo, hi);
            fxn = fEval (xn);
            r = A * xn + K * fxn - B;
        }

        M4 conv = resConv (xn, fxn, r, B);
        int it = 0;
        // Early exit per group. (Measured: forcing the first correction unconditionally to avoid the
        // data-dependent branch is ~20 % slower on M4; the extra divide on the critical path costs more
        // than the mispredicts.)
        if (! all (conv))
        {
            const M4 none = zero < zero;
            M4 loTried = none, hiTried = none, bisAny = none;
            F4 prevStep = F4::broadcast (3.0e38f);
            for (; it < kSimdIterations && ! all (conv); ++it)
            {
                M4 act = ~conv;
                const M4 rpos = r > zero;
                const M4 updHi = act & rpos & (xn <= hi);
                const M4 updLo = act & ~rpos & (xn >= lo);
                hi = select (updHi, xn, hi);
                lo = select (updLo, xn, lo);
                hiTried = hiTried | updHi;
                loTried = loTried | updLo;

                const M4 collapsed = act & ((hi - lo) <= tol * max (abs (lo), abs (hi)));
                conv = conv | collapsed;
                act = act & ~collapsed;

                const F4 step = r / (A + K * dfEval (xn));
                F4 xN = xn - step;
                const M4 below = xN < lo, above = xN > hi;
                const M4 edgeLo = below & ~loTried;
                const M4 edgeHi = above & ~hiTried;
                M4 bis = (below & loTried) | (above & hiTried);
                if (it > SolverLimits<float>::kFarFieldAfter)
                    bis = bis | (~(below | above) & (abs (step) > half * abs (prevStep)));
                xN = select (edgeLo, lo, xN);
                xN = select (edgeHi, hi, xN);
                loTried = loTried | (act & edgeLo);
                hiTried = hiTried | (act & edgeHi);
                xN = select (bis, half * (lo + hi), xN);
                xN = select (act, xN, xn);
                bisAny = bisAny | (act & bis);

                const F4 taken = xN - xn;
                const M4 tiny = abs (taken) <= tol * abs (xN);
                prevStep = select (act, taken, prevStep);
                xn = xN;
                fxn = fEval (xn);
                r = A * xn + K * fxn - B;
                conv = conv | (act & (tiny | resConv (xn, fxn, r, B)));
            }
            if (any (bisAny))
                for (int l = 0; l < kLanes; ++l)
                    gs.bisLanes += bisAny.lane (l) ? 1u : 0u;

            // Anything still unconverged: scalar solveImplicit (full far-field + late rules), per lane.
            if (! all (conv))
                for (int l = 0; l < kLanes; ++l)
                    if (! conv.lane (l))
                    {
                        SolveStats<float> st;
                        xn.set (l, solveImplicit (laneCoeffs[o + std::size_t (l)], B[l], xn[l], st));
                        ++gs.fallbacks;
                    }
        }
        gs.iterSum += std::uint64_t (it);
        gs.iterMax = std::max (gs.iterMax, it);

        F4 X1 = xn;
        F4 Y1 = Y0 - K * (X0 + X1);

        // Sanitise (non-finite -> rest) and snap -inf dB tails to exact zero (no denormals).
        const M4 bad = nonFinite (X1) | nonFinite (Y1);
        const F4 tinyS = F4::broadcast (kTinyState);
        const M4 zap = bad | ((abs (X1) < tinyS) & (abs (Y1) < tinyS));
        X1 = select (zap, zero, X1);
        Y1 = select (zap, zero, Y1);
        X1.store (&x[o]);
        Y1.store (&y[o]);
        select (bad, zero, U).store (&uPrev[o]);

        max (F4::load (&frameMaxR2[o]), X1 * X1 + Y1 * Y1).store (&frameMaxR2[o]);
        const F4 PL = F4::load (&panLCur[o]), PR = F4::load (&panRCur[o]);
        accL = accL + PL * X1;
        accR = accR + PR * X1;
        (PL + F4::load (&panLInc[o])).store (&panLCur[o]);
        (PR + F4::load (&panRInc[o])).store (&panRCur[o]);
    }

    static constexpr float kTinyState = 1.0e-15f;
    float latchedR2 = 0.81f; ///< see updateLatchThreshold()

    double fs = 48000.0;
    Mode mode = Mode::Chord;
    int numVoices = 6;
    int focusVoice = 0;
    TelemetryRing* ring = nullptr;

    IgnitionControls target {}, cur {};
    LienardDesign design {};
    double aIgnite = 1.0, aShape = 1.0, aQuench = 1.0, aFreq = 1.0, aPan = 1.0, aGain = 1.0;

    // SoA state & coefficients, 16-byte aligned for F4 loads.
    alignas (16) Lanes<float> x {}, y {}, uPrev {};
    alignas (16) Lanes<float> c1 {}, c3 {}, c5 {}, c3x3 {}, c5x5 {}, kA {}, oneMinusKK {}, twoK {}, AA {}, kgA {},
        invMarginA {};
    alignas (16) Lanes<float> inWL {}, inWR {};
    alignas (16) Lanes<float> panLCur {}, panRCur {}, panLInc {}, panRInc {}, panLEnd {}, panREnd {};
    alignas (16) Lanes<float> panLTarget {}, panRTarget {};
    alignas (16) Lanes<float> frameMaxR2 {};
    Lanes<ImplicitCoeffs<float>> laneCoeffs {};
    Lanes<double> logFreqCur {}, logFreqTarget {};
    std::array<bool, std::size_t (kGroups)> groupActive {};

    float gainCur = 1.0f, gainInc = 0.0f, gainEnd = 1.0f;
    int subPos = 0;
    int framePos = 0;
    std::uint32_t frameSequence = 0;
    std::uint32_t prevAboveMask = 0, frameIgnite = 0, frameRelease = 0;
    float frameInPeak = 0.0f, frameOutPeak = 0.0f;
    std::array<float, kTracePoints> traceX {}, traceY {};
    Stats stats {};

public:
    IgnitionVoiceBank() noexcept
    {
        for (int v = 0; v < kVoices; ++v)
            logFreqTarget[std::size_t (v)] = logFreqCur[std::size_t (v)] = std::log2 (110.0 * std::pow (2.0, v / 4.0));
        updateRouting();
    }
};

} // namespace sousa::ignition

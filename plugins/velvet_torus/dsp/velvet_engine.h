// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VELVET TORUS stereo engine (T-019). Framework-free; owned by VelvetTorusProcessor. Latency 0.
//
//   in L/R ─┬──────────────────────────────────────────────────────────────────────────────── dry ─────────────┐
//           └─ sanitise ─ Bass Lock: Linkwitz-Riley 4 split ── LP4 (untouched, undelayed) ─────── low ──┐       │
//                           (Off = minimum: the split disengages, everything is shuffled)               │       │
//                           │ HP4                                                                   │       │
//         line j <- hp L (j even) / hp R (j odd) + Cloud feedback, through the balanced Tone one-pole   │       │
//         line j is read at TWO fixed integer taps, symmetric about one common centre D:               │       │
//             near_j = x_j(t - D + delta_j),  far_j = x_j(t - D - delta_j)                              │       │
//         v = (near + far) / sqrt 2 ─► Thorp butterfly B(t) ─► y_L = c_L . B v,  y_R = c_R . B v         │       │
//         Cloud: u = far ─► B(t) (same angles) ─► g kappa B u ─► back into the lines                    │       │
//        wet = low + Width( sqrt(1 - g^2) (y_L, y_R) ) ◄────────────────────────────────────────────────┘       │
//        ─► equal-power Mix ◄────────────────────────────────────────────────────────────────────────────────────┘
//        ─► Output gain ─► bypass crossfade (20 ms) ─► out
//
// Zero pitch warble, exactly (Cloud 0):
//  * every tap is a constant integer delay -- no read-pointer motion, no interpolation, no Doppler term at all;
//  * the motion is in real weights w(t) = B(t)^T c on symmetric tap pairs, so the shuffled path's response at any
//    frequency is H(w, t) = e^{-i w D} sum_j w_j(t) sqrt 2 cos(w delta_j) = e^{-i w D} A(w, t) with A REAL. A steady
//    sine of any frequency comes out as A(t) sin(w (t - D)): pure amplitude modulation (A may pass through zero, which
//    flips the sign at zero amplitude), with phase constant to rounding -- a strobe tuner reads exactly the input
//    frequency. (Mixing with the undelayed dry, or Cloud recirculation, or a Size crossfade, adds bounded PM; the
//    T-019 report measures each.)
//
// Constant-power shuffling: each line carries one input channel at unit gain, near / far are uncorrelated for
// broadband input and ||w(t)|| = ||c|| = 1, so the broadband wet power equals the input power whatever the angles do.
//
// Passivity under arbitrary automation (the Cloud loop runs on the far taps only): every block is an l2 contraction
// for ANY time variation of its parameters --
//   * lines: lossless shift registers of length far_j = D + delta_j (the near tap is an output read, not in the loop);
//   * B(t): each 2x2 block is kappa x rotation, or a chord between two such (linear ramp) = r x rotation, r <= 1;
//   * Tone: the one-pole lowpass in balanced form, [y; s'] = M [z; s] with M = [[1 - a, sqrt(a(1 - a))],
//     [sqrt(a(1 - a)), a]] an orthogonal projection (||M|| = 1), so y^2 + s'^2 <= z^2 + s^2 for every a(t);
//   * a Size change never moves a read pointer: it crossfades between two fixed tap sets (no Doppler). The far-tap
//     crossfade can read a sample twice (l2 gain <= sqrt(L / (L - S)) for a step of S samples over a fade of L), so the
//     feedback is pre-scaled by kappa = sqrt(1 - S / L) for exactly that window (S <= L / 8: kappa >= 0.935, ramped);
//   * g <= 0.975.
// Small-gain theorem: loop gain <= g < 1, so the loop is l2 stable for any parameter trajectory. With Size idle the
// storage S = sum of line contents^2 + sum of Tone states^2 satisfies S' - S <= (g^2 - 1) ||u||^2 <= 0 sample by sample
// (W6 checks it numerically under random automation).
//
// Threads: prepare() message thread (allocates); setParameter() / process() audio thread (no allocation, no locks);
// telemetry().tryPop() GUI thread. MeteringSnapshot (optional) is max-merged per process() call.

#pragma once

#include "velvet_butterfly.h"
#include "velvet_params.h"
#include "velvet_telemetry.h"
#include "velvet_torus_map.h"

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

namespace sousa::velvet
{

/// Output projections: c_L on the even (left-fed) lines, c_R on the odd (right-fed) lines, +-1/4 with 8 of each sign
/// per side (zero sum: no coherent build-up at the lowest frequencies), orthonormal.
inline constexpr std::uint32_t kSignMaskL = 0xB4D2u, kSignMaskR = 0x6C39u;

inline constexpr std::array<float, kLines> makeOutputVector (bool right) noexcept
{
    std::array<float, kLines> c {};
    for (int k = 0; k < kLines / 2; ++k)
    {
        const std::uint32_t mask = right ? kSignMaskR : kSignMaskL;
        c[std::size_t (2 * k + (right ? 1 : 0))] = ((mask >> k) & 1u) ? 0.25f : -0.25f;
    }
    return c;
}

inline constexpr auto kOutL = makeOutputVector (false);
inline constexpr auto kOutR = makeOutputVector (true);

/// Tap geometry of one Size setting: centre D and the 32 offsets delta_j (samples). near = D - delta, far = D + delta.
struct TapGeometry
{
    int centre = 0;
    std::array<int, kLines> offset {};
};

class VelvetEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<VelvetTelemetryFrame, 32>;

    static constexpr int kControl = 32;           ///< control-rate period (host samples)
    static constexpr double kCentreMs = 4.0;      ///< D at Size 0
    static constexpr double kSizeSpan = 12.5;     ///< D x 12.5 at Size 100 (50 ms)
    static constexpr double kOffsetLo = 0.05;     ///< delta_j spans (0.05 .. 0.95) D
    static constexpr double kOffsetHi = 0.95;
    static constexpr double kMaxDelayMs = 2.0 * kCentreMs * kSizeSpan + 6.0;
    static constexpr double kFadeMs = 50.0;       ///< Size crossfade between fixed taps
    static constexpr int kStepDivisor = 8;        ///< a fade moves a far tap by at most L / 8 samples
    static constexpr double kGMax = 0.975;        ///< feedback at Cloud 100 %
    static constexpr double kBandwidthPerTick = 0.3205; ///< cubic B-spline -3 dB point (sinc^4), in map ticks
    static constexpr float kAngleUnit = 0.7853981633974483f; ///< pi / 4
    static constexpr int kFftSize = 2048;

    VelvetEngine() : ring (std::make_unique<TelemetryRing>())
    {
        for (int i = 0; i < params::count; ++i)
            target[std::size_t (i)] = params::spec (i).defaultValue;
    }

    /// Allocates. Message thread, audio stopped.
    void prepare (double sampleRate)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;

        std::size_t len = 1;
        while (len < std::size_t (std::ceil (kMaxDelayMs * 1.0e-3 * fs)) + 2)
            len <<= 1;
        lineLen = len;
        lineMask = std::uint32_t (len - 1);
        buf.assign (len * std::size_t (kLines), 0.0f);

        fadeLen = std::max (16, int (std::lround (kFadeMs * 1.0e-3 * fs)));
        armLen = std::max (1, fadeLen / 4);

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
            ctlCoeff[std::size_t (i)] = ms > 0.0 ? 1.0 - std::exp (-double (kControl) / (ms * 1.0e-3 * fs)) : 1.0;
        }
        mixCoeff = perSampleCoeff (params::spec (params::mix).smoothingMs * 1.0e-3, fs);
        lockCoeff = perSampleCoeff (params::spec (params::bassLockHz).smoothingMs * 1.0e-3, fs);
        gainCoeff = perSampleCoeff (params::spec (params::outputDb).smoothingMs * 1.0e-3, fs);
        bypassStep = float (1.0 / std::max (1.0, params::kBypassFadeMs * 1.0e-3 * fs));

        prepared = true;
        reset();
    }

    /// Clears all audio state, restarts the torus at its deterministic start points, jumps every smoother to target.
    void reset() noexcept
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        tone.fill (0.0f);
        for (auto& c : xover)
            c = {};
        pos = 0;

        for (int i = 0; i < params::count; ++i)
            smooth[std::size_t (i)] = double (target[std::size_t (i)]);
        mixTargets (target[params::mix]);
        dryG = dryT;
        wetG = wetT;
        gain = gainT = dbToGain (target[params::outputDb]);
        bypassMix = bypassTarget() ? 1.0f : 0.0f;
        lockTarget = lockAmt = bassLockEngaged() ? 1.0f : 0.0f;

        geometryFor (double (target[params::size]) * 0.01, fs, cur);
        next = cur;
        fadeState = FadeState::idle;
        fadeF = 0.0f;
        fadeCount = 0;
        kappaFade = kappaTarget = 1.0f;
        kappaStep = 0.0f;

        for (int m = 0; m < kTrajectories; ++m)
            pts[std::size_t (m)] = startPoint (m);
        mapSteps = 0;
        trail.fill (pts[0]);
        trailPos = 0;
        for (std::size_t n = 0; n < kTrail; ++n) // pre-roll: the orbit trail is full from the first frame
            stepMap();
        for (int n = 0; n < 4; ++n)
        {
            if (n > 0)
                stepMap();
            sampleObservables (ctrl[std::size_t (n)]);
        }
        tau = 0.0;

        controlPos = 0;
        applyControl (true);

        frame = {};
        frame.butterflyGain = std::pow (kRotationKappa, float (kStages)); // the static sweep's gain until measured
        framePos = 0;
        frameCount = 0;
        specPos = 0;
        std::fill (specBuf.begin(), specBuf.end(), 0.0f);
        sumIn = sumOut = sumWet = sumLL = sumRR = sumLR = 0.0;
        maxGain = 0.0f;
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
        else if (index == params::bassLockHz)
            lockTarget = bassLockEngaged() ? 1.0f : 0.0f;
    }

    float getParameter (int index) const noexcept { return target[std::size_t (index)]; }
    void setHostBypassed (bool b) noexcept { hostBypassed = b; }
    void setMeteringSnapshot (MeteringSnapshot* snapshot) noexcept { meters = snapshot; }
    TelemetryRing& telemetry() noexcept { return *ring; }

    int latencySamples() const noexcept { return 0; }
    /// Latest tap plus the Cloud decay to -90 dB (1.5 x predicted RT60).
    int tailSamples() const noexcept { return maxFar() + int (std::ceil (1.5 * predictedRt60() * fs)); }
    double sampleRate() const noexcept { return fs; }

    //==============================================================================
    // Introspection for the harness and telemetry.
    const Butterfly& butterfly() const noexcept { return bf; }
    const TapGeometry& geometry() const noexcept { return cur; }
    bool sizeFading() const noexcept { return fadeState != FadeState::idle; }
    double feedbackGain() const noexcept { return g; }
    float feedbackKappa() const noexcept { return kappaFade; }
    const std::array<TorusPoint, kTrajectories>& torusPoints() const noexcept { return pts; }
    std::uint32_t torusSteps() const noexcept { return mapSteps; }
    /// Angle psi_k currently in use (from the coefficients).
    float angle (int k) const noexcept { return std::atan2 (bf.s[std::size_t (k)], bf.c[std::size_t (k)]); }

    /// The loop's storage function: every line register's live contents (the last far_j writes)^2 + Tone states^2 (W6).
    double storageEnergy() const noexcept
    {
        double e = 0.0;
        for (int j = 0; j < kLines; ++j)
        {
            const float* line = buf.data() + std::size_t (j) * lineLen;
            const int far = cur.centre + cur.offset[std::size_t (j)];
            for (int m = 1; m <= far; ++m)
            {
                const double x = line[(pos - std::uint32_t (m)) & lineMask];
                e += x * x;
            }
            e += double (tone[std::size_t (j)]) * tone[std::size_t (j)];
        }
        return e;
    }

    /// Tap geometry at Size s in [0, 1]: D = 4 ms x 12.5^s; delta_j = (0.05 + 0.9 x_j) D with x_j spread by the
    /// bit-reversed line index (hypercube neighbours far apart) plus a golden jitter; offsets strictly increasing in
    /// that order (so all far taps are distinct) and below D.
    static void geometryFor (double sizeUnit, double rate, TapGeometry& gOut) noexcept
    {
        const double dMs = kCentreMs * std::pow (kSizeSpan, std::clamp (sizeUnit, 0.0, 1.0));
        const int D = std::max (kLines + 2, int (std::lround (dMs * 1.0e-3 * rate)));
        gOut.centre = D;
        std::array<int, kLines> byRank {};
        for (int j = 0; j < kLines; ++j)
        {
            const int rev = bitReverse (j);
            const double jit = (double (j) * 0.6180339887498949 - std::floor (double (j) * 0.6180339887498949)) * 0.6 - 0.3;
            const double x = (double (rev) + 0.5 + jit) / double (kLines);
            byRank[std::size_t (rev)] = int (std::lround ((kOffsetLo + (kOffsetHi - kOffsetLo) * x) * D));
        }
        for (int r = 0; r < kLines; ++r) // strictly increasing, 1 .. D - 1
        {
            int o = std::max (byRank[std::size_t (r)], r == 0 ? 1 : byRank[std::size_t (r - 1)] + 1);
            byRank[std::size_t (r)] = std::min (o, D - kLines + r);
        }
        for (int j = 0; j < kLines; ++j)
            gOut.offset[std::size_t (j)] = byRank[std::size_t (bitReverse (j))];
    }

    static int bitReverse (int j) noexcept
    {
        int r = 0;
        for (int b = 0; b < kStages; ++b)
            r |= ((j >> b) & 1) << (kStages - 1 - b);
        return r;
    }

    double predictedRt60() const noexcept
    {
        if (g <= 1.0e-6)
            return 0.0;
        double mean = 0.0;
        for (int o : cur.offset)
            mean += double (cur.centre + o);
        mean /= double (kLines) * fs;
        return 3.0 * mean / -std::log10 (g);
    }

    //==============================================================================
    /// In-place processing. `right == nullptr`: mono (both line families fed from the left input, wet = (y_L + y_R) / sqrt 2).
    void process (float* left, float* right, int n) noexcept
    {
        if (! prepared)
            return; // never prepared: pass the input through untouched
        const bool mono = right == nullptr;
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;
        alignas (32) float v[kLines];
        alignas (32) float u[kLines];

        for (int i = 0; i < n; ++i)
        {
            if (controlPos == 0)
                applyControl (false);
            controlPos = (controlPos + 1) % kControl;

            const float inL = left[i];
            const float inR = mono ? inL : right[i];
            const float xL = std::isfinite (inL) ? inL : 0.0f;
            const float xR = mono ? xL : (std::isfinite (inR) ? inR : 0.0f);

            dryG = approach (dryG, dryT, mixCoeff);
            wetG = approach (wetG, wetT, mixCoeff);
            gain = approach (gain, gainT, gainCoeff);

            // --- Bass Lock (LR4): hp goes through the shuffler, low passes untouched -------------------------------
            // "Off" (minimum) disengages the crossover smoothly (lockAmt -> 0): the whole input is shuffled, and the
            // wet is pure AM down to DC (a 20 Hz LR4 would still leak -59 dB of undelayed low band at 110 Hz).
            lockAmt = approach (lockAmt, lockTarget, lockCoeff);
            float hpL, lowL, hpR, lowR;
            split (xover[0], xL, hpL, lowL);
            if (mono)
            {
                hpR = hpL;
                lowR = lowL;
            }
            else
                split (xover[1], xR, hpR, lowR);
            if (lockAmt < 1.0f)
            {
                hpL = xL + lockAmt * (hpL - xL);
                hpR = xR + lockAmt * (hpR - xR);
                lowL *= lockAmt;
                lowR *= lockAmt;
            }

            // --- symmetric fixed taps (crossfaded between two fixed sets only while Size changes) ------------------
            readTaps (v, u);

            float n0 = 0.0f;
            for (int j = 0; j < kLines; ++j)
                n0 += v[j] * v[j];

            // --- continuous Thorp sweep (the Cloud loop reuses the same angles on the far taps) ---------------------
            const bool cloudOn = g > 0.0;
            bf.apply (v);
            if (cloudOn)
                bf.apply (u);
            bf.advance();

            float n1 = 0.0f, yL = 0.0f, yR = 0.0f;
            for (int j = 0; j < kLines; ++j)
            {
                n1 += v[j] * v[j];
                yL += kOutL[std::size_t (j)] * v[j];
                yR += kOutR[std::size_t (j)] * v[j];
            }
            if (n0 > 1.0e-12f)
                maxGain = std::max (maxGain, n1 / n0);

            // --- write: input + Cloud feedback through the balanced Tone one-pole ---------------------------------
            const float gE = cloudOn ? float (g) * kappaFade : 0.0f;
            const std::uint32_t w = pos & lineMask;
            for (int j = 0; j < kLines; ++j)
            {
                const float z = ((j & 1) ? hpR : hpL) + (cloudOn ? gE * u[j] : 0.0f);
                float& s = tone[std::size_t (j)];
                float y = toneSq * s + toneB * z;
                s = toneA * s + toneSq * z;
                if (std::abs (s) < 1.0e-20f)
                    s = 0.0f;
                if (std::abs (y) < 1.0e-20f)
                    y = 0.0f;
                buf[std::size_t (j) * lineLen + w] = y;
            }
            ++pos;
            advanceFade();

            // --- wet: comp, width, + low band ----------------------------------------------------------------------
            float wL, wR;
            if (mono)
            {
                wL = wR = lowL + comp * 0.70710678f * (yL + yR);
            }
            else
            {
                const float m = 0.5f * comp * (yL + yR), sd = 0.5f * comp * widthS * (yL - yR);
                wL = lowL + m + sd;
                wR = lowR + m - sd;
                sumLL += double (yL) * yL;
                sumRR += double (yR) * yR;
                sumLR += double (yL) * yR;
            }

            // --- mix, output, bypass (latency 0: the dry is the input itself) ---------------------------------------
            float ol = gain * (dryG * xL + wetG * wL);
            float orr = gain * (dryG * xR + wetG * wR);
            if (dryG == 1.0f && wetG == 0.0f && gain == 1.0f)
            {
                ol = inL; // Mix 0 %, 0 dB: bit-exact input
                orr = inR;
            }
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
                ol += bypassMix * (xL - ol);
                orr += bypassMix * (xR - orr);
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
            sumIn += 0.5 * (double (xL) * xL + double (xR) * xR);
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
            meters->activeVoiceOrModeCount.store (std::uint32_t (kLines), std::memory_order_relaxed);
        }
    }

    /// Uniform cubic B-spline basis at t in [0, 1] (C^2, non-negative, partition of unity).
    static void bspline (double t, double& b0, double& b1, double& b2, double& b3) noexcept
    {
        const double t2 = t * t, t3 = t2 * t, u = 1.0 - t;
        b0 = u * u * u / 6.0;
        b1 = (3.0 * t3 - 6.0 * t2 + 4.0) / 6.0;
        b2 = (-3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0) / 6.0;
        b3 = t3 / 6.0;
    }

private:
    enum class FadeState : std::uint8_t
    {
        idle,
        arming,
        fading,
        releasing
    };

    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        float run (float x) noexcept
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            if (std::abs (z1) < 1.0e-25f)
                z1 = 0.0f;
            if (std::abs (z2) < 1.0e-25f)
                z2 = 0.0f;
            return y;
        }
    };

    /// Linkwitz-Riley 4 crossover: hp = HP2(HP2(x)), low = LP2(LP2(x)) (Butterworth sections).
    struct Crossover
    {
        Biquad h1, h2, l1, l2;
    };

    static void split (Crossover& c, float x, float& hp, float& low) noexcept
    {
        hp = c.h2.run (c.h1.run (x));
        low = c.l2.run (c.l1.run (x));
    }

    bool bypassTarget() const noexcept { return hostBypassed || target[params::bypass] >= 0.5f; }
    bool bassLockEngaged() const noexcept { return target[params::bassLockHz] > params::spec (params::bassLockHz).minValue; }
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

    int maxFar() const noexcept
    {
        int m = 0;
        for (int o : cur.offset)
            m = std::max (m, cur.centre + o);
        return m;
    }

    /// v_j = (near_j + far_j) / sqrt 2, u_j = far_j (crossfaded between the current and next tap sets while fading).
    void readTaps (float* v, float* u) const noexcept
    {
        constexpr float r2 = 0.70710678118654752f;
        if (fadeState == FadeState::fading)
        {
            const float f = fadeF, f0 = 1.0f - f;
            for (int j = 0; j < kLines; ++j)
            {
                const float* line = buf.data() + std::size_t (j) * lineLen;
                const int o0 = cur.offset[std::size_t (j)], o1 = next.offset[std::size_t (j)];
                const float n = f0 * line[(pos - std::uint32_t (cur.centre - o0)) & lineMask] + f * line[(pos - std::uint32_t (next.centre - o1)) & lineMask];
                const float fa = f0 * line[(pos - std::uint32_t (cur.centre + o0)) & lineMask] + f * line[(pos - std::uint32_t (next.centre + o1)) & lineMask];
                v[j] = r2 * (n + fa);
                u[j] = fa;
            }
        }
        else
        {
            for (int j = 0; j < kLines; ++j)
            {
                const float* line = buf.data() + std::size_t (j) * lineLen;
                const int o = cur.offset[std::size_t (j)];
                const float n = line[(pos - std::uint32_t (cur.centre - o)) & lineMask];
                const float fa = line[(pos - std::uint32_t (cur.centre + o)) & lineMask];
                v[j] = r2 * (n + fa);
                u[j] = fa;
            }
        }
    }

    void stepMap() noexcept
    {
        for (auto& p : pts)
            map.step (p);
        ++mapSteps;
        trail[trailPos] = pts[0];
        trailPos = (trailPos + 1) % kTrail;
    }

    void sampleObservables (std::array<float, kRotations>& out) const noexcept
    {
        for (int s = 0; s < kStages; ++s)
            for (int p = 0; p < kPairsPerStage; ++p)
                out[std::size_t (s * kPairsPerStage + p)] = observe (pts[std::size_t (p)], s);
    }

    /// Per-sample Size-fade state machine (kappa ramps, tap crossfade).
    void advanceFade() noexcept
    {
        switch (fadeState)
        {
            case FadeState::idle:
                break;
            case FadeState::arming:
                kappaFade += kappaStep;
                if (++fadeCount >= armLen)
                {
                    kappaFade = kappaTarget;
                    fadeState = FadeState::fading;
                    fadeF = 0.0f;
                    fadeCount = 0;
                }
                break;
            case FadeState::fading:
                if (++fadeCount >= fadeLen)
                {
                    cur = next;
                    fadeF = 0.0f;
                    fadeCount = 0;
                    fadeState = FadeState::releasing;
                    kappaStep = (1.0f - kappaFade) / float (armLen);
                }
                else
                    fadeF = float (fadeCount) / float (fadeLen);
                break;
            case FadeState::releasing:
                kappaFade += kappaStep;
                if (++fadeCount >= armLen)
                {
                    kappaFade = 1.0f;
                    fadeState = FadeState::idle;
                    fadeCount = 0;
                }
                break;
        }
    }

    /// Starts a Size step if the geometry target moved (idle or releasing only: a fade in flight always completes).
    /// Centre and offsets each move by at most L / 16 per fade, so every far (and near) tap moves by <= L / 8 and each
    /// intermediate tap set is still symmetric about its own centre.
    void scheduleSize() noexcept
    {
        if (fadeState == FadeState::arming || fadeState == FadeState::fading)
            return;
        TapGeometry t;
        geometryFor (double (target[params::size]) * 0.01, fs, t);
        const int half = std::max (1, fadeLen / (2 * kStepDivisor));
        next.centre = cur.centre + std::clamp (t.centre - cur.centre, -half, half);
        bool moved = next.centre != cur.centre;
        int worst = std::abs (next.centre - cur.centre);
        int worstFar = 0;
        for (int j = 0; j < kLines; ++j)
        {
            const int o = cur.offset[std::size_t (j)];
            int o1 = o + std::clamp (t.offset[std::size_t (j)] - o, -half, half);
            o1 = std::clamp (o1, 1, next.centre - 1);
            next.offset[std::size_t (j)] = o1;
            moved = moved || o1 != o;
            worstFar = std::max (worstFar, std::abs ((next.centre + o1) - (cur.centre + o)));
        }
        if (! moved)
            return;
        (void) worst;
        // l2 gain of the far-tap crossfade <= sqrt(L / (L - S)) (report s.4): pre-scale the feedback by its inverse.
        kappaTarget = float (std::sqrt (std::max (0.0, 1.0 - double (worstFar) / double (fadeLen))));
        kappaStep = (kappaTarget - kappaFade) / float (armLen);
        fadeState = FadeState::arming;
        fadeCount = 0;
    }

    static void butterworth (Biquad& q, double K, bool highpass) noexcept
    {
        const double norm = 1.0 / (1.0 + std::numbers::sqrt2 * K + K * K);
        if (highpass)
        {
            q.b0 = float (norm);
            q.b1 = float (-2.0 * norm);
            q.b2 = float (norm);
        }
        else
        {
            q.b0 = float (K * K * norm);
            q.b1 = float (2.0 * K * K * norm);
            q.b2 = float (K * K * norm);
        }
        q.a1 = float (2.0 * (K * K - 1.0) * norm);
        q.a2 = float ((1.0 - std::numbers::sqrt2 * K + K * K) * norm);
    }

    /// Control rate: smoothing, Size scheduling, T^3 spline -> butterfly ramp, Tone / Bass Lock / Cloud constants.
    void applyControl (bool force) noexcept
    {
        for (int i = 0; i < params::count; ++i)
        {
            auto& s = smooth[std::size_t (i)];
            const double t = target[std::size_t (i)];
            if (force)
                s = t;
            else if (s != t)
            {
                s += ctlCoeff[std::size_t (i)] * (t - s);
                if (std::abs (t - s) < 1.0e-6 * (1.0 + std::abs (t)))
                    s = t;
            }
        }

        if (! force)
            scheduleSize();

        // T^3 modulator: advance the spline phase; one map iteration per spline knot.
        tickHz = smooth[params::rate] / kBandwidthPerTick;
        tau += tickHz * double (kControl) / fs;
        while (tau >= 1.0)
        {
            tau -= 1.0;
            ctrl[0] = ctrl[1];
            ctrl[1] = ctrl[2];
            ctrl[2] = ctrl[3];
            stepMap();
            sampleObservables (ctrl[3]);
        }
        double b0, b1, b2, b3;
        bspline (tau, b0, b1, b2, b3);
        const float base = float (smooth[params::diffusion] * 0.01) * kAngleUnit;
        const float amp = float (smooth[params::depth] * 0.01) * kAngleUnit;
        alignas (32) float psi[kRotations];
        for (int k = 0; k < kRotations; ++k)
        {
            const double m = b0 * ctrl[0][std::size_t (k)] + b1 * ctrl[1][std::size_t (k)] + b2 * ctrl[2][std::size_t (k)]
                           + b3 * ctrl[3][std::size_t (k)];
            psi[k] = base + amp * float (m);
        }
        if (force)
            bf.jumpTo (psi);
        else
            bf.rampTo (psi, kControl);

        // Cloud
        const double cl = std::clamp (smooth[params::cloud] * 0.01, 0.0, 1.0);
        g = kGMax * std::sqrt (cl);
        comp = float (std::sqrt (std::max (0.0, 1.0 - g * g)));

        // Tone (balanced one-pole; Open = exact identity)
        const double fc = smooth[params::toneHz];
        const double a = fc >= double (params::spec (params::toneHz).maxValue) - 1.0e-3 ? 0.0 : std::exp (-2.0 * std::numbers::pi * fc / fs);
        toneA = float (a);
        toneB = float (1.0 - a);
        toneSq = float (std::sqrt (a * (1.0 - a)));

        widthS = float (smooth[params::width] * 0.01);

        // Bass Lock: LR4 at the smoothed frequency (bilinear, prewarped)
        const double fb = std::min (smooth[params::bassLockHz], 0.45 * fs);
        const double K = std::tan (std::numbers::pi * fb / fs);
        for (auto& c : xover)
        {
            butterworth (c.h1, K, true);
            butterworth (c.h2, K, true);
            butterworth (c.l1, K, false);
            butterworth (c.l2, K, false);
        }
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
    /// Shuffled-path response of the left output at `hz`, rotated by e^{+i w D}: real part = A (the AM gain), imaginary
    /// part = the PM-producing residue (0 outside Size fades). Uses the coefficients in use right now.
    std::complex<double> probeResponse (double hz) const noexcept
    {
        std::array<float, kLines> w = kOutL;
        bf.applyTransposed (w.data());
        const double om = 2.0 * std::numbers::pi * hz / fs;
        const double f = fadeState == FadeState::fading ? double (fadeF) : 0.0;
        std::complex<double> acc (0.0, 0.0);
        for (int j = 0; j < kLines; ++j)
        {
            auto pair = [om] (const TapGeometry& t, int k)
            {
                const double D = double (t.centre), o = double (t.offset[std::size_t (k)]);
                return (std::polar (1.0, -om * (D - o)) + std::polar (1.0, -om * (D + o))) * 0.70710678118654752;
            };
            std::complex<double> e = pair (cur, j);
            if (f > 0.0)
                e = (1.0 - f) * e + f * pair (next, j);
            acc += double (w[std::size_t (j)]) * e;
        }
        return acc * std::polar (1.0, om * double (cur.centre));
    }

private:
    void emitFrame() noexcept
    {
        frame.sequence = ++sequence;
        frame.sampleRate = float (fs);
        frame.latencySamples = 0.0f;
        frame.rate = float (smooth[params::rate]);
        frame.tickHz = float (tickHz);
        frame.depth = float (smooth[params::depth] * 0.01);
        frame.diffusion = float (smooth[params::diffusion] * 0.01);
        frame.size = target[params::size] * 0.01f;
        frame.cloud = float (smooth[params::cloud] * 0.01);
        frame.toneHz = float (smooth[params::toneHz]);
        frame.width = widthS;
        frame.bassLockHz = float (smooth[params::bassLockHz]);
        frame.mix = target[params::mix] * 0.01f;
        frame.mapSteps = float (mapSteps & 0xFFFFFFu);
        frame.loopGain = float (g) * kappaFade;
        frame.rt60 = float (predictedRt60());
        if (maxGain > 0.0f) // silent frame (no measurable ||v||): keep the last measurement
            frame.butterflyGain = std::sqrt (maxGain);
        frame.fading = fadeState == FadeState::idle ? 0.0f : 1.0f;

        int omax = 0;
        for (std::size_t j = 0; j < std::size_t (kLines); ++j)
        {
            frame.offsetMs[j] = float (1000.0 * cur.offset[j] / fs);
            omax = std::max (omax, cur.offset[j]);
        }
        frame.centreMs = float (1000.0 * cur.centre / fs);
        frame.spanLoMs = float (1000.0 * (cur.centre - omax) / fs);
        frame.spanHiMs = float (1000.0 * (cur.centre + omax) / fs);

        // torus
        for (std::size_t m = 0; m < std::size_t (kTrajectories); ++m)
        {
            frame.torusTheta[m] = float (TorusPoint::toUnit (pts[m].theta));
            frame.torusU[m] = float (TorusPoint::toUnit (pts[m].u));
            frame.torusA[m] = float (TorusPoint::toUnit (pts[m].a));
        }
        for (std::size_t i = 0; i < kTrail; ++i)
        {
            const auto& p = trail[(trailPos + i) % kTrail]; // oldest first
            frame.trailTheta[i] = float (TorusPoint::toUnit (p.theta));
            frame.trailU[i] = float (TorusPoint::toUnit (p.u));
            frame.trailA[i] = float (TorusPoint::toUnit (p.a));
        }

        // butterfly
        frame.stageSwap.fill (0.0f);
        for (int k = 0; k < kRotations; ++k)
        {
            const float c = bf.c[std::size_t (k)], s = bf.s[std::size_t (k)];
            frame.angles[std::size_t (k)] = std::atan2 (s, c) / (2.0f * kAngleUnit);
            const float n2 = c * c + s * s;
            frame.stageSwap[std::size_t (k / kPairsPerStage)] += (n2 > 0.0f ? s * s / n2 : 0.0f) / float (kPairsPerStage);
        }

        // taps: w = B^T c
        std::array<float, kLines> wL = kOutL, wR = kOutR;
        bf.applyTransposed (wL.data());
        bf.applyTransposed (wR.data());
        frame.tapL = wL;
        frame.tapR = wR;
        double n2 = 0.0, n4 = 0.0;
        for (float x : wL)
        {
            n2 += double (x) * x;
            n4 += double (x) * x * x * x;
        }
        frame.spreadLines = n4 > 0.0 ? float (n2 * n2 / n4) : 1.0f;

        // pitch probes: A = Re(H e^{iwD}) and the PM residue
        float worst = 0.0f;
        for (std::size_t k = 0; k < kProbes; ++k)
        {
            const auto h = probeResponse (double (kProbeHz[k]));
            frame.probeAmp[k] = float (h.real());
            const double mag = std::abs (h);
            if (mag > 1.0e-6)
                worst = std::max (worst, float (std::abs (h.imag()) / mag));
        }
        frame.phaseError = worst;
        const bool exactPath = g <= 0.0 && fadeState == FadeState::idle;
        frame.pitchLock = ! exactPath ? kLockNone : (target[params::mix] >= 100.0f ? kLockExact : kLockWet);

        const double samples = double (kFrameSamples);
        const double den = std::sqrt (sumLL * sumRR);
        frame.wetCorrelation = den > 1.0e-20 ? float (sumLR / den) : 1.0f;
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
        maxGain = 0.0f;
        framePos = 0;
    }

    double fs = 48000.0;
    bool prepared = false, hostBypassed = false;
    std::array<float, std::size_t (params::count)> target {};
    std::array<double, std::size_t (params::count)> smooth {}, ctlCoeff {};

    // lines
    std::vector<float> buf;
    std::size_t lineLen = 0;
    std::uint32_t lineMask = 0, pos = 0;
    TapGeometry cur {}, next {};
    std::array<float, kLines> tone {};
    FadeState fadeState = FadeState::idle;
    int fadeLen = 2400, armLen = 600, fadeCount = 0;
    float fadeF = 0.0f, kappaFade = 1.0f, kappaTarget = 1.0f, kappaStep = 0.0f;
    std::array<Crossover, 2> xover {};
    int controlPos = 0;

    // modulator
    TorusMap map {};
    std::array<TorusPoint, kTrajectories> pts {};
    std::array<TorusPoint, kTrail> trail {};
    std::size_t trailPos = 0;
    std::uint32_t mapSteps = 0;
    std::array<std::array<float, kRotations>, 4> ctrl {};
    double tau = 0.0, tickHz = 1.56;
    Butterfly bf {};

    // control-derived
    double g = 0.0;
    float comp = 1.0f, toneA = 0.0f, toneB = 1.0f, toneSq = 0.0f, widthS = 1.0f;

    // per-sample smoothers
    float dryG = 1.0f, wetG = 0.0f, dryT = 1.0f, wetT = 0.0f, gain = 1.0f, gainT = 1.0f;
    float mixCoeff = 0.001f, gainCoeff = 0.001f, lockCoeff = 0.001f, lockAmt = 1.0f, lockTarget = 1.0f;
    float bypassMix = 0.0f, bypassStep = 0.001f;

    // telemetry
    MeteringSnapshot* meters = nullptr;
    std::unique_ptr<TelemetryRing> ring;
    VelvetTelemetryFrame frame {};
    std::uint32_t sequence = 0, framePos = 0, frameCount = 0;
    double sumIn = 0.0, sumOut = 0.0, sumWet = 0.0, sumLL = 0.0, sumRR = 0.0, sumLR = 0.0;
    float maxGain = 0.0f;
    dsp::RealFft fft;
    std::vector<float> fftIn, fftRe, fftIm, specBuf, hann;
    int specPos = 0;
    std::array<int, kSpectrumBands> bandLo {}, bandHi {};
};

} // namespace sousa::velvet

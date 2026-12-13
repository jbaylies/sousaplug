// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ECOSYSTEM GLASS stereo engine (T-023). Framework-free; owned by EcosystemGlassProcessor. Latency 0.
//
//   per channel:  in ─┬─ raw (dry path, bit-exact) ───────────────────────────────────────────────────────────┐
//                     └─ LR4 tree (TPT SVF, 11 sections): Sub | Low-Mid | Presence | Air, all-pass compensated  │
//                          so Sub + LowMid + Pres + Air = AP(fl) AP(fm) AP(fh) x  (flat magnitude, E5)           │
//                        band i x g_i  (g_i = x_i ^ (Depth / 6.02 dB), ramped per sample)                       │
//                        └─ optional level-preserving tanh drive (ADAA residual, Drive > 0 only)                 │
//                        eco = sum of bands ─────────────┬──────────────────────────────────────────┐           │
//                                                        mid                                        │           │
//   glass:  64 chromatic voices (A1 + i semitones, Tune): A_i <- R A_i + (1 - R) mid e^{-j w_i n},     │           │
//           voice_i = 2 Re(A_i e^{j w_i n}) (constant peak gain 1, |A_i| <= max |mid|), panned       │           │
//           R = exp(-rho / fs),  rho = rhoYoung (rhoFossil / rhoYoung) ^ phi                           │           │
//   wet = eco + Glass x voices;  out = Output x [(1 - Mix) AP(x) + Mix wet]   ◄───────────────────────┘           │
//         ─► Mix 0 % switch (20 ms crossfade to Output x raw) ─► Bypass (20 ms crossfade to raw) ◄────────────────┘
//
// Control rate: one tick every P = round(fs / 1500) samples (host-block independent):
//  * organism (ecosystem_network.h): band transient contrast c_i = tanh(ln((fast + floor) / (slow + floor)) / 1.5)
//    from per-band peak envelopes, weighted by the band's prominence (fast level / loudest band's fast level); rate of
//    reaction r (owned by band r): k_r = kappaEff exp(L Hunger c_r), L = 0.35, so every k_r(t) stays in
//    [kappaEff e^-L, kappaEff e^L]; one modified Patankar-Euler step; new gain targets g_i = x_i ^ (Depth / 6.02 dB).
//  * glass (ecosystem_glass.h): field h = Hmax p, p the TONAL presence of the glass input: the energy the 64 voice
//    demodulators capture at a fixed 30 ms bandwidth (sustained pitched notes: p ~ 1; drums / noise: p ~ 0.1; never
//    the voices' own ring, so no feedback); one TAP step with tau = AgeTime d_0 (slowest mode's clock = Age Time), a clock
//    that runs at full speed while sound is present and at 1 / (1 + 7 Freeze) of it in silence (the cold glass
//    relaxes more slowly); phi = clamp(x_0 / x0Full, 0, 1), x_0 the slowest critical coordinate and x0Full its fully
//    aged value at h = Hmax. A hold of s seconds gives phi ~ 1 - exp(-s / AgeTime): 80 ms -> 0.08, 2 s -> 0.86.
//  * hibernation: kappaEff = kappa (1 - phi / 2) -- a frozen glass slows the organism's breathing.
//
// Threads: prepare() message thread (allocates); setParameter() / process() audio thread (no allocation, no locks);
// telemetry().tryPop() GUI thread. MeteringSnapshot (optional) is max-merged per process() call.

#pragma once

#include "ecosystem_glass.h"
#include "ecosystem_network.h"
#include "ecosystem_params.h"
#include "ecosystem_telemetry.h"

#include <sousa_dsp/real_fft.h>
#include <sousa_dsp/simd4.h>
#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>

namespace sousa::ecosystem
{

/// Topology-preserving-transform state-variable filter (Zavalishin), Butterworth damping k = sqrt 2.
struct SvfCoeffs
{
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
    static constexpr float k = 1.41421356237f;

    void set (double hz, double fs) noexcept
    {
        const double g = std::tan (std::numbers::pi * std::clamp (hz, 10.0, 0.45 * fs) / fs);
        const double d1 = 1.0 / (1.0 + g * (g + double (k)));
        a1 = float (d1);
        a2 = float (g * d1);
        a3 = float (g * g * d1);
    }
};

struct Svf
{
    float ic1 = 0.0f, ic2 = 0.0f;

    /// Returns band-pass v1 and low-pass v2; high-pass = x - k v1 - v2, all-pass = x - 2 k v1.
    inline void tick (const SvfCoeffs& c, float x, float& bp, float& lp) noexcept
    {
        const float v3 = x - ic2;
        const float v1 = c.a1 * ic1 + c.a2 * v3;
        const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        bp = v1;
        lp = v2;
    }
    inline float lowpass (const SvfCoeffs& c, float x) noexcept
    {
        float bp, lp;
        tick (c, x, bp, lp);
        return lp;
    }
    inline float highpass (const SvfCoeffs& c, float x) noexcept
    {
        float bp, lp;
        tick (c, x, bp, lp);
        return x - SvfCoeffs::k * bp - lp;
    }
    inline float allpass (const SvfCoeffs& c, float x) noexcept
    {
        float bp, lp;
        tick (c, x, bp, lp);
        return x - 2.0f * SvfCoeffs::k * bp;
    }
    void clear() noexcept { ic1 = ic2 = 0.0f; }
};

/// Linkwitz-Riley 4th-order split from three SVF sections: lo = LP2(LP2 x), hi = HP2(HP2 x); lo + hi = AP2(x).
struct Lr4Split
{
    Svf s1, sLo, sHi;
    inline void process (const SvfCoeffs& c, float x, float& lo, float& hi) noexcept
    {
        float bp, lp;
        s1.tick (c, x, bp, lp);
        const float hp = x - SvfCoeffs::k * bp - lp;
        lo = sLo.lowpass (c, lp);
        hi = sHi.highpass (c, hp);
    }
    void clear() noexcept
    {
        s1.clear();
        sLo.clear();
        sHi.clear();
    }
};

/// Level-preserving drive y = x + w (ADAA[tanh(d x) / d](x) - ADAA[id](x)): unity small-signal gain, peaks above
/// 1 / d compressed; ADAA (first order, on the residual) suppresses aliasing; w = 0 is the exact identity.
struct TanhDrive
{
    double xPrev = 0.0, aPrev = 0.0;

    static double lncosh (double z) noexcept
    {
        const double az = std::abs (z);
        return az + std::log1p (std::exp (-2.0 * az)) - 0.69314718055994530942;
    }
    static double antiderivative (double x, double d) noexcept { return lncosh (d * x) / (d * d); }

    void retune (double d) noexcept { aPrev = antiderivative (xPrev, d); }
    void clear (double d) noexcept
    {
        xPrev = 0.0;
        aPrev = antiderivative (0.0, d);
    }

    inline float process (float xf, double d, float w) noexcept
    {
        const double x = xf;
        const double a = antiderivative (x, d);
        const double dx = x - xPrev;
        double h;
        if (std::abs (dx) > 1.0e-5)
            h = (a - aPrev) / dx - 0.5 * (x + xPrev);
        else
        {
            const double xm = 0.5 * (x + xPrev);
            h = std::tanh (d * xm) / d - xm;
        }
        xPrev = x;
        aPrev = a;
        return float (x + double (w) * h);
    }
};

class EcosystemEngine
{
public:
    using TelemetryRing = LockFreeTelemetryRing<EcosystemTelemetryFrame, 32>;

    static constexpr double kTickHz = 1500.0;
    static constexpr int kVoices = kSpins;
    static constexpr double kVoiceBaseHz = 55.0;       ///< voice 0 = A1; voice i = A1 + i semitones (to G#6 ... 2.09 kHz)
    /// Hmax: small-field (linear-response) regime. The critical gap d_0 = 0.066 is fragile: at Hmax = 0.04 the tanh
    /// cubic term already raises the edge rate by ~60 % (phi runs 25 % ahead of the clock, E7); at 0.01 it is < 5 %.
    static constexpr double kFieldMax = 0.01;
    static constexpr double kGateDb = -50.0;           ///< tonal presence p ~ 1/2 at this tonal RMS
    static constexpr double kPresenceMs = 150.0;       ///< total-energy time constant (same window as the tonal power)
    static constexpr double kTonalMs = 60.0;           ///< tonal analysis time constant (fixed: ~2.7 Hz voice bandwidth)
    static constexpr double kTonalPowerMs = 150.0;     ///< power average before the peak test (onset delay ~0.2 s)
    static constexpr double kTonalRel = 0.25;          ///< tonal energy must also be a fair share of the total
    static constexpr double kFastAttackMs = 2.0, kFastReleaseMs = 40.0, kSlowMs = 400.0;
    static constexpr double kEnvFloor = 1.0e-4;        ///< -80 dBFS: silence has zero contrast
    static constexpr double kContrastScale = 1.5;
    static constexpr double kMinRatio = 1.5;           ///< crossovers kept at least this far apart
    static constexpr double kDriveMaxDb = 24.0;
    static constexpr float kGlassMaxGain = 1.41421356f;
    static constexpr int kFftSize = 2048;

    EcosystemEngine()
        : sample (std::make_unique<GlassSample>())
        , glass (*sample)
        , ring (std::make_unique<TelemetryRing>())
    {
        for (int i = 0; i < params::count; ++i)
            target[std::size_t (i)] = params::spec (i).defaultValue;
        calibrateGlass();
    }

    /// Allocates. Message thread, audio stopped.
    void prepare (double sampleRate)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        tickPeriod = std::max (1, int (std::lround (fs / kTickHz)));
        tickDt = double (tickPeriod) / fs;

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
            ctlCoeff[std::size_t (i)] = ms > 0.0 ? 1.0 - std::exp (-tickDt / (ms * 1.0e-3)) : 1.0;
        }
        mixCoeff = perSampleCoeff (params::spec (params::mix).smoothingMs * 1.0e-3, fs);
        gainCoeff = perSampleCoeff (params::spec (params::outputDb).smoothingMs * 1.0e-3, fs);
        glassCoeff = perSampleCoeff (params::spec (params::glass).smoothingMs * 1.0e-3, fs);
        fadeStep = float (1.0 / std::max (1.0, params::kBypassFadeMs * 1.0e-3 * fs));
        fastAtk = 1.0 - std::exp (-tickDt / (kFastAttackMs * 1.0e-3));
        fastRel = 1.0 - std::exp (-tickDt / (kFastReleaseMs * 1.0e-3));
        slowCoef = 1.0 - std::exp (-tickDt / (kSlowMs * 1.0e-3));
        presCoef = 1.0 - std::exp (-tickDt / (kPresenceMs * 1.0e-3));
        tonalCoef = 1.0 - std::exp (-tickDt / (kTonalMs * 1.0e-3));
        tonalPowCoef = 1.0 - std::exp (-tickDt / (kTonalPowerMs * 1.0e-3));
        orbitCoef = 1.0 - std::exp (-double (kFrameSamples) / (0.1 * fs));

        prepared = true;
        reset();
    }

    /// Clears all audio state: the organism restarts balanced (x = 1), the glass at m = 0 (young), every smoother
    /// jumps to its target. Message thread.
    void reset() noexcept
    {
        for (int i = 0; i < params::count; ++i)
            smooth[std::size_t (i)] = double (target[std::size_t (i)]);
        for (auto& c : chans)
        {
            c.splitMid.clear();
            c.splitLow.clear();
            c.splitHigh.clear();
            c.apLow.clear();
            c.apHigh.clear();
        }
        x = { 1.0, 1.0, 1.0, 1.0 };
        for (int b = 0; b < kSpecies; ++b)
        {
            envFast[std::size_t (b)] = envSlow[std::size_t (b)] = 0.0;
            bandPeak[std::size_t (b)] = 0.0f;
            contrast[std::size_t (b)] = 0.0;
        }
        glass.reset();
        presenceE = 0.0;
        presence = 0.0;
        phi = 0.0;
        holdSec = 0.0;
        vSum2 = 0.0;
        minEver = 1.0;
        for (int i = 0; i < kVoices; ++i)
        {
            are[std::size_t (i)] = aim[std::size_t (i)] = 0.0f;
            sRe[std::size_t (i)] = sIm[std::size_t (i)] = barRe[std::size_t (i)] = barIm[std::size_t (i)] = tonalPow[std::size_t (i)] = 0.0f;
            phase[std::size_t (i)] = 0.0;
        }
        tonalE = 0.0;

        mixS = target[params::mix] * 0.01f;
        gain = gainT = dbToGain (target[params::outputDb]);
        glassG = glassGainFor (target[params::glass]);
        zeroFade = target[params::mix] <= 0.0f ? 1.0f : 0.0f;
        bypassMix = bypassTarget() ? 1.0f : 0.0f;

        tickPos = 0;
        applyControls (true);
        for (int b = 0; b < kSpecies; ++b)
        {
            gCur[std::size_t (b)] = gTarget[std::size_t (b)];
            gStep[std::size_t (b)] = 0.0f;
        }
        driveW = driveWTarget;
        for (auto& c : chans)
            for (auto& d : c.drive)
                d.clear (driveD);

        frame = {};
        framePos = 0;
        frameCount = 0;
        specPos = 0;
        std::fill (specBuf.begin(), specBuf.end(), 0.0f);
        sumIn = sumOut = sumGlass = 0.0;
        lastOrbitAngle = 0.0;
        breath = 0.0;
        haveOrbit = false;
    }

    /// Display-unit value (params::kSpecs). Audio thread; just sets a target.
    void setParameter (int index, float value) noexcept
    {
        if (index < 0 || index >= params::count)
            return;
        const float v = params::legalise (index, value);
        target[std::size_t (index)] = v;
        if (index == params::outputDb)
            gainT = dbToGain (v);
    }

    float getParameter (int index) const noexcept { return target[std::size_t (index)]; }
    void setHostBypassed (bool b) noexcept { hostBypassed = b; }
    void setMeteringSnapshot (MeteringSnapshot* snapshot) noexcept { meters = snapshot; }
    TelemetryRing& telemetry() noexcept { return *ring; }

    int latencySamples() const noexcept { return 0; }
    /// The longest glass ring-out at the current Freeze (fossil T60) plus the young decay, in samples.
    int tailSamples() const noexcept
    {
        const double t = params::freezeToFossilT60 (target[params::freeze]) + target[params::decay];
        return int (std::ceil (t * fs));
    }
    double sampleRate() const noexcept { return fs; }
    int controlTickPeriod() const noexcept { return tickPeriod; }

    //==============================================================================
    // Introspection for the harness and telemetry.
    const State& populations() const noexcept { return x; }
    const Rates& rates() const noexcept { return k; }
    double kappaEffective() const noexcept { return kappaEff; }
    float bandGain (int b) const noexcept { return gCur[std::size_t (b)]; }
    double fossilFraction() const noexcept { return phi; }
    double presenceLevel() const noexcept { return presence; }
    double voiceRho() const noexcept { return rho; }
    double permanenceFloor() const noexcept { return minEver; }
    const SpinGlass& spinGlass() const noexcept { return glass; }
    const GlassSample& glassSample() const noexcept { return *sample; }
    double x0Full() const noexcept { return x0full; }
    double glassTau() const noexcept { return tau; }
    double voiceHz (int i) const noexcept { return voiceFreq[std::size_t (i)]; }
    /// Voice amplitude (2 |A_i|).
    float voiceLevel (int i) const noexcept
    {
        return 2.0f * std::sqrt (are[std::size_t (i)] * are[std::size_t (i)] + aim[std::size_t (i)] * aim[std::size_t (i)]);
    }
    /// Test hooks: freeze the organism (rates still computed) / zero the band gains' motion. Never used by the plugin.
    void setOrganismFrozen (bool frozen) noexcept { organismFrozen = frozen; }

    //==============================================================================
    /// In-place processing. `right == nullptr`: mono.
    void process (float* left, float* right, int n) noexcept
    {
        if (! prepared)
            return; // never prepared: pass the input through untouched
        const bool mono = right == nullptr;
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            if (tickPos == 0)
                applyTick();
            tickPos = (tickPos + 1) % tickPeriod;

            const float rawL = left[i];
            const float rawR = mono ? rawL : right[i];
            const float xL = std::isfinite (rawL) ? rawL : 0.0f;
            const float xR = mono ? xL : (std::isfinite (rawR) ? rawR : 0.0f);

            mixS = approach (mixS, target[params::mix] * 0.01f, mixCoeff);
            gain = approach (gain, gainT, gainCoeff);
            glassG = approach (glassG, glassGainFor (target[params::glass]), glassCoeff);
            for (int b = 0; b < kSpecies; ++b)
                gCur[std::size_t (b)] += gStep[std::size_t (b)];

            // --- organism: LR4 tree, band VCAs, drive -------------------------------------------------------------
            float bandsL[kSpecies], bandsR[kSpecies];
            float apL = 0.0f, apR = 0.0f, ecoL = 0.0f, ecoR = 0.0f;
            splitBands (chans[0], xL, bandsL);
            if (! mono)
                splitBands (chans[1], xR, bandsR);
            for (int b = 0; b < kSpecies; ++b)
            {
                const float g = gCur[std::size_t (b)];
                float yl = g * bandsL[b];
                apL += bandsL[b];
                if (driveW > 0.0f)
                    yl = chans[0].drive[std::size_t (b)].process (yl, driveD, driveW);
                ecoL += yl;
                float pk = std::abs (bandsL[b]);
                if (! mono)
                {
                    float yr = g * bandsR[b];
                    apR += bandsR[b];
                    if (driveW > 0.0f)
                        yr = chans[1].drive[std::size_t (b)].process (yr, driveD, driveW);
                    ecoR += yr;
                    pk = std::max (pk, std::abs (bandsR[b]));
                }
                bandPeak[std::size_t (b)] = std::max (bandPeak[std::size_t (b)], pk);
            }
            if (mono)
            {
                apR = apL;
                ecoR = ecoL;
            }

            // --- glass voices -------------------------------------------------------------------------------------
            const float v = 0.5f * (ecoL + ecoR);
            vSum2 += double (v) * v;
            float vl, vr;
            runVoices (v, vl, vr);
            const float gl = glassG * vl, gr = glassG * vr;

            // --- mix, output, Mix-0 switch, bypass ---------------------------------------------------------------
            float ol = gain * ((1.0f - mixS) * apL + mixS * (ecoL + gl));
            float orr = gain * ((1.0f - mixS) * apR + mixS * (ecoR + gr));
            const float zt = target[params::mix] <= 0.0f ? 1.0f : 0.0f;
            if (zeroFade != zt)
                zeroFade = zt > zeroFade ? std::min (zt, zeroFade + fadeStep) : std::max (zt, zeroFade - fadeStep);
            if (zeroFade >= 1.0f)
            {
                ol = gain * xL;
                orr = gain * xR;
                if (gain == 1.0f)
                {
                    ol = rawL; // Mix 0 %, 0 dB: the input bit for bit (latency 0)
                    orr = rawR;
                }
            }
            else if (zeroFade > 0.0f)
            {
                ol += zeroFade * (gain * xL - ol);
                orr += zeroFade * (gain * xR - orr);
            }
            const float bt = bypassTarget() ? 1.0f : 0.0f;
            if (bypassMix != bt)
                bypassMix = bt > bypassMix ? std::min (bt, bypassMix + fadeStep) : std::max (bt, bypassMix - fadeStep);
            if (bypassMix >= 1.0f)
            {
                ol = rawL;
                orr = rawR;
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
            sumGlass += 0.5 * (double (gl) * gl + double (gr) * gr);
            specBuf[std::size_t (specPos)] = 0.5f * (ol + outR);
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
            meters->activeVoiceOrModeCount.store (std::uint32_t (frame.activeVoices), std::memory_order_relaxed);
        }
    }

private:
    struct Channel
    {
        Lr4Split splitMid, splitLow, splitHigh;
        Svf apLow, apHigh; ///< compensation: the low branch through AP(fh), the high branch through AP(fl)
        std::array<TanhDrive, kSpecies> drive {};
    };

    bool bypassTarget() const noexcept { return hostBypassed || target[params::bypass] >= 0.5f; }
    static float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
    static float glassGainFor (float pct) noexcept { return kGlassMaxGain * std::clamp (pct * 0.01f, 0.0f, 1.0f); }

    static float approach (float v, float t, float coeff, float snap = 1.0e-7f) noexcept
    {
        v += coeff * (t - v);
        return std::abs (t - v) < snap ? t : v;
    }

    static float perSampleCoeff (double seconds, double rate) noexcept
    {
        return seconds <= 0.0 ? 1.0f : float (1.0 - std::exp (-1.0 / (seconds * rate)));
    }

    inline void splitBands (Channel& c, float in, float* bands) noexcept
    {
        float lo, hi;
        c.splitMid.process (cMid, in, lo, hi);
        lo = c.apHigh.allpass (cHigh, lo);
        hi = c.apLow.allpass (cLow, hi);
        c.splitLow.process (cLow, lo, bands[0], bands[1]);
        c.splitHigh.process (cHigh, hi, bands[2], bands[3]);
    }

    /// 64 complex demodulating resonators, 4 lanes at a time. Output is the panned sum (vl, vr).
    inline void runVoices (float v, float& vl, float& vr) noexcept
    {
        using dsp::F4;
        const F4 R = F4::broadcast (voiceR), bv = F4::broadcast (voiceB * v), vv = F4::broadcast (v);
        F4 accL = F4::zero(), accR = F4::zero();
        for (int q = 0; q < kVoices; q += 4)
        {
            const F4 pr = F4::load (pre.data() + q), pi = F4::load (pim.data() + q);
            F4 ar = F4::load (are.data() + q), ai = F4::load (aim.data() + q);
            ar = R * ar + bv * pr; // + (1 - R) v e^{-j w n}
            ai = R * ai - bv * pi;
            const F4 out = ar * pr - ai * pi; // Re(A e^{j w n})
            accL = accL + F4::load (panL.data() + q) * out;
            accR = accR + F4::load (panR.data() + q) * out;
            const F4 cr = F4::load (rotRe.data() + q), ci = F4::load (rotIm.data() + q);
            (pr * cr - pi * ci).store (pre.data() + q);
            (pr * ci + pi * cr).store (pim.data() + q);
            ar.store (are.data() + q);
            ai.store (aim.data() + q);
            // fixed-bandwidth tonal analysis of the same input (no dependence on the voice decay: no feedback)
            (F4::load (sRe.data() + q) + vv * pr).store (sRe.data() + q);
            (F4::load (sIm.data() + q) - vv * pi).store (sIm.data() + q);
        }
        vl = dsp::hsum (accL);
        vr = dsp::hsum (accR);
    }

    /// Steady state of the glass at h = Hmax (fixed point of the TAP map): x0Full and the fossil normalisation.
    void calibrateGlass() noexcept
    {
        glass.reset();
        for (int it = 0; it < 6000; ++it)
            glass.step (0.25f, float (kFieldMax), 1.0f);
        x0full = std::max (1.0e-9, double (glass.x[0]));
        double mx = 1.0e-12;
        for (int i = 0; i < kSpins; ++i)
            mx = std::max (mx, double (std::abs (glass.edgeLocal (i))));
        fossilNorm = float (1.0 / mx);
        glass.reset();
    }

    /// Parameter smoothing and every control derived from the smoothed values.
    void applyControls (bool force) noexcept
    {
        for (int i = 0; i < params::count; ++i)
        {
            auto& s = smooth[std::size_t (i)];
            const double t = target[std::size_t (i)];
            if (force || ctlCoeff[std::size_t (i)] >= 1.0)
                s = t;
            else if (s != t)
            {
                s += ctlCoeff[std::size_t (i)] * (t - s);
                if (std::abs (t - s) < 1.0e-6 * (1.0 + std::abs (t)))
                    s = t;
            }
        }

        // crossovers (kept ordered and apart)
        double fm = smooth[params::xoverMid];
        double fl = std::min (smooth[params::xoverLow], fm / kMinRatio);
        double fh = std::max (smooth[params::xoverHigh], fm * kMinRatio);
        fh = std::min (fh, 0.45 * fs);
        fm = std::min (fm, fh / kMinRatio);
        fl = std::min (fl, fm / kMinRatio);
        xoverHz = { fl, fm, fh };
        cLow.set (fl, fs);
        cMid.set (fm, fs);
        cHigh.set (fh, fs);

        // organism controls
        kappa = params::metabolismToKappa (smooth[params::metabolism]);
        hungerS = smooth[params::hunger] * 0.01;
        gammaExp = smooth[params::depth] / (20.0 * std::log10 (2.0));

        // drive
        const double dr = std::clamp (smooth[params::drive] * 0.01, 0.0, 1.0);
        const double newD = std::pow (10.0, kDriveMaxDb * dr / 20.0);
        driveWTarget = float (std::min (1.0, dr / 0.1));
        if (newD != driveD)
        {
            driveD = newD;
            for (auto& c : chans)
                for (auto& d : c.drive)
                    d.retune (driveD);
        }

        // glass clock and voice decay
        tau = std::max (1.0e-4, smooth[params::ageTime] * sample->g[0] / kCriticalTime);
        coldClock = params::freezeToColdClock (smooth[params::freeze]);
        youngT60 = smooth[params::decay];
        fossilT60 = std::max (youngT60, params::freezeToFossilT60 (smooth[params::freeze]));

        if (force)
        {
            computeRatesAndGains();
            updateVoiceDecay();
        }

        // voice tuning (Tune is not smoothed: the phase accumulators keep every voice continuous)
        if (! force && smooth[params::tune] == tunedCents)
            return;
        tunedCents = smooth[params::tune];
        const double tuneRatio = std::pow (2.0, tunedCents / 1200.0);
        for (int i = 0; i < kVoices; ++i)
        {
            const double hz = kVoiceBaseHz * std::pow (2.0, double (i) / 12.0) * tuneRatio;
            voiceFreq[std::size_t (i)] = hz;
            omega[std::size_t (i)] = 2.0 * std::numbers::pi * hz / fs;
            rotRe[std::size_t (i)] = float (std::cos (omega[std::size_t (i)]));
            rotIm[std::size_t (i)] = float (std::sin (omega[std::size_t (i)]));
            const double th = 0.25 * std::numbers::pi * (1.0 + 0.7 * std::sin (2.39996322972865332 * double (i)));
            panL[std::size_t (i)] = float (2.0 * std::cos (th)); // x 2: voice = 2 Re(A e^{jwn})
            panR[std::size_t (i)] = float (2.0 * std::sin (th));
        }
    }

    void computeRatesAndGains() noexcept
    {
        kappaEff = kappa * (1.0 - 0.5 * phi);
        for (int r = 0; r < kReactions; ++r)
            k[std::size_t (r)] = kappaEff * std::exp (params::kRateSpanLn * hungerS * contrast[std::size_t (r)]);
        for (int b = 0; b < kSpecies; ++b)
            gTarget[std::size_t (b)] = float (std::pow (x[std::size_t (b)], gammaExp));
    }

    void updateVoiceDecay() noexcept
    {
        const double rhoY = 6.907755278982137 / youngT60, rhoF = 6.907755278982137 / fossilT60;
        rho = rhoY * std::pow (rhoF / rhoY, std::clamp (phi, 0.0, 1.0));
        const double R = std::exp (-rho / fs);
        voiceR = float (R);
        voiceB = float (1.0 - R);
    }

    /// One control tick: smoothing, envelopes -> rates, organism step, glass step, voice decay, gain ramps.
    void applyTick() noexcept
    {
        applyControls (false);

        // band transient contrast from the peak envelopes of the last tick
        for (int b = 0; b < kSpecies; ++b)
        {
            const double pk = double (bandPeak[std::size_t (b)]);
            bandPeak[std::size_t (b)] = 0.0f;
            double& f = envFast[std::size_t (b)];
            f += (pk > f ? fastAtk : fastRel) * (pk - f);
            double& s = envSlow[std::size_t (b)];
            s += slowCoef * (pk - s);
            contrast[std::size_t (b)] = std::tanh (std::log ((f + kEnvFloor) / (s + kEnvFloor)) / kContrastScale);
        }
        // prominence: a band drives its reaction in proportion to its fast level relative to the loudest band, so
        // crossover leakage and onset clicks in quiet bands (whose slow envelopes sit near the floor and would
        // otherwise saturate their contrast) do not steer the organism; c stays in [-1, 1]
        double loudest = kEnvFloor;
        for (double f : envFast)
            loudest = std::max (loudest, f);
        for (int b = 0; b < kSpecies; ++b)
            contrast[std::size_t (b)] *= std::min (1.0, (envFast[std::size_t (b)] + kEnvFloor) / loudest);

        // glass: TONAL presence -> field, one TAP step, fossil fraction. Etonal = sum_i 2 |S_i|^2, S_i the 30 ms
        // demodulated input at voice i (a sine of amplitude a on a voice pitch gives a^2 / 2 = its power); Etotal = the
        // 30 ms mean square. p = (1 + r) Et / (Et + gate + r Etot), clamped to 1: ~1 for sustained pitched notes, ~0.1
        // for noise / drums (whose narrow-band capture is ~2 %), 0 in silence.
        const double meanSq = vSum2 / double (tickPeriod);
        vSum2 = 0.0;
        presenceE += presCoef * (meanSq - presenceE);
        const float invP = 1.0f / float (tickPeriod), tc = float (tonalCoef);
        std::array<double, kVoices> e {};
        for (int i = 0; i < kVoices; ++i)
        {
            float& br = barRe[std::size_t (i)];
            float& bi = barIm[std::size_t (i)];
            br += tc * (sRe[std::size_t (i)] * invP - br);
            bi += tc * (sIm[std::size_t (i)] * invP - bi);
            sRe[std::size_t (i)] = sIm[std::size_t (i)] = 0.0f;
            if (std::abs (br) < 1.0e-20f)
                br = 0.0f;
            if (std::abs (bi) < 1.0e-20f)
                bi = 0.0f;
            // HELD power: min(instantaneous, 150 ms average). A sustained note has inst ~ avg and counts fully (after
            // the average has risen: the onset delay); a decaying pluck / kick has inst << avg within ~0.1 s and drops
            // out; noise powers fluctuate (chi-square, few degrees of freedom) and the min suppresses their peaks.
            const float inst = 2.0f * (br * br + bi * bi);
            float& pw = tonalPow[std::size_t (i)];
            pw += float (tonalPowCoef) * (inst - pw);
            if (pw < 1.0e-30f)
                pw = 0.0f;
            e[std::size_t (i)] = double (std::min (inst, pw));
        }
        // peakiness: a voice counts only by how far it exceeds twice its quieter neighbour (a note is a peak; noise,
        // a pitch-gliding kick or a dense low register are flat across neighbours and count ~0; a semitone cluster
        // still counts because each note has one quiet neighbour)
        // (the candidate's HELD power against its neighbours' stable 150 ms averages)
        double eTonal = 0.0;
        for (int i = 0; i < kVoices; ++i)
        {
            const double lo = double (tonalPow[std::size_t (i > 0 ? i - 1 : i + 1)]);
            const double hi = double (tonalPow[std::size_t (i + 1 < kVoices ? i + 1 : i - 1)]);
            eTonal += std::max (0.0, e[std::size_t (i)] - 2.0 * std::min (lo, hi));
        }
        tonalE = eTonal;
        const double gate = std::pow (10.0, kGateDb / 10.0);
        presence = std::min (1.0, (1.0 + kTonalRel) * eTonal / (eTonal + gate + kTonalRel * presenceE));
        const double dtEff = tickDt * (presence + (1.0 - presence) * coldClock);
        const float alpha = float (1.0 - std::exp (-dtEff / tau));
        glass.step (alpha, float (kFieldMax * presence), 1.0f);
        phi = std::clamp (double (glass.x[0]) / x0full, 0.0, 1.0);
        if (presence > 0.5)
            holdSec += tickDt;
        else if (presence < 0.2)
            holdSec = 0.0;
        updateVoiceDecay();

        // organism: envelope-driven rates (hibernating with the glass), one Patankar step, gain targets
        computeRatesAndGains();
        if (! organismFrozen)
            patankarStep (x, k, tickDt);
        for (double v : x)
            minEver = std::min (minEver, v);
        for (int b = 0; b < kSpecies; ++b)
            gTarget[std::size_t (b)] = float (std::pow (x[std::size_t (b)], gammaExp));
        for (int b = 0; b < kSpecies; ++b)
            gStep[std::size_t (b)] = (gTarget[std::size_t (b)] - gCur[std::size_t (b)]) / float (tickPeriod);

        // drive blend ramps at tick rate (the shape itself only changes here)
        driveW = driveWTarget;

        // voice phasors: exact phase per tick (double accumulators), rotated per sample within the tick
        for (int i = 0; i < kVoices; ++i)
        {
            double& ph = phase[std::size_t (i)];
            pre[std::size_t (i)] = float (std::cos (ph)); // P = e^{j w n}; runVoices demodulates with conj(P)
            pim[std::size_t (i)] = float (std::sin (ph));
            ph += omega[std::size_t (i)] * double (tickPeriod);
            if (ph > 2.0 * std::numbers::pi)
                ph = std::fmod (ph, 2.0 * std::numbers::pi);
            if (std::abs (are[std::size_t (i)]) < 1.0e-20f)
                are[std::size_t (i)] = 0.0f;
            if (std::abs (aim[std::size_t (i)]) < 1.0e-20f)
                aim[std::size_t (i)] = 0.0f;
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
        const float scale = 4.0f / (float (kFftSize) * float (kFftSize));
        for (std::size_t b = 0; b < kSpectrumBands; ++b)
        {
            float mx = 0.0f;
            for (int q = bandLo[b]; q < bandHi[b]; ++q)
                mx = std::max (mx, fftRe[std::size_t (q)] * fftRe[std::size_t (q)] + fftIm[std::size_t (q)] * fftIm[std::size_t (q)]);
            const float p = mx * scale;
            const float d = p > 1.0e-14f ? 10.0f * std::log10 (p) : -140.0f;
            frame.spectrum[b] = std::clamp ((d - kSpectrumFloorDb) / -kSpectrumFloorDb, 0.0f, 1.0f);
        }
    }

    static float levelUnit (double linear) noexcept
    {
        const double d = linear > 1.0e-9 ? 20.0 * std::log10 (linear) : -180.0;
        return float (std::clamp ((d - kLevelFloorDb) / -kLevelFloorDb, 0.0, 1.0));
    }

    void emitFrame() noexcept
    {
        frame.sequence = ++sequence;
        frame.sampleRate = float (fs);
        frame.latencySamples = 0.0f;
        frame.metabolismHz = float (smooth[params::metabolism]);
        frame.kappa = float (kappa);
        frame.kappaEff = float (kappaEff);
        frame.hibernation = kappa > 0.0 ? float (kappaEff / kappa) : 1.0f;
        frame.hunger = float (hungerS);
        frame.depthDb = float (smooth[params::depth]);
        frame.drive = float (smooth[params::drive] * 0.01);
        frame.xoverLowHz = float (xoverHz[0]);
        frame.xoverMidHz = float (xoverHz[1]);
        frame.xoverHighHz = float (xoverHz[2]);
        frame.glass = float (smooth[params::glass] * 0.01);
        frame.ageTime = float (smooth[params::ageTime]);
        frame.freeze = float (smooth[params::freeze] * 0.01);
        frame.fossilT60 = float (fossilT60);
        frame.youngT60 = float (youngT60);
        frame.tuneCents = float (smooth[params::tune]);
        frame.mix = target[params::mix] * 0.01f;

        double sum = 0.0, mn = 1.0e9;
        for (int b = 0; b < kSpecies; ++b)
        {
            const double xb = x[std::size_t (b)];
            sum += xb;
            mn = std::min (mn, xb);
            frame.population[std::size_t (b)] = float (xb);
            frame.gainDb[std::size_t (b)] = float (smooth[params::depth] * std::log2 (xb));
            frame.bandLevel[std::size_t (b)] = levelUnit (envSlow[std::size_t (b)]);
            frame.contrast[std::size_t (b)] = float (contrast[std::size_t (b)]);
        }
        const auto J = fluxes (x, k);
        for (int r = 0; r < kReactions; ++r)
        {
            frame.rate[std::size_t (r)] = kappaEff > 0.0 ? float (std::log (k[std::size_t (r)] / kappaEff) / params::kRateSpanLn) : 0.0f;
            frame.flux[std::size_t (r)] = kappaEff > 0.0 ? float (J[std::size_t (r)] / kappaEff) : 0.0f;
        }
        frame.totalMass = float (sum);
        frame.minPopulation = float (mn);
        frame.permanenceFloor = float (minEver);
        const double ox = x[0] - x[2], oy = x[1] - x[3];
        frame.orbitX = float (ox);
        frame.orbitY = float (oy);
        const double ang = std::atan2 (oy, ox);
        if (haveOrbit && ox * ox + oy * oy > 1.0e-6)
        {
            const double d = std::remainder (ang - lastOrbitAngle, 2.0 * std::numbers::pi);
            breath += orbitCoef * (d / (2.0 * std::numbers::pi) * fs / kFrameSamples - breath);
        }
        lastOrbitAngle = ang;
        haveOrbit = true;
        frame.breathRate = float (breath);

        frame.fossilFraction = float (phi);
        frame.glassAge = float (phi < 0.999 ? -smooth[params::ageTime] * std::log (1.0 - phi) : 7.0 * smooth[params::ageTime]);
        frame.holdSeconds = float (holdSec);
        frame.presence = float (presence);
        frame.glassClock = float (presence + (1.0 - presence) * coldClock);
        frame.psi = glass.psi();
        frame.overlapQ = glass.q();
        frame.voiceT60 = float (6.907755278982137 / rho);
        int active = 0;
        for (int i = 0; i < kSpins; ++i)
        {
            frame.spin[std::size_t (i)] = glass.m[std::size_t (i)];
            frame.fossil[std::size_t (i)] = std::clamp (glass.edgeLocal (i) * fossilNorm, -1.0f, 1.0f);
            const float lv = voiceLevel (i);
            frame.voice[std::size_t (i)] = levelUnit (lv);
            active += lv > 1.0e-3f ? 1 : 0;
        }
        frame.activeVoices = float (active);
        for (int a = 0; a < kEdgeTelemetry; ++a)
            frame.edgeX[std::size_t (a)] = a < sample->edgeModes ? float (glass.x[std::size_t (a)] / x0full) : 0.0f;

        const double samples = double (kFrameSamples);
        frame.inputRms = float (std::sqrt (sumIn / samples));
        frame.outputRms = float (std::sqrt (sumOut / samples));
        frame.glassRms = float (std::sqrt (sumGlass / samples));
        frame.glassDb = frame.glassRms > 1.0e-6f ? 20.0f * std::log10 (frame.glassRms) : -120.0f;
        frame.bypassed = bypassTarget() ? 1 : 0;
        if (frameCount++ % kSpectrumEvery == 0)
            computeSpectrum();
        ring->tryPush (frame); // drops if the GUI is not draining: never blocks

        frame.inputPeak = frame.outputPeak = 0.0f;
        sumIn = sumOut = sumGlass = 0.0;
        framePos = 0;
    }

    double fs = 48000.0, tickDt = 32.0 / 48000.0;
    bool prepared = false, hostBypassed = false, organismFrozen = false;
    std::array<float, std::size_t (params::count)> target {};
    std::array<double, std::size_t (params::count)> smooth {}, ctlCoeff {};
    int tickPeriod = 32, tickPos = 0;

    // organism
    std::array<Channel, 2> chans {};
    SvfCoeffs cLow, cMid, cHigh;
    std::array<double, 3> xoverHz { 120.0, 1000.0, 5000.0 };
    State x { 1.0, 1.0, 1.0, 1.0 };
    Rates k { 1.0, 1.0, 1.0, 1.0 };
    double kappa = 1.0, kappaEff = 1.0, hungerS = 0.5, gammaExp = 1.0, minEver = 1.0;
    std::array<double, kSpecies> envFast {}, envSlow {}, contrast {};
    std::array<float, kSpecies> bandPeak {}, gCur {}, gTarget {}, gStep {};
    double fastAtk = 0.3, fastRel = 0.02, slowCoef = 0.002, presCoef = 0.02, tonalCoef = 0.01, tonalPowCoef = 0.005;
    double driveD = 1.0;
    float driveW = 0.0f, driveWTarget = 0.0f;

    // glass
    std::unique_ptr<GlassSample> sample;
    SpinGlass glass;
    double x0full = 1.0, tau = 0.066, coldClock = 0.2, youngT60 = 0.4, fossilT60 = 7.7, tunedCents = 0.0;
    double presenceE = 0.0, presence = 0.0, phi = 0.0, holdSec = 0.0, vSum2 = 0.0, rho = 17.0;
    float fossilNorm = 1.0f;
    float voiceR = 0.9996f, voiceB = 0.0004f;
    alignas (16) std::array<float, kVoices> are {}, aim {}, pre {}, pim {}, rotRe {}, rotIm {}, panL {}, panR {};
    alignas (16) std::array<float, kVoices> sRe {}, sIm {}, barRe {}, barIm {}, tonalPow {}; ///< tonal analysis
    double tonalE = 0.0;
    std::array<double, kVoices> phase {}, omega {}, voiceFreq {};

    // per-sample smoothers
    float mixS = 1.0f, gain = 1.0f, gainT = 1.0f, glassG = 0.5f;
    float mixCoeff = 0.001f, gainCoeff = 0.001f, glassCoeff = 0.001f;
    float zeroFade = 0.0f, bypassMix = 0.0f, fadeStep = 0.001f;

    // telemetry
    MeteringSnapshot* meters = nullptr;
    std::unique_ptr<TelemetryRing> ring;
    EcosystemTelemetryFrame frame {};
    std::uint32_t sequence = 0, framePos = 0, frameCount = 0;
    double sumIn = 0.0, sumOut = 0.0, sumGlass = 0.0;
    double lastOrbitAngle = 0.0, breath = 0.0, orbitCoef = 0.1;
    bool haveOrbit = false;
    dsp::RealFft fft;
    std::vector<float> fftIn, fftRe, fftIm, specBuf, hann;
    int specPos = 0;
    std::array<int, kSpectrumBands> bandLo {}, bandHi {};
};

} // namespace sousa::ecosystem

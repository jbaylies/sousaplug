// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VELVET TORUS DSP -> GUI telemetry payload (T-019).
// Pushed through sousa::LockFreeTelemetryRing<VelvetTelemetryFrame, 32> once per kFrameSamples HOST samples
// (host-block independent): ~188 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
//  * Torus: the 16 trajectory points (theta, u, a) in [0, 1)^3 now, and the last 32 map iterates of trajectory 0
//    (oldest first) for a 3D-projected orbit.
//  * Butterfly: angles[80] = psi / (pi / 2) per rotation, index stage * 16 + pair (0 = straight through, 1 = full
//    Thorp swap, negative = rotation the other way); stageSwap[5] = mean sin^2 psi per stage (energy share crossing).
//  * Taps: tapL/tapR[32] = the effective tap weights w = B^T c (signed, ||w|| = 1). Line j reads the symmetric pair
//    centreMs -+ offsetMs[j] (fixed integers of samples).
//  * Pitch probes at probeHz[k]: the shuffled path's response is H = e^{-i w D} A with A REAL (symmetric taps, real
//    weights). probeAmp[k] = A (signed: a partial's amplitude swells and may pass through zero with a sign flip --
//    pure AM); phaseError = max_k |Im(H e^{i w D})| / |H|, exactly 0 except during a Size crossfade.
//  * spectrum[48]: wet output, 30 Hz .. 16 kHz in log-spaced bands, 0..1 over -96..0 dB (every kSpectrumEvery frames).

#pragma once

#include "velvet_butterfly.h"
#include "velvet_torus_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::velvet
{

inline constexpr std::uint32_t kFrameSamples = 256;
inline constexpr std::uint32_t kSpectrumEvery = 4;
inline constexpr std::size_t kSpectrumBands = 48;
inline constexpr float kSpectrumLoHz = 30.0f;
inline constexpr float kSpectrumHiHz = 16000.0f;
inline constexpr float kSpectrumFloorDb = -96.0f;
inline constexpr std::size_t kTrail = 32;
inline constexpr std::size_t kProbes = 8;
inline constexpr std::array<float, kProbes> kProbeHz { 55.0f, 110.0f, 220.0f, 440.0f, 880.0f, 1760.0f, 3520.0f, 7040.0f };

/// pitchLock values.
inline constexpr float kLockExact = 2.0f; ///< Mix 100 %, Cloud 0, no Size fade: the output is pure AM of the input
inline constexpr float kLockWet = 1.0f;   ///< the wet path is pure AM; mixing it with the (undelayed) dry adds bounded PM
inline constexpr float kLockNone = 0.0f;  ///< Cloud recirculation or a Size crossfade: bounded PM (report, section 3)

struct VelvetTelemetryFrame
{
    std::uint32_t sequence = 0;      ///< monotonically increasing (drop detection)
    float sampleRate = 0.0f;
    float latencySamples = 0.0f;     ///< always 0

    float rate = 0.5f;               ///< smoothed Hz (modulation bandwidth)
    float tickHz = 1.56f;            ///< T^3 map iterations per second
    float depth = 0.5f;              ///< smoothed 0..1
    float diffusion = 0.7f;          ///< smoothed 0..1
    float size = 0.4f;               ///< target 0..1
    float cloud = 0.0f;              ///< smoothed 0..1
    float toneHz = 12000.0f;         ///< smoothed
    float width = 1.0f;              ///< smoothed 0..1.5
    float bassLockHz = 90.0f;        ///< smoothed
    float mix = 0.5f;                ///< target 0..1

    float mapSteps = 0.0f;           ///< T^3 iterations so far (wraps at 2^24 to stay exact in a float)
    float loopGain = 0.0f;           ///< feedback gain g x size-fade margin (< 1 always)
    float rt60 = 0.0f;               ///< predicted Cloud decay (s) from g and the mean loop delay, 0 = no feedback
    float butterflyGain = 1.0f;      ///< max ||B v|| / ||v|| over the frame (<= 1: the passivity meter)
    float spreadLines = 1.0f;        ///< effective number of lines feeding the left output, 1 / sum w^4 (1..32)
    float centreMs = 0.0f;           ///< D: common centre of every symmetric tap pair (the wet's group delay)
    float spanLoMs = 0.0f, spanHiMs = 0.0f; ///< earliest (D - max offset) / latest (D + max offset) tap
    float fading = 0.0f;             ///< 1 while a Size change crossfades between fixed taps
    float phaseError = 0.0f;         ///< max_k |Im(H e^{iwD})| / |H| over the probes: 0 = pure AM, no PM at all
    float pitchLock = 2.0f;          ///< kLockExact / kLockWet / kLockNone
    float wetCorrelation = 1.0f;     ///< L/R correlation of the shuffled path over the frame (-1..1)

    float inputPeak = 0.0f;          ///< linear, max |L|,|R| this frame
    float outputPeak = 0.0f;         ///< linear, post output gain
    float inputRms = 0.0f;           ///< linear, (L^2 + R^2) / 2 mean over the frame
    float outputRms = 0.0f;
    float wetRms = 0.0f;             ///< linear, wet (pre mix / gain)
    float wetDb = -120.0f;
    std::uint8_t bypassed = 0;
    std::uint8_t pad[3] {};

    std::array<float, kTrajectories> torusTheta {}, torusU {}, torusA {};
    std::array<float, kTrail> trailTheta {}, trailU {}, trailA {};
    std::array<float, kRotations> angles {};
    std::array<float, kStages> stageSwap {};
    std::array<float, kLines> tapL {}, tapR {}, offsetMs {};
    std::array<float, kProbes> probeAmp {};
    std::array<float, kSpectrumBands> spectrum {};
};

static_assert (std::is_trivially_copyable_v<VelvetTelemetryFrame>);
static_assert (std::is_standard_layout_v<VelvetTelemetryFrame>);
static_assert (sizeof (VelvetTelemetryFrame) <= 2048, "keep telemetry frames small");

} // namespace sousa::velvet

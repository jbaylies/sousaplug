// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SALEM FRACTALIZER DSP -> GUI telemetry payload (T-017).
// Pushed through sousa::LockFreeTelemetryRing<SalemTelemetryFrame, 64> once per kFrameSamples HOST samples
// (host-block independent): ~188 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
//  * Constellation: the four roots of the reciprocal quartic x^4 - a x^3 + b x^2 - a x + 1 read off the current beta
//    (salem_landmarks.h): beta, 1/beta (real axis) and e^{+-i theta} (unit circle). (a, b) is an integer point --
//    the polynomial is Salem -- exactly at the two Family 153 detents; `salemResidual` measures the distance.
//  * bits: the last 64 sign bits of the left 1-bit encoder at the internal (oversampled) rate, bit 0 = newest.
//  * histogram[32]: where the encoder state y / (c env) sat over the frame, bins over [-1, 1], peak-normalised 0..1.
//    For balanced signs this is the finite-time picture of the Bernoulli convolution nu_{1/beta}.
//  * spectrum[48]: wet output, 30 Hz .. 16 kHz in log-spaced bands (max bin per band), 0..1 over -96..0 dB.
//    Refreshed every kSpectrumEvery frames (2048-point Hann FFT); held in between.
//  * foldCurve[33]: the fold transfer f(u) at u = -1.5 .. 1.5 (step 3/32), divided by 1.5 (identity spans -1..1).

#pragma once

#include "salem_landmarks.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::salem
{

inline constexpr std::uint32_t kFrameSamples = 256;
inline constexpr std::uint32_t kSpectrumEvery = 4;
inline constexpr std::size_t kSpectrumBands = 48;
inline constexpr float kSpectrumLoHz = 30.0f;
inline constexpr float kSpectrumHiHz = 16000.0f;
inline constexpr float kSpectrumFloorDb = -96.0f;
inline constexpr float kVoiceFloorDb = -72.0f;
inline constexpr std::size_t kHistogramBins = 32;
inline constexpr std::size_t kFoldCurvePoints = 33;
inline constexpr float kFoldCurveSpan = 1.5f;

struct SalemTelemetryFrame
{
    std::uint32_t sequence = 0;     ///< monotonically increasing (drop detection)
    float sampleRate = 0.0f;
    float latencySamples = 0.0f;    ///< reported latency (host samples)
    float oversampling = 1.0f;      ///< internal rate / host rate (4, 2 or 1)

    float betaKnob = 1.7220838f;    ///< Beta parameter (target, before the detent magnet)
    float beta = 1.7220838f;        ///< effective beta (after the magnet, smoothed): what the engine plays
    float lambda = 0.5806918f;      ///< 1 / beta: the encoder's Bernoulli-convolution contraction
    float detent = 0.5f;            ///< 0..1
    float crush = 0.7f;             ///< smoothed 0..1
    float fold = 0.4f;              ///< smoothed 0..1
    float foldDepth = 0.0f;         ///< A in sin(pi A u)
    float crystal = 0.5f;           ///< smoothed 0..1
    float rootHz = 220.0f;          ///< smoothed
    float ringMs = 800.0f;          ///< smoothed
    float spread = 0.5f;            ///< smoothed 0..1
    float mix = 1.0f;               ///< target 0..1

    float landmarkIndex = 10.0f;    ///< nearest landmark (salem_landmarks.h kLandmarks index)
    float landmarkBeta = 1.7220838f;
    float landmarkClass = 3.0f;     ///< LandmarkClass: 0 rational, 1 quadratic, 2 Pisot, 3 Salem-4 (Family 153), 4 Salem deg > 4
    float landmarkOffset = 0.0f;    ///< beta - landmarkBeta
    float lock = 1.0f;              ///< 0..1: (1 - |offset| / capture radius)^2, 1 = exactly on the landmark
    float captured = 1.0f;          ///< 1 when the magnet holds beta exactly on the landmark

    float quarticA = 1.0f;          ///< reciprocal quartic coefficients (a integer on/below beta1 and on/above beta2)
    float quarticB = -1.0f;
    float salemResidual = 0.0f;     ///< |a - round a| + |b - round b|
    float cosTheta = -0.65f;
    float theta = 2.28f;            ///< radians, 0..pi
    std::array<float, 4> rootRe {}; ///< beta, 1/beta, cos theta, cos theta
    std::array<float, 4> rootIm {}; ///< 0, 0, +sin theta, -sin theta

    std::array<float, kVoices> voiceHz {};    ///< Root * beta^k, k = -2..2
    std::array<float, kVoices> voiceLevel {}; ///< choir voice RMS (left), 0..1 over -72..0 dBFS

    float bitDensity = 0.5f;        ///< share of +1 bits over the frame (left encoder)
    float dustRms = 0.0f;           ///< RMS of the 1-bit reconstruction error y - x (left, internal rate)
    float dustDb = -120.0f;
    float inputPeak = 0.0f;         ///< linear, max |L|,|R| this frame
    float outputPeak = 0.0f;        ///< linear, post output gain
    float inputRms = 0.0f;          ///< linear, (L^2 + R^2) / 2 mean over the frame
    float outputRms = 0.0f;
    float wetRms = 0.0f;            ///< linear, wet (pre mix / gain)
    float wetDb = -120.0f;          ///< 20 log10 wetRms, floor -120
    std::uint8_t bypassed = 0;
    std::uint8_t pad[7] {};
    std::uint64_t bits = 0;

    std::array<float, kSpectrumBands> spectrum {};
    std::array<float, kHistogramBins> histogram {};
    std::array<float, kFoldCurvePoints> foldCurve {};
};

static_assert (std::is_trivially_copyable_v<SalemTelemetryFrame>);
static_assert (std::is_standard_layout_v<SalemTelemetryFrame>);
static_assert (sizeof (SalemTelemetryFrame) <= 1024, "keep telemetry frames cache-friendly");

} // namespace sousa::salem

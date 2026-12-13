// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// TRIADIC PHANTASM DSP -> GUI telemetry payload (T-013).
// Pushed through sousa::LockFreeTelemetryRing<TriadicTelemetryFrame, 64> once per kFrameSamples HOST samples
// (host-block independent): ~188 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
// Spectra: kBands log-spaced bands from kBandLowHz to kBandHighHz (band b covers
// [lo * (hi/lo)^(b/kBands), lo * (hi/lo)^((b+1)/kBands)) ), from a 1024-point Hann FFT of the latency-aligned dry
// (mid) and the wet (mid, before Mix / Output) every 4 frames. Levels are mapped 0..1 over -96..0 dBFS (band RMS).
// phantomBands = wet energy share per band, wet / (wet + dry), 0..1: where the operator is adding partials that are
// not in the input ("phantom overtones").

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::triadic
{

inline constexpr std::size_t kBands = 32;
inline constexpr float kBandLowHz = 40.0f;
inline constexpr float kBandHighHz = 20000.0f;
inline constexpr float kBandFloorDb = -96.0f;
inline constexpr std::uint32_t kFrameSamples = 256;

struct TriadicTelemetryFrame
{
    std::uint32_t sequence = 0;      ///< monotonically increasing (drop detection)
    float sampleRate = 0.0f;         ///< host rate
    float operatorRate = 0.0f;       ///< host rate x oversampling
    float latencySamples = 0.0f;     ///< reported latency (host samples)
    float windowMs = 0.0f;           ///< one-sided operator window (look-ahead) in ms
    float oversampling = 1.0f;       ///< 2 below 64 kHz, else 1
    float mode = 0.0f;               ///< requested routing 0 Self / 1 Ghost / 2 Imprint
    float effectiveMode = 0.0f;      ///< routing actually heard (Ghost/Imprint fall back to Self without a sidechain)
    float alpha1 = 1.0f;             ///< smoothed slope ratios (alpha1 : alpha2 : alpha3), alpha1 = 1
    float alpha2 = 2.0f;
    float alpha3 = 3.0f;
    float morph = 0.0f;              ///< smoothed 0..1 (0 = 1:2:3, 1 = 1:phi:phi^2)
    float resonance = 0.0f;          ///< smoothed 0..1 (0 = pure trilinear Hilbert D, 1 = resonant companion S)
    float law = 1.0f;                ///< smoothed 1..3 (wet level ~ input level ^ law)
    float lowCutHz = 120.0f;         ///< smoothed
    float mix = 0.0f;                ///< target 0..1
    float width = 1.0f;              ///< smoothed 0..1.5
    float inputPeak = 0.0f;          ///< linear, max |L|,|R| this frame (undelayed input)
    float outputPeak = 0.0f;         ///< linear, post output gain
    float inputRms = 0.0f;           ///< linear, (L^2 + R^2) / 2 mean over the frame
    float outputRms = 0.0f;
    float wetRms = 0.0f;             ///< linear, wet (pre mix / gain) RMS over the frame
    float sidechainRms = 0.0f;       ///< linear, sidechain input RMS over the frame (0 when absent)
    float sidechainPeak = 0.0f;
    float envelopeDb = -120.0f;      ///< main level detector (after Low Cut), dBFS RMS, floor -80
    float sidechainEnvDb = -120.0f;  ///< sidechain level detector, dBFS RMS, floor -50 (gate)
    float normGainDb = 0.0f;         ///< level-normalisation gain applied to the trilinear product, dB
    float triadRatio = 0.5f;         ///< E[S^2] / (E[S^2] + E[D^2]), ~0.5 for noise, -> 1 for aligned (tonal) triads
    float triadResonance = 0.0f;     ///< clamp (2 triadRatio - 1, 0, 1): 0 noise-like .. 1 every triad on a resonance line
    float limiter = 0.0f;            ///< share of operator samples in the wet safety limiter this frame, 0..1
    std::uint8_t bypassed = 0;
    std::uint8_t sidechainConnected = 0; ///< sidechain bus delivered audio this frame
    std::uint8_t sidechainActive = 0;    ///< latched: a sidechain signal has been seen since prepare (cross modes use it)
    std::uint8_t sidechainFallback = 0;  ///< a cross mode is selected but no sidechain has been seen: running as Self
    std::array<float, kBands> inputBands {};   ///< dry (aligned) band level, 0..1 over -96..0 dBFS
    std::array<float, kBands> wetBands {};     ///< wet band level, 0..1 over -96..0 dBFS
    std::array<float, kBands> phantomBands {}; ///< wet / (wet + dry) energy share per band, 0..1
};

static_assert (std::is_trivially_copyable_v<TriadicTelemetryFrame>);
static_assert (std::is_standard_layout_v<TriadicTelemetryFrame>);
static_assert (sizeof (TriadicTelemetryFrame) <= 1024, "keep telemetry frames cache-friendly");

} // namespace sousa::triadic

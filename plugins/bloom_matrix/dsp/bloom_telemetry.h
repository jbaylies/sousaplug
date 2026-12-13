// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX DSP -> GUI telemetry payload (T-015).
// Pushed through sousa::LockFreeTelemetryRing<BloomTelemetryFrame, 64> once per kFrameSamples HOST samples
// (host-block independent): ~188 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
// Node energies: mean square of each delay line's output over the frame (sampled every 4th sample), mapped 0..1 over
// -96..0 dBFS. coreEnergy[32] are the Ramanujan core nodes in graph order (vertex i ~ i+-1, i+-4), swellEnergy[16]
// are S0 (0..7) then S1 (8..15).
// bloomCurve[48]: the energy model's predicted wet envelope for the CURRENT settings over 0 .. 1.2 s (point k at
// t = 1.2 k / 47 s), dB re its maximum mapped -48..0 -> 0..1. crestMs marks its crest.

#pragma once

#include "bloom_model.h"
#include "bloom_topology.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::bloom
{

inline constexpr std::uint32_t kFrameSamples = 256;
inline constexpr float kEnergyFloorDb = -96.0f;
inline constexpr std::size_t kCurvePoints = std::size_t (BloomModel::kCurvePoints);

struct BloomTelemetryFrame
{
    std::uint32_t sequence = 0;    ///< monotonically increasing (drop detection)
    float sampleRate = 0.0f;
    float bloom = 0.0f;            ///< smoothed 0..1 (input share routed through the swell shear)
    float swellMs = 200.0f;        ///< target crest time (parameter)
    float decayS = 4.0f;           ///< smoothed RT60 of the core
    float damping = 0.0f;          ///< smoothed 0..1
    float predelayMs = 0.0f;       ///< smoothed
    float lowCutHz = 80.0f;        ///< smoothed
    float mix = 0.0f;              ///< target 0..1
    float width = 1.0f;            ///< smoothed 0..1.5
    float swellRtS = 0.5f;         ///< swell-stage RT60 chosen for the Swell target (s)
    float crestMs = 0.0f;          ///< predicted crest of the wet envelope for the current Bloom (0 = no swell)
    float swellCrestMs = 0.0f;     ///< predicted crest of the swell path alone (what Swell asks for, after clamping)
    float swellDepthDb = 0.0f;     ///< predicted crest over the level 20 ms after the first sound, dB
    float numericalRadius = 0.0f;  ///< w(A) of the per-pass loop matrix (DC), precomputed table
    float matrixNorm = 0.0f;       ///< ||A||_2 of the same matrix
    float transientGainDb = 0.0f;  ///< 20 log10 max_k ||A^k||: non-normal transient growth of the per-pass loop
    float loopGain = 0.0f;         ///< largest per-pass gain of any stage, < 1 (the guarantee's margin)
    float guaranteeDb = 0.0f;      ///< proven worst-case core-state gain over the injected energy (certificate), dB
    float swellShare = 0.0f;       ///< share of the tank output energy still in the swell stages, 0..1 ("inhale")
    float inputPeak = 0.0f;        ///< linear, max |L|,|R| this frame
    float outputPeak = 0.0f;       ///< linear, post output gain
    float inputRms = 0.0f;         ///< linear, (L^2 + R^2) / 2 mean over the frame
    float outputRms = 0.0f;
    float wetRms = 0.0f;           ///< linear, wet (pre mix / gain) RMS over the frame
    float wetDb = -120.0f;         ///< 20 log10 wetRms, floor -120
    std::uint8_t bypassed = 0;
    std::uint8_t pad[3] {};
    std::array<float, kCoreLines> coreEnergy {};   ///< 0..1 over -96..0 dBFS
    std::array<float, kSwellLines> swellEnergy {}; ///< 0..1 over -96..0 dBFS
    std::array<float, kCurvePoints> bloomCurve {}; ///< predicted envelope, 0..1
};

static_assert (std::is_trivially_copyable_v<BloomTelemetryFrame>);
static_assert (std::is_standard_layout_v<BloomTelemetryFrame>);
static_assert (sizeof (BloomTelemetryFrame) <= 1024, "keep telemetry frames cache-friendly");

} // namespace sousa::bloom

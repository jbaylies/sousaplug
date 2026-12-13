// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// DIMENSIONAL SHATTER DSP -> GUI telemetry payload (T-011).
// Pushed through sousa::LockFreeTelemetryRing<ShatterTelemetryFrame, 64> once per kFrameSamples HOST samples
// (host-block independent): ~188 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
// Node layout (both views of the same 144 nodes; index n = x + 6 y + 36 z):
//   3D box   x, y in 0..5, z in 0..3                 (z = stacking layer)
//   2D sheet i = x + 6 (q & 1), j = y + 6 (q >> 1),  q = z ^ (z >> 1)   (the sheet folded twice, Gray order)
// The GUI morphs each node between its sheet position (i, j) and its box position (x, y, z) with
// `dimension - 2` (0 = sheet, 1 = box).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::shatter
{

inline constexpr std::size_t kTelemetryNodes = 144;
inline constexpr std::uint32_t kFrameSamples = 256;

struct ShatterTelemetryFrame
{
    std::uint32_t sequence = 0;      ///< monotonically increasing (drop detection)
    float sampleRate = 0.0f;         ///< host rate
    float meshRate = 0.0f;           ///< mesh clock (48 kHz / Size)
    float dimension = 2.0f;          ///< smoothed, as heard: 2.00..3.00
    float disorder = 0.0f;           ///< smoothed, 0..1
    float decaySeconds = 0.0f;       ///< smoothed RT60
    float size = 1.0f;               ///< smoothed, 0.5..2.0
    float damp = 0.0f;               ///< smoothed, 0..1
    float mix = 0.0f;                ///< smoothed, 0..1
    float inputPeak = 0.0f;          ///< linear, max |L|,|R| this frame
    float outputPeak = 0.0f;         ///< linear, post output gain
    float inputRms = 0.0f;           ///< linear, (L^2 + R^2) / 2 mean over the frame
    float outputRms = 0.0f;
    float wetRms = 0.0f;             ///< linear, wet (pre mix / gain) RMS over the frame
    float participation = 0.0f;      ///< spatial participation ratio of node energy, 1/144 .. 1 (1 = spread evenly)
    float localization = 0.0f;       ///< 1 - (participation * 144 - 1) / 143: 0 = fully spread .. 1 = one node
    float activeNodes = 0.0f;        ///< participation * 144 (effective number of ringing nodes)
    float meshEnergyDb = -120.0f;    ///< 10 log10 of the smoothed mean node pressure^2 (floor -120)
    float centroidI = 5.5f;          ///< energy centroid on the sheet, 0..11
    float centroidJ = 5.5f;
    float centroidZ = 1.5f;          ///< energy centroid across box layers, 0..3
    float stereoBalance = 0.0f;      ///< wet energy balance, -1 = all L .. +1 = all R
    std::uint8_t bypassed = 0;
    std::uint8_t reserved[3] {};
    std::array<float, kTelemetryNodes> nodeLevel {}; ///< smoothed node RMS normalised to the loudest node: 0..1
};

static_assert (std::is_trivially_copyable_v<ShatterTelemetryFrame>);
static_assert (std::is_standard_layout_v<ShatterTelemetryFrame>);
static_assert (sizeof (ShatterTelemetryFrame) <= 1024, "keep telemetry frames cache-friendly");

} // namespace sousa::shatter

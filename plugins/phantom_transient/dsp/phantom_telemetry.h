// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT DSP -> GUI telemetry payload (T-007 proposal; lock with the contract ADR).
// Pushed through sousa::LockFreeTelemetryRing<PhantomTelemetryFrame, 64> once per kFrameSamples audio samples
// (host-block independent): ~188 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
// Static per-kernel data (group-delay / magnitude curves) is NOT streamed here: it is computed with the kernel
// on the design thread (phantom::analyseKernel -> KernelResponse) and published by the processor next to the
// kernel. `kernelGeneration` tells the GUI when to re-read it.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::phantom
{

inline constexpr std::size_t kTracePoints = 32;
inline constexpr std::uint32_t kFrameSamples = 256; // trace decimation = 8 samples per point

struct PhantomTelemetryFrame
{
    std::uint32_t sequence = 0;          ///< monotonically increasing (drop detection)
    std::uint32_t kernelGeneration = 0;  ///< id of the kernel that is (fading) in; GUI refreshes curves on change
    float sampleRate = 0.0f;
    float smearMs = 0.0f;                ///< active kernel length in ms (after Littlewood snapping)
    float fade = 1.0f;                   ///< 0..1 progress of the current kernel crossfade (1 = settled)
    float inputPeak = 0.0f;              ///< linear, max |L|,|R| this frame
    float outputPeak = 0.0f;             ///< linear, post output gain
    float inputRms = 0.0f;               ///< linear, (L^2 + R^2)/2 mean over the frame
    float outputRms = 0.0f;
    float peakReductionDb = 0.0f;        ///< 20 log10(inPeak / outPeak) over a 50 ms sliding max, gain-compensated
    std::uint8_t shape = 0;              ///< phantom::Shape
    std::uint8_t stereo = 0;             ///< 0 = Linked, 1 = M/S Wide
    std::uint8_t bypassed = 0;
    std::uint8_t reserved = 0;
    std::array<float, kTracePoints> inMin {};   ///< input (mid) min per 8-sample bucket
    std::array<float, kTracePoints> inMax {};
    std::array<float, kTracePoints> outMin {};  ///< output (mid) min per bucket, pre output gain
    std::array<float, kTracePoints> outMax {};
};

static_assert (std::is_trivially_copyable_v<PhantomTelemetryFrame>);
static_assert (std::is_standard_layout_v<PhantomTelemetryFrame>);
static_assert (sizeof (PhantomTelemetryFrame) <= 640, "keep telemetry frames cache-friendly");

} // namespace sousa::phantom

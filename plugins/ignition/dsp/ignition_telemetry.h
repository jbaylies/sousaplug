// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION DSP -> GUI telemetry payload. Layout LOCKED by ADR-006 (520 bytes); T-002 only refined the
// VoiceState comments. Produced by IgnitionVoiceBank (ignition_voice_bank.h).
// Pushed through sousa::LockFreeTelemetryRing<IgnitionTelemetryFrame, 64> once per
// kFrameSamples audio samples (host-block independent), i.e. ~188 frames/s at 48 kHz,
// ~375 frames/s at 96 kHz. The GUI drains all pending frames each 60 fps paint.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::ignition
{

inline constexpr std::size_t kMaxVoices = 24;
inline constexpr std::size_t kTracePoints = 32;
inline constexpr std::uint32_t kFrameSamples = 256; // trace decimation = kFrameSamples / kTracePoints = 8

enum class VoiceState : std::uint8_t
{
    Silent = 0,     ///< frame-max radius below -120 dB re r2 (state snapped to zero)
    Resonating = 1, ///< 0 < radius < r1: linear-ish resonance, will decay
    Igniting = 2,   ///< r1 <= radius < 0.9 r_out: crossed the separatrix, growing
    Latched = 3,    ///< radius >= 0.9 r_out: on the singing cycle. r_out = r2 at Quench 0 and shrinks to
                    ///< sqrt((1 + rho^2)/2) r2 at the saddle node (T-002 report §2.4)
    Quenching = 4,  ///< quench beyond the saddle node (no singing cycle exists) and radius still > r1
};

/// One telemetry frame. All radii/coordinates normalised so that r2 (singing orbit) == 1.
/// Decimated (x, y) samples always lie on the true orbit, so the phase portrait is not
/// distorted by decimation, only the trail ordering is stroboscopic for high f0.
struct IgnitionTelemetryFrame
{
    std::uint32_t sequence = 0;        ///< monotonically increasing frame counter (drop detection)
    float sampleRate = 0.0f;
    float rho = 0.5f;                  ///< r1 / r2 (ignition ring radius in normalised units)
    float quench = 0.0f;               ///< 0..1 quench amount (post-smoothing)
    float quenchSaddleNode = 0.5f;     ///< quench value at which r1, r2 annihilate (draw marker)
    float inputPeak = 0.0f;            ///< linear, this frame
    float outputPeak = 0.0f;           ///< linear, this frame
    std::uint8_t mode = 0;             ///< 0 = Single, 1 = Chord
    std::uint8_t numVoices = 1;        ///< active voices (1..24)
    std::uint8_t focusVoice = 0;       ///< voice whose trace is in traceX/traceY
    std::uint8_t reserved = 0;
    std::uint32_t latchedMask = 0;     ///< bit v set: voice v Latched at frame end
    std::uint32_t aboveThresholdMask = 0; ///< bit v set: radius >= r1 at frame end
    std::uint32_t ignitionEventMask = 0;  ///< bit v set: upward crossing of r1 during frame
    std::uint32_t releaseEventMask = 0;   ///< bit v set: downward crossing of r1 during frame
    std::array<float, kTracePoints> traceX {};   ///< focus voice x, every 8th sample
    std::array<float, kTracePoints> traceY {};   ///< focus voice y, every 8th sample
    std::array<float, kMaxVoices> voiceRadius {}; ///< max radius over frame, per voice
    std::array<float, kMaxVoices> voiceFreqHz {}; ///< current (smoothed) tuning, per voice
    std::array<VoiceState, kMaxVoices> voiceState {};
};

static_assert (std::is_trivially_copyable_v<IgnitionTelemetryFrame>);
static_assert (std::is_standard_layout_v<IgnitionTelemetryFrame>);
static_assert (sizeof (IgnitionTelemetryFrame) <= 640, "keep telemetry frames cache-friendly");

} // namespace sousa::ignition

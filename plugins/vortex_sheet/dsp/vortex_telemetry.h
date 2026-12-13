// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VORTEX SHEET DSP -> GUI telemetry payload (T-021).
// Pushed through sousa::LockFreeTelemetryRing<VortexTelemetryFrame, 32> once per kFrameSamples HOST samples
// (host-block independent): 187.5 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
// Geometry: site index i = y * 10 + x (x = column = stereo position, left to right; y = row, top to bottom; the Spin
// drive acts on row y = 0). Plaquette index p = py * 9 + px, centred at (px + 0.5, py + 0.5) between four sites.
//
//  * theta[100]  raw rotor angles / 2 pi in [0, 1) (the live lattice: jittery when hot)
//  * field[100]  angle of the time-smoothed phasor field M_x (what the readout steers by) / 2 pi in [0, 1);
//    coherence[100] = |M_x| in [0, 1] (1 = the rotor holds its direction; small = thermally spinning)
//  * vortex[81]  exact plaquette winding of the raw lattice: +1 vortex, -1 antivortex, 0;
//    vortexFree[81] = 1 where that vortex has no opposite charge in the 8 surrounding plaquettes (unbound)
//  * pickups (kPickups = 6: 0-2 feed the left output, 3-5 the right; fixed sites kPickupX / kPickupY):
//    pickupAngle = steering direction / 2 pi, pickupHorizon = Lipschitz horizon a (lattice units), pickupGradient =
//    |grad theta| of the smoothed field there (rad / site), pickupClamp = a / aMax in (0, 1] (< 1: the Family 083
//    clamp a = a* / (|grad| + eps) is active, e.g. next to a vortex core), pickupSpin = steering angular velocity
//    (rad / s, signed: + sweeps the perpendicular notch DOWN, - sweeps it UP; a rip is |turn| > pi within ~150 ms)
//  * spectrum[48]: wet output, 30 Hz .. 16 kHz in log-spaced bands, 0..1 over -96..0 dB (every kSpectrumEvery frames).

#pragma once

#include "vortex_lattice.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::vortex
{

inline constexpr std::uint32_t kFrameSamples = 256;
inline constexpr std::uint32_t kSpectrumEvery = 4;
inline constexpr std::size_t kSpectrumBands = 48;
inline constexpr float kSpectrumLoHz = 30.0f;
inline constexpr float kSpectrumHiHz = 16000.0f;
inline constexpr float kSpectrumFloorDb = -96.0f;

inline constexpr int kPickups = 6;
inline constexpr int kPickupsPerSide = 3;
inline constexpr std::array<int, kPickups> kPickupX { 2, 1, 3, 7, 8, 6 };
inline constexpr std::array<int, kPickups> kPickupY { 3, 5, 7, 3, 5, 7 };

struct VortexTelemetryFrame
{
    std::uint32_t sequence = 0;      ///< monotonically increasing (drop detection)
    float sampleRate = 0.0f;
    float latencySamples = 0.0f;     ///< 1.5 ms (72 samples at 48 kHz)

    float heat = 0.35f;              ///< smoothed travel 0..1
    float temperature = 0.0f;        ///< T in J units
    float tOverTc = 0.0f;            ///< T / Tc (1 = BKT temperature, Tc = 0.8929 J)
    float flowHz = 0.4f;             ///< smoothed Flow
    float latticeRate = 0.0f;        ///< lattice time units per second (Flow x 2 pi / 0.15)
    float spin = 0.3f;               ///< smoothed -1..1
    float horizonMax = 3.0f;         ///< aMax (lattice units) from Horizon
    float lipschitz = 1.0f;          ///< a* (the clamp constant)
    float sizeMs = 0.6f;             ///< smoothed: tap span at a = 4
    float toneHz = 900.0f;           ///< smoothed allpass break frequency
    float resonance = 0.25f;         ///< smoothed 0..1
    float width = 1.0f;              ///< smoothed 0..1.5
    float mix = 0.5f;                ///< target 0..1

    float vortices = 0.0f;           ///< +1 plaquettes now
    float antivortices = 0.0f;       ///< -1 plaquettes now
    float freeVortices = 0.0f;       ///< of either sign, unbound (vortexFree)
    float vortexDensity = 0.0f;      ///< (vortices + antivortices) / 81, smoothed over ~0.1 s
    float bondOrder = 1.0f;          ///< <cos(theta_x - theta_y)> over the 180 bonds (1 = perfectly aligned)
    float magnetisation = 1.0f;      ///< |sum e^{i theta}| / 100
    float slipTurns = 0.0f;          ///< (top-row phase - bottom-row phase) / 2 pi since reset: each +-1 = a phase slip
    float ripRate = 0.0f;            ///< topological rips per second (~2 s window), all six pickups
    float ripsNow = 0.0f;            ///< rips detected in this frame (flash a pickup ring)
    float clampActive = 0.0f;        ///< fraction of pickups whose horizon is clamped below aMax
    float tapSpeed = 0.0f;           ///< max |d delay / dt| of any tap this frame (samples per sample = relative pitch)
    float wetGainMax = 0.0f;         ///< max over 5 ms windows of wet RMS / input RMS this frame (L2 gain meter)
    float wetCorrelation = 1.0f;     ///< L/R correlation of the wet (-1..1, ~0.3 s window): cold ~1, torn stereo field low

    float inputPeak = 0.0f;          ///< linear, max |L|,|R| this frame
    float outputPeak = 0.0f;         ///< linear, post output gain
    float inputRms = 0.0f;           ///< linear, (L^2 + R^2) / 2 mean over the frame
    float outputRms = 0.0f;
    float wetRms = 0.0f;             ///< linear, wet (pre mix / gain)
    float wetDb = -120.0f;
    std::uint8_t bypassed = 0;
    std::uint8_t pad[3] {};

    std::array<float, kSites> theta {}, field {}, coherence {};
    std::array<float, kPlaquettes> vortex {}, vortexFree {};
    std::array<float, kPickups> pickupAngle {}, pickupHorizon {}, pickupGradient {}, pickupClamp {}, pickupSpin {};
    std::array<float, kSpectrumBands> spectrum {};
};

static_assert (std::is_trivially_copyable_v<VortexTelemetryFrame>);
static_assert (std::is_standard_layout_v<VortexTelemetryFrame>);
static_assert (sizeof (VortexTelemetryFrame) <= 2560, "keep telemetry frames small");

} // namespace sousa::vortex

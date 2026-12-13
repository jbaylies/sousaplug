// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ECOSYSTEM GLASS DSP -> GUI telemetry payload (T-023).
// Pushed through sousa::LockFreeTelemetryRing<EcosystemTelemetryFrame, 32> once per kFrameSamples HOST samples
// (host-block independent): 187.5 frames/s at 48 kHz. The GUI drains all pending frames each paint.
//
// Organism (index 0..3 = Sub, Low-Mid, Presence, Air; reaction r goes complex r -> complex r + 1, see
// ecosystem_network.h):
//  * population[4]  x_i (balanced state = 1, sum = 4 exactly); gainDb[4] = Depth x log2(x_i) (the band VCA)
//  * bandLevel[4]   band input level, 0..1 over -72..0 dBFS; contrast[4] = transient contrast in [-1, 1]
//    (+ = the band is louder than its recent average)
//  * rate[4]        ln(k_r / kappa_eff) / L in [-1, 1], L = params::kRateSpanLn (the envelope-driven rate of reaction r,
//                   which is owned by band r; +1 = the top of the rate box)
//  * flux[4]        J_r / kappa_eff (1 = the balanced flux; the arrows of the reaction cycle)
//  * orbitX/orbitY  (x0 - x2, x1 - x3): the organism's position in the plane of the breathing spiral (0, 0 = balanced)
//
// Glass (site i = row * 8 + col; voice i = spin i = chromatic note A1 + i semitones):
//  * spin[64]       soft spins m_i in (-1, 1)
//  * fossil[64]     edge (critical-window) part of m_i, normalised so the fully aged hold reads ~1 at its largest site
//  * voice[64]      voice level, 0..1 over -72..0 dBFS
//  * edgeX[8]       critical coordinates x_a = N^(-1/3) <u_a, m> / x0Full (slowest mode first; 0 beyond edgeModes)
//  * fossilFraction phi = x_0 / x0Full in [0, 1] (the hold-age readout); glassAge = -AgeTime ln(1 - phi) (the hold
//    length that would produce phi, seconds); holdSeconds = how long sound has been present without a gap
//  * spectrum[48]   output, 30 Hz .. 16 kHz log bands, 0..1 over -96..0 dB (every kSpectrumEvery frames)

#pragma once

#include "ecosystem_glass.h"
#include "ecosystem_network.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace sousa::ecosystem
{

inline constexpr std::uint32_t kFrameSamples = 256;
inline constexpr std::uint32_t kSpectrumEvery = 4;
inline constexpr std::size_t kSpectrumBands = 48;
inline constexpr float kSpectrumLoHz = 30.0f;
inline constexpr float kSpectrumHiHz = 16000.0f;
inline constexpr float kSpectrumFloorDb = -96.0f;
inline constexpr float kLevelFloorDb = -72.0f;
inline constexpr int kEdgeTelemetry = 8;

struct EcosystemTelemetryFrame
{
    std::uint32_t sequence = 0;      ///< monotonically increasing (drop detection)
    float sampleRate = 0.0f;
    float latencySamples = 0.0f;     ///< always 0

    // smoothed controls
    float metabolismHz = 1.0f;       ///< breathing frequency of the balanced organism
    float kappa = 0.0f;              ///< base mass-action rate (1/s)
    float kappaEff = 0.0f;           ///< kappa x hibernation
    float hibernation = 1.0f;        ///< kappaEff / kappa = 1 - 0.5 phi (a frozen glass slows the organism)
    float hunger = 0.5f;             ///< -1..1
    float depthDb = 6.0f;            ///< dB per doubling of a population
    float drive = 0.0f;              ///< 0..1
    float xoverLowHz = 120.0f, xoverMidHz = 1000.0f, xoverHighHz = 5000.0f;
    float glass = 0.4f;              ///< 0..1
    float ageTime = 1.0f;            ///< seconds (critical clock of the slowest mode)
    float freeze = 0.6f;             ///< 0..1
    float fossilT60 = 7.7f;          ///< seconds (voice T60 of a fully aged glass)
    float youngT60 = 0.4f;           ///< seconds (voice T60 of a fresh glass) = Decay
    float tuneCents = 0.0f;
    float mix = 1.0f;                ///< target 0..1

    // organism
    float totalMass = 4.0f;          ///< sum x_i (conserved: 4)
    float minPopulation = 1.0f;      ///< min_i x_i at the end of the frame
    float permanenceFloor = 1.0f;    ///< running min of min_i x_i since reset (the measured eps)
    float orbitX = 0.0f, orbitY = 0.0f;
    float breathRate = 0.0f;         ///< orbit angular velocity / 2 pi (Hz, signed)

    // glass
    float fossilFraction = 0.0f;     ///< phi
    float glassAge = 0.0f;           ///< s
    float holdSeconds = 0.0f;        ///< s
    float presence = 0.0f;           ///< 0..1 (field / Hmax)
    float glassClock = 1.0f;         ///< clock factor: 1 while sound is present, Freeze-slowed when silent
    float psi = 0.0f;                ///< sum over the edge window of x_a^2 (raw, critical units)
    float overlapQ = 0.0f;           ///< |m|^2 / N
    float voiceT60 = 0.4f;           ///< current voice T60 (seconds)
    float activeVoices = 0.0f;       ///< voices above -60 dBFS

    // meters
    float inputPeak = 0.0f;          ///< linear, max |L|,|R| this frame
    float outputPeak = 0.0f;         ///< linear, post output gain
    float inputRms = 0.0f;           ///< linear, (L^2 + R^2) / 2 mean over the frame
    float outputRms = 0.0f;
    float glassRms = 0.0f;           ///< linear, glass voices (post Glass level, pre mix)
    float glassDb = -120.0f;
    std::uint8_t bypassed = 0;
    std::uint8_t pad[3] {};

    std::array<float, kSpecies> population {}, gainDb {}, bandLevel {}, contrast {};
    std::array<float, kReactions> rate {}, flux {};
    std::array<float, kSpins> spin {}, fossil {}, voice {};
    std::array<float, kEdgeTelemetry> edgeX {};
    std::array<float, kSpectrumBands> spectrum {};
};

static_assert (std::is_trivially_copyable_v<EcosystemTelemetryFrame>);
static_assert (std::is_standard_layout_v<EcosystemTelemetryFrame>);
static_assert (sizeof (EcosystemTelemetryFrame) <= 2560, "keep telemetry frames small");

} // namespace sousa::ecosystem

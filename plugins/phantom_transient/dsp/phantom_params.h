// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT parameter contract — T-007 PROPOSAL (not yet locked; see report §7 for the open product
// decisions). Same conventions as ignition_params.h: display values (ms, Hz, dB, choice indices, 0/1),
// HostID == Index + 1, never renumber once locked.
//
// Deliberately absent: a dry/wet Mix. Mixing a dispersed signal with its dry copy is a comb filter
// (measured: Mix 50% has nulls deeper than -90 dB; 25%/75% ±6 dB). See report §4.3.

#pragma once

#include "phantom_kernels.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace sousa::phantom::params
{

enum Index : int
{
    shape = 0,
    smearMs,
    focusHz,
    stereo,
    outputDb,
    bypass,
    count
};

enum class Format : std::uint8_t
{
    choice,
    ms,      ///< one decimal, "ms"
    hz,      ///< whole Hz
    db,      ///< tenths, "dB"
    toggle
};

struct Spec
{
    std::uint32_t hostId;
    const char* id;
    const char* name;
    float minValue, maxValue, defaultValue;
    float interval;    ///< 0 = continuous
    float skewCentre;  ///< 0 = linear; else value at mid travel
    Format format;
    const char* const* choices;
    int numChoices;
    float smoothingMs; ///< 0 = applied via kernel crossfade (see kKernelFadeMs) / instantly
};

inline constexpr const char* kShapeChoices[] = { "Fall", "Rise", "Scatter", "Littlewood" };
inline constexpr const char* kStereoChoices[] = { "Linked", "M/S Wide" };

/// Every kernel-affecting change (shape, smear, focus, stereo) is applied by designing a new kernel off the
/// audio thread and crossfading to it over this time (equal-gain). Bypass uses the same fade.
inline constexpr float kKernelFadeMs = 30.0f;

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id           name       min     max      default interval skewCentre format           choices         n  smoothingMs
    {  1, "shape",     "Shape",       0.0f,   3.0f,    0.0f,   1.0f, 0.0f,      Format::choice, kShapeChoices,  4, 0.0f },
    {  2, "smear_ms",  "Smear",       1.0f,   40.0f,   5.0f,   0.0f, 6.3246f,   Format::ms,     nullptr,        0, 0.0f },
    {  3, "focus_hz",  "Focus",       20.0f,  1000.0f, 80.0f,  0.0f, 141.42f,   Format::hz,     nullptr,        0, 0.0f },
    {  4, "stereo",    "Stereo",      0.0f,   1.0f,    0.0f,   1.0f, 0.0f,      Format::choice, kStereoChoices, 2, 0.0f },
    {  5, "output_db", "Output",      -24.0f, 12.0f,   0.0f,   0.0f, 0.0f,      Format::db,     nullptr,        0, 20.0f },
    {  6, "bypass",    "Bypass",      0.0f,   1.0f,    0.0f,   1.0f, 0.0f,      Format::toggle, nullptr,        0, 0.0f },
} };
// clang-format on

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Clamp + snap a value as the parameter stores it.
inline float legalise (int index, float v) noexcept
{
    const auto& s = spec (index);
    if (! std::isfinite (v))
        return s.defaultValue;
    if (s.interval > 0.0f)
        v = s.minValue + s.interval * std::floor ((v - s.minValue) / s.interval + 0.5f);
    return v < s.minValue ? s.minValue : (v > s.maxValue ? s.maxValue : v);
}

/// Smear changes are quantised before a kernel is (re)designed so that slow automation does not trigger a
/// crossfade on every block: 1/24-octave steps (~2.9 %) between 1 and 40 ms (128 distinct kernels).
inline float quantiseSmearMs (float ms) noexcept
{
    const float steps = std::round (24.0f * std::log2 (legalise (smearMs, ms)));
    return legalise (smearMs, std::exp2 (steps / 24.0f));
}

/// Focus is quantised to 1/12 octave for the same reason.
inline float quantiseFocusHz (float hz) noexcept
{
    const float steps = std::round (12.0f * std::log2 (legalise (focusHz, hz)));
    return legalise (focusHz, std::exp2 (steps / 12.0f));
}

} // namespace sousa::phantom::params

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT parameter contract — LOCKED by ADR-008 (docs/DECISIONS.md). Same conventions as
// ignition_params.h: display values (ms, Hz, dB, choice indices, 0/1), HostID == Index + 1, string IDs are
// permanent (saved state is restored by ID). Never renumber, never rename an ID.
//
// Deliberately absent: a dry/wet Mix. Mixing a dispersed signal with its dry copy is a comb filter
// (measured: Mix 50% has nulls deeper than -84 dB; 25%/75% ±6 dB). No post-clipper either (T-007 §4.3).
//
// Shape 3 is shown to hosts and the UI as "Littlewood Grain": the ±1 binary kernels carry 10-17 dB of
// magnitude ripple by mathematical necessity, so it is labelled as a coloured character mode (ADR-008 §2).

#pragma once

#include "phantom_kernels.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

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

enum class Unit : std::uint8_t
{
    generic,
    milliseconds,
    hertz,
    decibels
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
    Unit unit;
    const char* const* choices;
    int numChoices;
    float smoothingMs; ///< 0 = applied via kernel crossfade (see kKernelFadeMs) / instantly
};

inline constexpr const char* kShapeChoices[] = { "Fall", "Rise", "Scatter", "Littlewood Grain" };
inline constexpr const char* kStereoChoices[] = { "Linked", "M/S Wide" };

/// Every kernel-affecting change (shape, smear, focus, stereo) is applied by designing a new kernel off the
/// audio thread and crossfading to it over this time (equal-gain). Bypass uses the same fade.
inline constexpr float kKernelFadeMs = 30.0f;

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id           name       min     max      default interval skewCentre format          unit                 choices         n  smoothingMs
    {  1, "shape",     "Shape",       0.0f,   3.0f,    0.0f,   1.0f, 0.0f,      Format::choice, Unit::generic,       kShapeChoices,  4, 0.0f },
    {  2, "smear_ms",  "Smear",       1.0f,   40.0f,   5.0f,   0.0f, 6.3246f,   Format::ms,     Unit::milliseconds,  nullptr,        0, 0.0f },
    {  3, "focus_hz",  "Focus",       20.0f,  1000.0f, 80.0f,  0.0f, 141.42f,   Format::hz,     Unit::hertz,         nullptr,        0, 0.0f },
    {  4, "stereo",    "Stereo",      0.0f,   1.0f,    0.0f,   1.0f, 0.0f,      Format::choice, Unit::generic,       kStereoChoices, 2, 0.0f },
    {  5, "output_db", "Output",      -24.0f, 12.0f,   0.0f,   0.0f, 0.0f,      Format::db,     Unit::decibels,      nullptr,        0, 20.0f },
    {  6, "bypass",    "Bypass",      0.0f,   1.0f,    0.0f,   1.0f, 0.0f,      Format::toggle, Unit::generic,       nullptr,        0, 0.0f },
} };
// clang-format on

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew`
/// convention: normalised = proportion^skew). Smear: 0.3481 (6.32 ms = geometric mean of 1 and 40 ms).
/// Focus: 0.3319 (141.4 Hz = geometric mean of 20 Hz and 1 kHz). 1 when linear.
inline double skewFactor (const Spec& s) noexcept
{
    if (s.skewCentre <= s.minValue || s.skewCentre >= s.maxValue)
        return 1.0;
    return std::log (0.5) / std::log ((double (s.skewCentre) - s.minValue) / (double (s.maxValue) - s.minValue));
}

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

inline int toInt (float v) noexcept { return int (std::lround (v)); }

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

//==============================================================================
// Display text (host + YUI `edit()`).

inline std::string formatValue (int index, float v)
{
    const auto& s = spec (index);
    char buf[64];
    switch (s.format)
    {
        case Format::choice:
        {
            const int i = toInt (legalise (index, v));
            return (i >= 0 && i < s.numChoices) ? std::string (s.choices[i]) : std::to_string (i);
        }
        case Format::ms:
            std::snprintf (buf, sizeof (buf), "%.1f ms", double (v));
            break;
        case Format::hz:
            std::snprintf (buf, sizeof (buf), "%.0f Hz", double (v));
            break;
        case Format::db:
            std::snprintf (buf, sizeof (buf), "%.1f dB", double (v));
            break;
        case Format::toggle:
            return v >= 0.5f ? "On" : "Off";
    }
    return buf;
}

namespace detail
{
    inline bool equalsIgnoreCase (std::string_view a, std::string_view b) noexcept
    {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            auto lc = [] (char c) { return (c >= 'A' && c <= 'Z') ? char (c - 'A' + 'a') : c; };
            if (lc (a[i]) != lc (b[i]))
                return false;
        }
        return true;
    }

    inline std::string_view trim (std::string_view t) noexcept
    {
        while (! t.empty() && (t.front() == ' ' || t.front() == '\t'))
            t.remove_prefix (1);
        while (! t.empty() && (t.back() == ' ' || t.back() == '\t'))
            t.remove_suffix (1);
        return t;
    }
} // namespace detail

/// Parses typed text ("12", "12 ms", "0.2k", "-6 dB", "Scatter", "Littlewood", "Grain", "M/S", "Wide", "on").
/// Returns false if no value can be read; `out` is the legalised value otherwise.
inline bool parseValue (int index, std::string_view text, float& out)
{
    const auto& s = spec (index);
    text = detail::trim (text);
    if (text.empty())
        return false;

    if (s.format == Format::choice)
    {
        for (int i = 0; i < s.numChoices; ++i)
            if (detail::equalsIgnoreCase (text, s.choices[i]))
                return (out = float (i)), true;
        if (index == shape && (detail::equalsIgnoreCase (text, "Littlewood") || detail::equalsIgnoreCase (text, "Grain")))
            return (out = 3.0f), true;
        if (index == stereo)
        {
            if (detail::equalsIgnoreCase (text, "Link"))
                return (out = 0.0f), true;
            if (detail::equalsIgnoreCase (text, "M/S") || detail::equalsIgnoreCase (text, "MS") || detail::equalsIgnoreCase (text, "Wide"))
                return (out = 1.0f), true;
        }
    }
    if (s.format == Format::toggle)
    {
        if (detail::equalsIgnoreCase (text, "on") || detail::equalsIgnoreCase (text, "true"))
            return (out = 1.0f), true;
        if (detail::equalsIgnoreCase (text, "off") || detail::equalsIgnoreCase (text, "false"))
            return (out = 0.0f), true;
    }

    const std::string str (text);
    char* end = nullptr;
    double v = std::strtod (str.c_str(), &end);
    if (end == str.c_str() || ! std::isfinite (v))
        return false;
    while (*end == ' ')
        ++end;
    if (s.format == Format::hz && (*end == 'k' || *end == 'K'))
        v *= 1000.0;
    out = legalise (index, float (v));
    return true;
}

} // namespace sousa::phantom::params

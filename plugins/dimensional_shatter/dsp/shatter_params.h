// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// DIMENSIONAL SHATTER parameter contract (T-011 proposal; lock with an ADR at integration). Same conventions as
// ignition_params.h / phantom_params.h: display values (dimension, %, s, dB, 0/1), HostID == Index + 1, string IDs
// are permanent (saved state is restored by ID). Never renumber, never rename an ID; append new parameters.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sousa::shatter::params
{

enum Index : int
{
    dimension = 0,
    disorder,
    decayS,
    size,
    damp,
    width,
    mix,
    outputDb,
    bypass,
    count
};

enum class Format : std::uint8_t
{
    dimension, ///< two decimals + "D"  ("2.00D")
    percent,   ///< whole points, "%"
    seconds,   ///< two decimals below 10 s, one above, "s"
    db,        ///< tenths, "dB"
    toggle
};

enum class Unit : std::uint8_t
{
    generic,
    percent,
    seconds,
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
    float smoothingMs; ///< engine smoothing time constant (0 = see engine)
};

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id           name          min     max      default interval skewCentre format             unit              smoothingMs
    {  1, "dimension",  "Dimension",    2.0f,   3.0f,    2.0f,   0.0f, 0.0f,      Format::dimension, Unit::generic,    40.0f },
    {  2, "disorder",   "Disorder",     0.0f,   100.0f,  50.0f,  0.0f, 0.0f,      Format::percent,   Unit::percent,    40.0f },
    {  3, "decay_s",    "Decay",        0.2f,   12.0f,   2.5f,   0.0f, 1.5492f,   Format::seconds,   Unit::seconds,    60.0f },
    {  4, "size",       "Size",         50.0f,  200.0f,  100.0f, 0.0f, 100.0f,    Format::percent,   Unit::percent,    120.0f },
    {  5, "damp",       "Damp",         0.0f,   100.0f,  40.0f,  0.0f, 0.0f,      Format::percent,   Unit::percent,    60.0f },
    {  6, "width",      "Width",        0.0f,   150.0f,  100.0f, 0.0f, 0.0f,      Format::percent,   Unit::percent,    20.0f },
    {  7, "mix",        "Mix",          0.0f,   100.0f,  35.0f,  0.0f, 0.0f,      Format::percent,   Unit::percent,    20.0f },
    {  8, "output_db",  "Output",       -24.0f, 12.0f,   0.0f,   0.0f, 0.0f,      Format::db,        Unit::decibels,   20.0f },
    {  9, "bypass",     "Bypass",       0.0f,   1.0f,    0.0f,   1.0f, 0.0f,      Format::toggle,    Unit::generic,    0.0f },
} };
// clang-format on

/// Bypass is a linear crossfade of this length between the processed and the untouched signal.
inline constexpr float kBypassFadeMs = 20.0f;

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew` convention:
/// normalised = proportion^skew). Decay: 1.549 s (geometric mean of 0.2 and 12 s) -> 0.4204. Size: 100 % -> 0.6309.
/// 1 when linear.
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

/// Dimension knob (2..3) -> interlayer coupling g in [0, 1]. Quadratic: the measured participation ratio rises
/// steeply for small g and saturates near g = 0.5 (T-011 report §3), so g = (D - 2)^2 makes the audible / visible
/// 2D -> 3D melt roughly linear in knob travel.
inline float couplingForDimension (float dimension) noexcept
{
    const float d = legalise (params::dimension, dimension) - 2.0f;
    return d * d;
}

//==============================================================================
// Display text (host + YUI `edit()`).

inline std::string formatValue (int index, float v)
{
    const auto& s = spec (index);
    char buf[64];
    switch (s.format)
    {
        case Format::dimension:
            std::snprintf (buf, sizeof (buf), "%.2fD", double (v));
            break;
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::seconds:
            std::snprintf (buf, sizeof (buf), v < 9.995f ? "%.2f s" : "%.1f s", double (v));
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

/// Parses typed text ("2.4", "2.4D", "60", "60 %", "3.5 s", "350 ms", "-6 dB", "on"). Returns false if no value
/// can be read; `out` is the legalised value otherwise.
inline bool parseValue (int index, std::string_view text, float& out)
{
    const auto& s = spec (index);
    text = detail::trim (text);
    if (text.empty())
        return false;

    if (s.format == Format::toggle)
    {
        if (detail::equalsIgnoreCase (text, "on") || detail::equalsIgnoreCase (text, "true"))
            return (out = 1.0f), true;
        if (detail::equalsIgnoreCase (text, "off") || detail::equalsIgnoreCase (text, "false"))
            return (out = 0.0f), true;
    }
    if (index == dimension)
    {
        if (detail::equalsIgnoreCase (text, "2D"))
            return (out = 2.0f), true;
        if (detail::equalsIgnoreCase (text, "3D"))
            return (out = 3.0f), true;
    }

    const std::string str (text);
    char* end = nullptr;
    double v = std::strtod (str.c_str(), &end);
    if (end == str.c_str() || ! std::isfinite (v))
        return false;
    while (*end == ' ')
        ++end;
    if (s.format == Format::seconds && (end[0] == 'm' || end[0] == 'M') && (end[1] == 's' || end[1] == 'S'))
        v *= 0.001;
    out = legalise (index, float (v));
    return true;
}

} // namespace sousa::shatter::params

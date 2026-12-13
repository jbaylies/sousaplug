// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX parameter contract (T-015 proposal; lock with an ADR at integration). Same conventions as
// triadic_params.h / shatter_params.h: display values (%, ms, s, Hz, dB, 0/1), HostID == Index + 1, string IDs are
// permanent (saved state is restored by ID). Never renumber, never rename an ID; append new parameters.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sousa::bloom::params
{

enum Index : int
{
    bloom = 0,
    swellMs,
    decayS,
    damping,
    predelayMs,
    lowCutHz,
    width,
    mix,
    outputDb,
    bypass,
    count
};

enum class Format : std::uint8_t
{
    percent,      ///< whole points, "%"
    milliseconds, ///< "180 ms"
    seconds,      ///< "4.00 s" / "12.5 s"
    hertz,        ///< "80 Hz" / "1.00 kHz"
    db,           ///< tenths, "dB"
    toggle
};

enum class Unit : std::uint8_t
{
    generic,
    percent,
    milliseconds,
    seconds,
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
    float smoothingMs; ///< engine smoothing time constant
};

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id              name          min     max      default interval skewCentre format                unit                smoothingMs
    {  1, "bloom",         "Bloom",      0.0f,   100.0f,  70.0f,  0.0f, 0.0f,      Format::percent,      Unit::percent,      50.0f },
    {  2, "swell_ms",      "Swell",      80.0f,  400.0f,  200.0f, 0.0f, 200.0f,    Format::milliseconds, Unit::milliseconds, 100.0f },
    {  3, "decay_s",       "Decay",      0.3f,   20.0f,   4.0f,   0.0f, 3.0f,      Format::seconds,      Unit::seconds,      100.0f },
    {  4, "damping",       "Damping",    0.0f,   100.0f,  35.0f,  0.0f, 0.0f,      Format::percent,      Unit::percent,      50.0f },
    {  5, "predelay_ms",   "Pre-Delay",  0.0f,   250.0f,  0.0f,   0.0f, 60.0f,     Format::milliseconds, Unit::milliseconds, 100.0f },
    {  6, "low_cut_hz",    "Low Cut",    20.0f,  1000.0f, 80.0f,  0.0f, 150.0f,    Format::hertz,        Unit::hertz,        30.0f },
    {  7, "width",         "Width",      0.0f,   150.0f,  100.0f, 0.0f, 0.0f,      Format::percent,      Unit::percent,      20.0f },
    {  8, "mix",           "Mix",        0.0f,   100.0f,  30.0f,  0.0f, 0.0f,      Format::percent,      Unit::percent,      20.0f },
    {  9, "output_db",     "Output",     -24.0f, 12.0f,   0.0f,   0.0f, 0.0f,      Format::db,           Unit::decibels,     20.0f },
    { 10, "bypass",        "Bypass",     0.0f,   1.0f,    0.0f,   1.0f, 0.0f,      Format::toggle,       Unit::generic,      0.0f },
} };
// clang-format on

/// Bypass is a linear crossfade of this length between the processed and the dry signal (zero latency).
inline constexpr float kBypassFadeMs = 20.0f;

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew` convention:
/// normalised = proportion^skew). Swell: 200 ms -> 0.737, Decay: 3 s -> 0.322, Pre-Delay: 60 ms -> 0.486,
/// Low Cut: 150 Hz -> 0.342. 1 when linear.
inline double skewFactor (const Spec& s) noexcept
{
    if (s.skewCentre <= s.minValue || s.skewCentre >= s.maxValue)
        return 1.0;
    return std::log (0.5) / std::log ((double (s.skewCentre) - s.minValue) / (double (s.maxValue) - s.minValue));
}

/// Clamp + snap a value as the parameter stores it. Non-finite -> default.
inline float legalise (int index, float v) noexcept
{
    const auto& s = spec (index);
    if (! std::isfinite (v))
        return s.defaultValue;
    if (s.interval > 0.0f)
        v = s.minValue + s.interval * std::floor ((v - s.minValue) / s.interval + 0.5f);
    return v < s.minValue ? s.minValue : (v > s.maxValue ? s.maxValue : v);
}

//==============================================================================
// Display text (host + YUI `edit()`).

inline std::string formatValue (int index, float v)
{
    const auto& s = spec (index);
    char buf[64];
    switch (s.format)
    {
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::milliseconds:
            std::snprintf (buf, sizeof (buf), "%.0f ms", double (v));
            break;
        case Format::seconds:
            if (v < 9.995f)
                std::snprintf (buf, sizeof (buf), "%.2f s", double (v));
            else
                std::snprintf (buf, sizeof (buf), "%.1f s", double (v));
            break;
        case Format::hertz:
            if (v < 999.5f)
                std::snprintf (buf, sizeof (buf), "%.0f Hz", double (v));
            else
                std::snprintf (buf, sizeof (buf), "%.2f kHz", double (v) * 0.001);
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

/// Parses typed text ("70", "70 %", "250 ms", "0.25 s" (Swell / Pre-Delay), "4 s", "1500 ms" (Decay), "1.2 kHz",
/// "-6 dB", "on", "hall" (Bloom 0), "bloom" (Bloom 100)). Returns false if no value can be read; `out` is the
/// legalised value otherwise.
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
    if (index == bloom)
    {
        if (detail::equalsIgnoreCase (text, "hall"))
            return (out = 0.0f), true;
        if (detail::equalsIgnoreCase (text, "bloom"))
            return (out = 100.0f), true;
    }

    const std::string str (text);
    char* end = nullptr;
    double v = std::strtod (str.c_str(), &end);
    if (end == str.c_str() || ! std::isfinite (v))
        return false;
    while (*end == ' ')
        ++end;
    const std::string_view unit (end);
    if (s.format == Format::hertz && (end[0] == 'k' || end[0] == 'K'))
        v *= 1000.0;
    else if (s.format == Format::milliseconds && (detail::equalsIgnoreCase (unit, "s") || detail::equalsIgnoreCase (unit, "sec")))
        v *= 1000.0;
    else if (s.format == Format::seconds && detail::equalsIgnoreCase (unit, "ms"))
        v *= 0.001;
    out = legalise (index, float (v));
    return true;
}

} // namespace sousa::bloom::params

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VELVET TORUS parameter contract (T-019 proposal; lock with an ADR at integration). Same conventions as
// salem_params.h / bloom_params.h: display values (Hz, %, dB, 0/1), HostID == Index + 1, string IDs are permanent
// (saved state is restored by ID). Never renumber, never rename an ID; append new parameters.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sousa::velvet::params
{

enum Index : int
{
    rate = 0,
    depth,
    diffusion,
    size,
    cloud,
    toneHz,
    width,
    bassLockHz,
    mix,
    outputDb,
    bypass,
    count
};

enum class Format : std::uint8_t
{
    rateHz,    ///< "0.50 Hz"
    percent,   ///< whole points, "%"
    filterHz,  ///< "850 Hz" / "12.0 kHz"; toneHz at its maximum reads "Open", bassLockHz at its minimum "Off"
    db,        ///< tenths, "dB"
    toggle
};

enum class Unit : std::uint8_t
{
    generic,
    percent,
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
    //  HostID id              name         min     max       default  interval skewCentre format            unit             smoothingMs
    {  1, "rate",          "Rate",      0.05f,  8.0f,     0.5f,    0.0f, 0.8f,      Format::rateHz,   Unit::hertz,     50.0f },
    {  2, "depth",         "Depth",     0.0f,   100.0f,   50.0f,   0.0f, 0.0f,      Format::percent,  Unit::percent,   50.0f },
    {  3, "diffusion",     "Diffusion", 0.0f,   100.0f,   70.0f,   0.0f, 0.0f,      Format::percent,  Unit::percent,   50.0f },
    {  4, "size",          "Size",      0.0f,   100.0f,   40.0f,   0.0f, 0.0f,      Format::percent,  Unit::percent,   0.0f  },
    {  5, "cloud",         "Cloud",     0.0f,   100.0f,   0.0f,    0.0f, 0.0f,      Format::percent,  Unit::percent,   50.0f },
    {  6, "tone_hz",       "Tone",      1000.0f, 20000.0f, 12000.0f, 0.0f, 5000.0f, Format::filterHz, Unit::hertz,     30.0f },
    {  7, "width",         "Width",     0.0f,   150.0f,   100.0f,  0.0f, 0.0f,      Format::percent,  Unit::percent,   30.0f },
    {  8, "bass_lock_hz",  "Bass Lock", 20.0f,  500.0f,   90.0f,   0.0f, 120.0f,    Format::filterHz, Unit::hertz,     30.0f },
    {  9, "mix",           "Mix",       0.0f,   100.0f,   50.0f,   0.0f, 0.0f,      Format::percent,  Unit::percent,   20.0f },
    { 10, "output_db",     "Output",    -24.0f, 12.0f,    0.0f,    0.0f, 0.0f,      Format::db,       Unit::decibels,  20.0f },
    { 11, "bypass",        "Bypass",    0.0f,   1.0f,     0.0f,    1.0f, 0.0f,      Format::toggle,   Unit::generic,   0.0f  },
} };
// clang-format on

/// Bypass is a linear crossfade of this length between the processed and the dry signal (latency is 0).
inline constexpr float kBypassFadeMs = 20.0f;

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew` convention:
/// normalised = proportion^skew). 1 when linear.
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
        case Format::rateHz:
            std::snprintf (buf, sizeof (buf), v < 9.995f ? "%.2f Hz" : "%.1f Hz", double (v));
            break;
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::filterHz:
            if (index == toneHz && v >= s.maxValue)
                return "Open";
            if (index == bassLockHz && v <= s.minValue)
                return "Off";
            if (v < 999.5f)
                std::snprintf (buf, sizeof (buf), "%.0f Hz", double (v));
            else
                std::snprintf (buf, sizeof (buf), "%.1f kHz", double (v) * 0.001);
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
    inline char lower (char c) noexcept { return (c >= 'A' && c <= 'Z') ? char (c - 'A' + 'a') : c; }

    inline bool equalsIgnoreCase (std::string_view a, std::string_view b) noexcept
    {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (lower (a[i]) != lower (b[i]))
                return false;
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

/// Parses typed text ("0.5", "50 %", "12 kHz", "850 Hz", "open", "off", "-6 dB", "on"). Returns false if no value can be
/// read; `out` is the legalised value otherwise.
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
    if (index == toneHz && detail::equalsIgnoreCase (text, "open"))
        return (out = s.maxValue), true;
    if (index == bassLockHz && detail::equalsIgnoreCase (text, "off"))
        return (out = s.minValue), true;

    const std::string str (text);
    char* end = nullptr;
    double v = std::strtod (str.c_str(), &end);
    if (end == str.c_str() || ! std::isfinite (v))
        return false;
    while (*end == ' ')
        ++end;
    if (s.format == Format::filterHz && (end[0] == 'k' || end[0] == 'K'))
        v *= 1000.0;
    out = legalise (index, float (v));
    return true;
}

} // namespace sousa::velvet::params

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VORTEX SHEET parameter contract (T-021 proposal; lock with an ADR at integration). Same conventions as
// velvet_params.h: display values (%, Hz, ms, dB, 0/1), HostID == Index + 1, string IDs are permanent (saved state is
// restored by ID). Never renumber, never rename an ID; append new parameters.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sousa::vortex::params
{

enum Index : int
{
    heat = 0,
    flow,
    spin,
    horizon,
    size,
    toneHz,
    resonance,
    width,
    mix,
    outputDb,
    bypass,
    count
};

enum class Format : std::uint8_t
{
    heat,      ///< "0.85 Tc" (the temperature this travel maps to, in units of the BKT temperature)
    rateHz,    ///< "0.40 Hz"
    percent,   ///< whole points, "%"
    signedPct, ///< "+30%" / "-30%" / "0%"
    ms,        ///< "0.60 ms"
    filterHz,  ///< "800 Hz" / "2.4 kHz"
    db,        ///< tenths, "dB"
    toggle
};

enum class Unit : std::uint8_t
{
    generic,
    percent,
    hertz,
    milliseconds,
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
    float smoothingMs; ///< engine smoothing time constant (Heat / Flow / Spin: lattice-rate, see vortex_engine.h)
};

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id            name         min      max       default  interval skewCentre format              unit               smoothingMs
    {  1, "heat",        "Heat",      0.0f,    100.0f,   35.0f,   0.0f, 0.0f,      Format::heat,       Unit::percent,      43.0f },
    {  2, "flow",        "Flow",      0.05f,   2.0f,     0.4f,    0.0f, 0.4f,      Format::rateHz,     Unit::hertz,        43.0f },
    {  3, "spin",        "Spin",      -100.0f, 100.0f,   30.0f,   0.0f, 0.0f,      Format::signedPct,  Unit::percent,      43.0f },
    {  4, "horizon",     "Horizon",   0.0f,    100.0f,   75.0f,   0.0f, 0.0f,      Format::percent,    Unit::percent,      30.0f },
    {  5, "size_ms",     "Size",      0.05f,   1.5f,     0.6f,    0.0f, 0.4f,      Format::ms,         Unit::milliseconds, 60.0f },
    {  6, "tone_hz",     "Tone",      100.0f,  8000.0f,  900.0f,  0.0f, 900.0f,    Format::filterHz,   Unit::hertz,        40.0f },
    {  7, "resonance",   "Resonance", 0.0f,    100.0f,   25.0f,   0.0f, 0.0f,      Format::percent,    Unit::percent,      30.0f },
    {  8, "width",       "Width",     0.0f,    150.0f,   100.0f,  0.0f, 0.0f,      Format::percent,    Unit::percent,      30.0f },
    {  9, "mix",         "Mix",       0.0f,    100.0f,   50.0f,   0.0f, 0.0f,      Format::percent,    Unit::percent,      20.0f },
    { 10, "output_db",   "Output",    -24.0f,  12.0f,    0.0f,    0.0f, 0.0f,      Format::db,         Unit::decibels,     20.0f },
    { 11, "bypass",      "Bypass",    0.0f,    1.0f,     0.0f,    1.0f, 0.0f,      Format::toggle,     Unit::generic,      0.0f  },
} };
// clang-format on

/// Bypass is a linear crossfade of this length between the processed and the (latency-aligned) dry signal.
inline constexpr float kBypassFadeMs = 20.0f;

/// Heat travel -> temperature: T / Tc = 0.30 + 1.40 x (Heat / 100). Heat 50 % is the BKT temperature, 0 % = 0.30 Tc
/// (deep in the bound-pair phase), 100 % = 1.70 Tc (free vortices everywhere).
inline constexpr double kHeatLo = 0.30;
inline constexpr double kHeatSpan = 1.40;
inline double heatToTc (double heatPercent) noexcept { return kHeatLo + kHeatSpan * heatPercent * 0.01; }

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew` convention).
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
        case Format::heat:
            std::snprintf (buf, sizeof (buf), "%.2f Tc", heatToTc (double (v)));
            break;
        case Format::rateHz:
            std::snprintf (buf, sizeof (buf), "%.2f Hz", double (v));
            break;
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::signedPct:
            if (std::abs (v) < 0.5f)
                return "0%";
            std::snprintf (buf, sizeof (buf), "%+.0f%%", double (v));
            break;
        case Format::ms:
            std::snprintf (buf, sizeof (buf), "%.2f ms", double (v));
            break;
        case Format::filterHz:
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

/// Parses typed text ("35", "35 %", "0.9 Tc", "1.2 kHz", "800 Hz", "0.6 ms", "-6 dB", "on"). Heat accepts either a
/// travel percentage or a temperature with the "Tc" suffix. Returns false if no value can be read.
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

    const std::string str (text);
    char* end = nullptr;
    double v = std::strtod (str.c_str(), &end);
    if (end == str.c_str() || ! std::isfinite (v))
        return false;
    while (*end == ' ')
        ++end;
    if (s.format == Format::filterHz && (end[0] == 'k' || end[0] == 'K'))
        v *= 1000.0;
    if (s.format == Format::heat && (end[0] == 'T' || end[0] == 't') && (end[1] == 'c' || end[1] == 'C'))
        v = (v - kHeatLo) / kHeatSpan * 100.0;
    out = legalise (index, float (v));
    return true;
}

} // namespace sousa::vortex::params

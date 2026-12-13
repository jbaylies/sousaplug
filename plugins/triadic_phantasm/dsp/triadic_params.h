// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// TRIADIC PHANTASM parameter contract (T-013 proposal; lock with an ADR at integration). Same conventions as
// shatter_params.h / phantom_params.h: display values (mode index, %, law, Hz, dB, 0/1), HostID == Index + 1, string
// IDs are permanent (saved state is restored by ID). Never renumber, never rename an ID; append new parameters.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sousa::triadic::params
{

enum Index : int
{
    mode = 0,
    morph,
    resonance,
    law,
    lowCutHz,
    width,
    mix,
    outputDb,
    bypass,
    count
};

/// Operator routing (the `mode` parameter). The sidechain is the optional stereo auxiliary input bus.
enum Mode : int
{
    self = 0,    ///< u = v = w = main                          (self-exciter)
    ghost = 1,   ///< u = main, v = w = sidechain              (main re-voiced where the sidechain is active)
    imprint = 2, ///< u = v = main, w = sidechain              (the sidechain imprinted with the main's harmonics)
    modeCount
};

inline constexpr const char* kModeNames[modeCount] = { "Self", "Ghost", "Imprint" };

enum class Format : std::uint8_t
{
    mode,    ///< "Self" / "Ghost" / "Imprint"
    percent, ///< whole points, "%"
    law,     ///< two decimals ("1.00" = level-locked .. "3.00" = raw cubic)
    hertz,   ///< "120 Hz" / "1.20 kHz"
    db,      ///< tenths, "dB"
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
    float smoothingMs; ///< engine smoothing time constant (0 = see engine)
};

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id            name          min     max      default interval skewCentre format           unit             smoothingMs
    {  1, "mode",        "Mode",        0.0f,   2.0f,    0.0f,   1.0f, 0.0f,      Format::mode,    Unit::generic,   10.0f },
    {  2, "morph",       "Morph",       0.0f,   100.0f,  0.0f,   0.0f, 0.0f,      Format::percent, Unit::percent,   50.0f },
    {  3, "resonance",   "Resonance",   0.0f,   100.0f,  30.0f,  0.0f, 0.0f,      Format::percent, Unit::percent,   30.0f },
    {  4, "law",         "Law",         1.0f,   3.0f,    1.0f,   0.0f, 0.0f,      Format::law,     Unit::generic,   50.0f },
    {  5, "low_cut_hz",  "Low Cut",     20.0f,  2000.0f, 120.0f, 0.0f, 200.0f,    Format::hertz,   Unit::hertz,     30.0f },
    {  6, "width",       "Width",       0.0f,   150.0f,  100.0f, 0.0f, 0.0f,      Format::percent, Unit::percent,   20.0f },
    {  7, "mix",         "Mix",         0.0f,   100.0f,  35.0f,  0.0f, 0.0f,      Format::percent, Unit::percent,   20.0f },
    {  8, "output_db",   "Output",      -24.0f, 12.0f,   0.0f,   0.0f, 0.0f,      Format::db,      Unit::decibels,  20.0f },
    {  9, "bypass",      "Bypass",      0.0f,   1.0f,    0.0f,   1.0f, 0.0f,      Format::toggle,  Unit::generic,   0.0f },
} };
// clang-format on

/// Bypass is a linear crossfade of this length between the processed and the (latency-aligned) dry signal.
inline constexpr float kBypassFadeMs = 20.0f;

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew` convention:
/// normalised = proportion^skew). Low Cut: 200 Hz -> 0.2891. 1 when linear.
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

/// True when the routing reads the sidechain.
inline bool modeUsesSidechain (int m) noexcept { return m == ghost || m == imprint; }

//==============================================================================
// Display text (host + YUI `edit()`).

inline std::string formatValue (int index, float v)
{
    const auto& s = spec (index);
    char buf[64];
    switch (s.format)
    {
        case Format::mode:
        {
            const int m = int (legalise (index, v));
            return kModeNames[m < 0 ? 0 : (m >= modeCount ? modeCount - 1 : m)];
        }
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::law:
            std::snprintf (buf, sizeof (buf), "%.2f", double (v));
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

/// Parses typed text ("Ghost", "2", "60", "60 %", "harmonic", "golden", "linear", "cubic", "1.2 kHz", "-6 dB",
/// "on"). Returns false if no value can be read; `out` is the legalised value otherwise.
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
    if (s.format == Format::mode)
        for (int m = 0; m < modeCount; ++m)
            if (detail::equalsIgnoreCase (text, kModeNames[m]))
                return (out = float (m)), true;
    if (index == morph)
    {
        if (detail::equalsIgnoreCase (text, "harmonic") || detail::equalsIgnoreCase (text, "1:2:3"))
            return (out = 0.0f), true;
        if (detail::equalsIgnoreCase (text, "golden"))
            return (out = 100.0f), true;
    }
    if (index == law)
    {
        if (detail::equalsIgnoreCase (text, "linear"))
            return (out = 1.0f), true;
        if (detail::equalsIgnoreCase (text, "cubic"))
            return (out = 3.0f), true;
    }

    const std::string str (text);
    char* end = nullptr;
    double v = std::strtod (str.c_str(), &end);
    if (end == str.c_str() || ! std::isfinite (v))
        return false;
    while (*end == ' ')
        ++end;
    if (s.format == Format::hertz && (end[0] == 'k' || end[0] == 'K'))
        v *= 1000.0;
    out = legalise (index, float (v));
    return true;
}

} // namespace sousa::triadic::params

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SALEM FRACTALIZER parameter contract (T-017 proposal; lock with an ADR at integration). Same conventions as
// bloom_params.h / triadic_params.h: display values (beta, %, Hz, ms, dB, 0/1), HostID == Index + 1, string IDs are
// permanent (saved state is restored by ID). Never renumber, never rename an ID; append new parameters.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sousa::salem::params
{

enum Index : int
{
    beta = 0,
    detent,
    crush,
    fold,
    crystal,
    rootHz,
    ringMs,
    spread,
    mix,
    outputDb,
    bypass,
    count
};

enum class Format : std::uint8_t
{
    beta,         ///< "1.7221"
    percent,      ///< whole points, "%"
    hertzNote,    ///< "220 Hz A3"
    milliseconds, ///< "800 ms" / "1.20 s"
    db,           ///< tenths, "dB"
    toggle
};

enum class Unit : std::uint8_t
{
    generic,
    percent,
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
    float smoothingMs; ///< engine smoothing time constant
};

/// The default beta is the first Family 153 detent: the Salem root of x^4 - x^3 - x^2 - x + 1.
inline constexpr float kDefaultBeta = 1.7220838f;

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id            name       min     max      default       interval skewCentre format               unit                smoothingMs
    {  1, "beta",        "Beta",    1.05f,  2.0f,    kDefaultBeta, 0.0f, 0.0f,      Format::beta,         Unit::generic,      30.0f },
    {  2, "detent",      "Detent",  0.0f,   100.0f,  50.0f,        0.0f, 0.0f,      Format::percent,      Unit::percent,      0.0f },
    {  3, "crush",       "Crush",   0.0f,   100.0f,  70.0f,        0.0f, 0.0f,      Format::percent,      Unit::percent,      20.0f },
    {  4, "fold",        "Fold",    0.0f,   100.0f,  40.0f,        0.0f, 0.0f,      Format::percent,      Unit::percent,      20.0f },
    {  5, "crystal",     "Crystal", 0.0f,   100.0f,  50.0f,        0.0f, 0.0f,      Format::percent,      Unit::percent,      20.0f },
    {  6, "root_hz",     "Root",    40.0f,  1000.0f, 220.0f,       0.0f, 200.0f,    Format::hertzNote,    Unit::hertz,        30.0f },
    {  7, "ring_ms",     "Ring",    50.0f,  4000.0f, 800.0f,       0.0f, 600.0f,    Format::milliseconds, Unit::milliseconds, 50.0f },
    {  8, "spread",      "Spread",  0.0f,   100.0f,  50.0f,        0.0f, 0.0f,      Format::percent,      Unit::percent,      30.0f },
    {  9, "mix",         "Mix",     0.0f,   100.0f,  100.0f,       0.0f, 0.0f,      Format::percent,      Unit::percent,      20.0f },
    { 10, "output_db",   "Output",  -24.0f, 12.0f,   0.0f,         0.0f, 0.0f,      Format::db,           Unit::decibels,     20.0f },
    { 11, "bypass",      "Bypass",  0.0f,   1.0f,    0.0f,         1.0f, 0.0f,      Format::toggle,       Unit::generic,      0.0f },
} };
// clang-format on

/// Bypass is a linear crossfade of this length between the processed and the latency-aligned dry signal.
inline constexpr float kBypassFadeMs = 20.0f;

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew` convention:
/// normalised = proportion^skew). Root: 200 Hz -> 0.371, Ring: 600 ms -> 0.329. 1 when linear.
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

/// Nearest equal-tempered note name (A4 = 440 Hz), e.g. "A3", "C#4".
inline std::string noteName (double hz)
{
    static constexpr const char* kNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (! (hz > 0.0))
        return "-";
    const int midi = int (std::lround (69.0 + 12.0 * std::log2 (hz / 440.0)));
    const int pc = ((midi % 12) + 12) % 12;
    return std::string (kNames[pc]) + std::to_string (midi / 12 - 1);
}

//==============================================================================
// Display text (host + YUI `edit()`).

inline std::string formatValue (int index, float v)
{
    const auto& s = spec (index);
    char buf[64];
    switch (s.format)
    {
        case Format::beta:
            std::snprintf (buf, sizeof (buf), "%.4f", double (v));
            break;
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::hertzNote:
            std::snprintf (buf, sizeof (buf), "%.0f Hz %s", double (v), noteName (double (v)).c_str());
            break;
        case Format::milliseconds:
            if (v < 999.5f)
                std::snprintf (buf, sizeof (buf), "%.0f ms", double (v));
            else
                std::snprintf (buf, sizeof (buf), "%.2f s", double (v) * 0.001);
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

    /// "A3", "c#4", "Bb2" -> Hz (A4 = 440). False if `t` is not a note name.
    inline bool parseNote (std::string_view t, double& hz) noexcept
    {
        if (t.empty())
            return false;
        static constexpr int kSemis[7] = { 9, 11, 0, 2, 4, 5, 7 }; // a b c d e f g
        const char c = lower (t[0]);
        if (c < 'a' || c > 'g')
            return false;
        int semi = kSemis[c - 'a'];
        std::size_t i = 1;
        if (i < t.size() && (t[i] == '#' || t[i] == 'b'))
        {
            semi += t[i] == '#' ? 1 : -1;
            ++i;
        }
        if (i >= t.size())
            return false;
        bool neg = false;
        if (t[i] == '-')
        {
            neg = true;
            ++i;
        }
        if (i >= t.size() || t[i] < '0' || t[i] > '9')
            return false;
        int octave = 0;
        for (; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i)
            octave = octave * 10 + (t[i] - '0');
        if (i != t.size())
            return false;
        if (neg)
            octave = -octave;
        const int midi = (octave + 1) * 12 + semi;
        hz = 440.0 * std::pow (2.0, (midi - 69) / 12.0);
        return true;
    }
} // namespace detail

/// Parses typed text ("1.72", "70", "70 %", "220 Hz", "A3", "1.2 s", "800 ms", "-6 dB", "on"). Beta also accepts the
/// landmark names "salem1" / "salem2" (the two Family 153 detents) and "golden" / "phi". Returns false if no value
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
    if (index == beta)
    {
        if (detail::equalsIgnoreCase (text, "salem1"))
            return (out = legalise (index, 1.7220838f)), true;
        if (detail::equalsIgnoreCase (text, "salem2"))
            return (out = legalise (index, 1.8832035f)), true;
        if (detail::equalsIgnoreCase (text, "golden") || detail::equalsIgnoreCase (text, "phi"))
            return (out = legalise (index, 1.6180340f)), true;
    }
    if (s.format == Format::hertzNote)
    {
        double hz = 0.0;
        if (detail::parseNote (text, hz))
            return (out = legalise (index, float (hz))), true;
    }

    const std::string str (text);
    char* end = nullptr;
    double v = std::strtod (str.c_str(), &end);
    if (end == str.c_str() || ! std::isfinite (v))
        return false;
    while (*end == ' ')
        ++end;
    const std::string_view unit (end);
    if (s.format == Format::hertzNote && (end[0] == 'k' || end[0] == 'K'))
        v *= 1000.0;
    else if (s.format == Format::milliseconds && (detail::equalsIgnoreCase (unit, "s") || detail::equalsIgnoreCase (unit, "sec")))
        v *= 1000.0;
    out = legalise (index, float (v));
    return true;
}

} // namespace sousa::salem::params

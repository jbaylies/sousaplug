// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION parameter contract (ADR-006, HostID 1-16), framework-free.
//
// This header is the single source of truth for the 16 locked parameters. IgnitionProcessor turns each
// Spec into a yup::AudioParameter, and the standalone tests and IgnitionEngine read the same table.
//
// Value convention: every parameter stores the *display* value the IGNITION UI spec and
// ignition.models.json use: Hz, dB, percent 0-100, mu, integer counts, zero-based choice indices and
// bypass 0/1. IgnitionEngine converts percentages to fractions once, at the DSP boundary.
//
// Never renumber, reuse or delete a HostID or string ID. Append new parameters at the end.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace sousa::ignition::params
{

/// Index into the processor's parameter list (== HostID - 1, == order of addParameter()).
enum Index : int
{
    mode = 0,
    freq,
    igniteDb,
    hysteresis,
    bloom,
    quench,
    color,
    outputDb,
    mix,
    voices,
    chordSource,
    chordRoot,
    chordScale,
    chordOctave,
    chordSpread,
    bypass,
    count
};

enum class Unit : std::uint8_t
{
    generic,
    hertz,
    decibels,
    percent,
    octaves
};

enum class Format : std::uint8_t
{
    choice,   ///< zero-based index into `choices`
    hz,       ///< one decimal below 1 kHz, whole Hz above
    dbfs,     ///< tenths, "dBFS"
    db,       ///< tenths, "dB"
    percent,  ///< whole points
    mu,       ///< three decimals
    integer,  ///< plain integer
    octaves,  ///< integer + " oct"
    toggle    ///< Off / On
};

struct Spec
{
    std::uint32_t hostId;
    const char* id;          ///< permanent string ID (state, YUI binding `params.<id>`)
    const char* name;        ///< host display name
    const char* group;       ///< host module path (VST3 unit / AU clump)
    float minValue;
    float maxValue;
    float defaultValue;
    float interval;          ///< 0 = continuous
    float skewCentre;        ///< 0 = linear; otherwise the value at the knob's mid travel (power skew)
    Unit unit;
    Format format;
    const char* const* choices;
    int numChoices;
};

inline constexpr const char* kModeChoices[] = { "Single", "Chord" };
inline constexpr const char* kSourceChoices[] = { "MIDI held notes", "Root+Scale" };
inline constexpr const char* kRootChoices[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
inline constexpr const char* kScaleChoices[] = { "Maj", "Min", "Maj7", "Min7", "Major", "Minor", "Pentatonic", "Chromatic" };

inline constexpr int kNumModes = 2;
inline constexpr int kNumSources = 2;
inline constexpr int kNumRoots = 12;
inline constexpr int kNumScales = 8;

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID  id              name                group       min      max       default interval skewCentre unit             format            choices          n
    {  1, "mode",          "Mode",             "Core",      0.0f,    1.0f,     0.0f,   1.0f, 0.0f,      Unit::generic,   Format::choice,   kModeChoices,    kNumModes },
    {  2, "freq",          "Frequency",        "Core",      20.0f,   16000.0f, 110.0f, 0.0f, 565.685f,  Unit::hertz,     Format::hz,       nullptr,         0 },
    {  3, "ignite_db",     "Ignite Threshold", "Dynamics",  -60.0f,  0.0f,     -24.0f, 0.0f, 0.0f,      Unit::decibels,  Format::dbfs,     nullptr,         0 },
    {  4, "hysteresis",    "Hysteresis",       "Dynamics",  0.0f,    100.0f,   50.0f,  0.0f, 0.0f,      Unit::percent,   Format::percent,  nullptr,         0 },
    {  5, "bloom",         "Bloom",            "Dynamics",  0.005f,  0.2f,     0.03f,  0.0f, 0.0316228f, Unit::generic,  Format::mu,       nullptr,         0 },
    {  6, "quench",        "Quench",           "Dynamics",  0.0f,    100.0f,   0.0f,   0.0f, 0.0f,      Unit::percent,   Format::percent,  nullptr,         0 },
    {  7, "color",         "Color",            "Dynamics",  0.0f,    100.0f,   25.0f,  0.0f, 0.0f,      Unit::percent,   Format::percent,  nullptr,         0 },
    {  8, "output_db",     "Output",           "Output",    -48.0f,  12.0f,    0.0f,   0.0f, 0.0f,      Unit::decibels,  Format::db,       nullptr,         0 },
    {  9, "mix",           "Mix",              "Output",    0.0f,    100.0f,   100.0f, 0.0f, 0.0f,      Unit::percent,   Format::percent,  nullptr,         0 },
    { 10, "voices",        "Voices",           "Chord",     1.0f,    24.0f,    6.0f,   1.0f, 0.0f,      Unit::generic,   Format::integer,  nullptr,         0 },
    { 11, "chord_source",  "Chord Source",     "Chord",     0.0f,    1.0f,     0.0f,   1.0f, 0.0f,      Unit::generic,   Format::choice,   kSourceChoices,  kNumSources },
    { 12, "chord_root",    "Root",             "Chord",     0.0f,    11.0f,    0.0f,   1.0f, 0.0f,      Unit::generic,   Format::choice,   kRootChoices,    kNumRoots },
    { 13, "chord_scale",   "Scale",            "Chord",     0.0f,    7.0f,     3.0f,   1.0f, 0.0f,      Unit::generic,   Format::choice,   kScaleChoices,   kNumScales },
    { 14, "chord_octave",  "Base Octave",      "Chord",     0.0f,    6.0f,     2.0f,   1.0f, 0.0f,      Unit::generic,   Format::integer,  nullptr,         0 },
    { 15, "chord_spread",  "Spread",           "Chord",     1.0f,    4.0f,     2.0f,   1.0f, 0.0f,      Unit::octaves,   Format::octaves,  nullptr,         0 },
    { 16, "bypass",        "Bypass",           "",          0.0f,    1.0f,     0.0f,   1.0f, 0.0f,      Unit::generic,   Format::toggle,   nullptr,         0 },
} };
// clang-format on

inline const Spec& spec (int index) noexcept { return kSpecs[std::size_t (index)]; }

/// Power-skew exponent placing `skewCentre` at mid travel (yup::NormalisableRange / YUI Slider `skew`
/// convention: normalised = proportion^skew). Freq: 0.2053 (565.7 Hz centre, geometric mean of 20 Hz and
/// 16 kHz). Bloom: 0.3481 (mu 0.0316 centre, geometric mean of 0.005 and 0.2). 1 when linear.
inline double skewFactor (const Spec& s) noexcept
{
    if (s.skewCentre <= s.minValue || s.skewCentre >= s.maxValue)
        return 1.0;
    return std::log (0.5) / std::log ((double (s.skewCentre) - s.minValue) / (double (s.maxValue) - s.minValue));
}

/// Clamp + snap a real value exactly as the parameter would store it.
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

//==============================================================================
// Display text (host + YUI `edit()`): Hz one decimal below 1000 and whole above, dB tenths, percentages
// whole points, mu three decimals (IGNITION_UI_SPEC "Parameter model").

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
        case Format::hz:
            std::snprintf (buf, sizeof (buf), v < 999.95f ? "%.1f Hz" : "%.0f Hz", double (v));
            break;
        case Format::dbfs:
            std::snprintf (buf, sizeof (buf), "%.1f dBFS", double (v));
            break;
        case Format::db:
            std::snprintf (buf, sizeof (buf), "%.1f dB", double (v));
            break;
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::mu:
            std::snprintf (buf, sizeof (buf), "%.3f", double (v));
            break;
        case Format::integer:
            std::snprintf (buf, sizeof (buf), "%d", toInt (v));
            break;
        case Format::octaves:
            std::snprintf (buf, sizeof (buf), "%d oct", toInt (v));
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

/// Parses typed text ("440", "1.2k", "1.2 kHz", "-6 dB", "50%", "Min7", "MIDI", "on"). Returns false if no
/// value can be read; `out` is the legalised real value otherwise.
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
        // Short forms used by the faceplate ("MIDI", "Root").
        if (index == chordSource)
        {
            if (detail::equalsIgnoreCase (text, "MIDI"))
                return (out = 0.0f), true;
            if (detail::equalsIgnoreCase (text, "Root") || detail::equalsIgnoreCase (text, "Scale"))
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

} // namespace sousa::ignition::params

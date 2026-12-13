// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ECOSYSTEM GLASS parameter contract (T-023 proposal; lock with an ADR at integration). Same conventions as
// vortex_params.h: display values (%, Hz, s, dB, cents, 0/1), HostID == Index + 1, string IDs are permanent (saved
// state is restored by ID). Never renumber, never rename an ID; append new parameters.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sousa::ecosystem::params
{

enum Index : int
{
    metabolism = 0,
    hunger,
    depth,
    drive,
    xoverLow,
    xoverMid,
    xoverHigh,
    glass,
    ageTime,
    freeze,
    decay,
    tune,
    mix,
    outputDb,
    bypass,
    count
};

enum class Format : std::uint8_t
{
    rateHz,    ///< "1.00 Hz"
    signedPct, ///< "+50%" / "-50%" / "0%"
    percent,   ///< whole points, "%"
    dbPerOct,  ///< "6.0 dB" (gain per doubling of a population)
    filterHz,  ///< "120 Hz" / "5.0 kHz"
    seconds,   ///< "1.00 s"
    cents,     ///< "+12 ct"
    db,        ///< tenths, "dB"
    toggle
};

enum class Unit : std::uint8_t
{
    generic,
    percent,
    hertz,
    seconds,
    decibels,
    cents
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
    float smoothingMs; ///< control-rate smoothing time constant (see ecosystem_engine.h)
};

// clang-format off
inline constexpr std::array<Spec, std::size_t (count)> kSpecs { {
    //  HostID id               name          min      max       default  interval skewCentre format              unit              smoothingMs
    {  1, "metabolism_hz", "Metabolism", 0.1f,    8.0f,     2.0f,    0.0f, 1.0f,      Format::rateHz,     Unit::hertz,      60.0f },
    {  2, "hunger",        "Hunger",     -100.0f, 100.0f,   80.0f,   0.0f, 0.0f,      Format::signedPct,  Unit::percent,    30.0f },
    {  3, "depth_db",      "Depth",      0.0f,    24.0f,    18.0f,   0.0f, 0.0f,      Format::dbPerOct,   Unit::decibels,   30.0f },
    {  4, "drive",         "Drive",      0.0f,    100.0f,   0.0f,    0.0f, 0.0f,      Format::percent,    Unit::percent,    30.0f },
    {  5, "xover_low_hz",  "Low X",      40.0f,   400.0f,   120.0f,  0.0f, 120.0f,    Format::filterHz,   Unit::hertz,      40.0f },
    {  6, "xover_mid_hz",  "Mid X",      300.0f,  3000.0f,  1000.0f, 0.0f, 1000.0f,   Format::filterHz,   Unit::hertz,      40.0f },
    {  7, "xover_high_hz", "High X",     2000.0f, 12000.0f, 5000.0f, 0.0f, 5000.0f,   Format::filterHz,   Unit::hertz,      40.0f },
    {  8, "glass",         "Glass",      0.0f,    100.0f,   40.0f,   0.0f, 0.0f,      Format::percent,    Unit::percent,    30.0f },
    {  9, "age_time_s",    "Age Time",   0.2f,    4.0f,     1.0f,    0.0f, 1.0f,      Format::seconds,    Unit::seconds,    60.0f },
    { 10, "freeze",        "Freeze",     0.0f,    100.0f,   60.0f,   0.0f, 0.0f,      Format::percent,    Unit::percent,    60.0f },
    { 11, "decay_s",       "Decay",      0.1f,    2.0f,     0.4f,    0.0f, 0.4f,      Format::seconds,    Unit::seconds,    60.0f },
    { 12, "tune_cents",    "Tune",       -50.0f,  50.0f,    0.0f,    0.0f, 0.0f,      Format::cents,      Unit::cents,      0.0f  },
    { 13, "mix",           "Mix",        0.0f,    100.0f,   100.0f,  0.0f, 0.0f,      Format::percent,    Unit::percent,    20.0f },
    { 14, "output_db",     "Output",     -24.0f,  12.0f,    0.0f,    0.0f, 0.0f,      Format::db,         Unit::decibels,   20.0f },
    { 15, "bypass",        "Bypass",     0.0f,    1.0f,     0.0f,    1.0f, 0.0f,      Format::toggle,     Unit::generic,    0.0f  },
} };
// clang-format on

/// Bypass (and the Mix 0 % switch to the raw input) is a linear crossfade of this length.
inline constexpr float kBypassFadeMs = 20.0f;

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
        case Format::rateHz:
            std::snprintf (buf, sizeof (buf), "%.2f Hz", double (v));
            break;
        case Format::signedPct:
            if (std::abs (v) < 0.5f)
                return "0%";
            std::snprintf (buf, sizeof (buf), "%+.0f%%", double (v));
            break;
        case Format::percent:
            std::snprintf (buf, sizeof (buf), "%.0f%%", double (v));
            break;
        case Format::dbPerOct:
        case Format::db:
            std::snprintf (buf, sizeof (buf), "%.1f dB", double (v));
            break;
        case Format::filterHz:
            if (v < 999.5f)
                std::snprintf (buf, sizeof (buf), "%.0f Hz", double (v));
            else
                std::snprintf (buf, sizeof (buf), "%.1f kHz", double (v) * 0.001);
            break;
        case Format::seconds:
            std::snprintf (buf, sizeof (buf), "%.2f s", double (v));
            break;
        case Format::cents:
            if (std::abs (v) < 0.5f)
                return "0 ct";
            std::snprintf (buf, sizeof (buf), "%+.0f ct", double (v));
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

/// Parses typed text ("50", "+50 %", "1.2 kHz", "800 Hz", "1.5 s", "250 ms", "-6 dB", "+12 ct", "on"). Returns false if
/// no value can be read.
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
    if (s.format == Format::seconds && (end[0] == 'm' || end[0] == 'M') && (end[1] == 's' || end[1] == 'S'))
        v *= 0.001;
    out = legalise (index, float (v));
    return true;
}

//==============================================================================
// Musical mappings shared by the engine, the telemetry and the tests.

/// Breathing frequency (Hz) -> mass-action rate scale kappa (1/s): the Jacobian at the balanced state x = 1 has the
/// damped spiral -7.405 kappa +- 5.418 kappa i (ecosystem_validation E1), so kappa = 2 pi f / 5.418.
inline constexpr double kSpiralImag = 5.4177;
inline double metabolismToKappa (double hz) noexcept { return 2.0 * 3.14159265358979323846 * hz / kSpiralImag; }

/// Hunger range: rates move within [kappa e^-L, kappa e^L], L = 0.35 (a 2 : 1 rate ratio): k_min / k_max of the
/// permanence statement. The equilibrium populations are log-linear in the rates with a gain of ~6, so the uniform
/// floor eps_P falls like e^(-6 L) (ecosystem_explore N2): L = ln 8 would give eps_P < 1e-4 (a "permanent" band
/// 80 dB down); L = 0.35 gives eps_P = 0.118 under the worst adversarial schedule (E3), i.e. a worst-case band-gain
/// floor of Depth x log2(0.118) = -55 dB at the default Depth 18 dB. Music never gets near it (audio-driven floor
/// x >= 0.56 at Hunger +-100, Metabolism 8 Hz, +40 dBFS: about -15 dB).
inline constexpr double kRateSpanLn = 0.35;

/// Freeze -> fossil T60 (seconds), 1 s .. 30 s (geometric), and the silent-glass clock factor 1 .. 1/8.
inline double freezeToFossilT60 (double freezePct) noexcept { return std::pow (30.0, std::fmin (1.0, std::fmax (0.0, freezePct * 0.01))); }
inline double freezeToColdClock (double freezePct) noexcept { return 1.0 / (1.0 + 7.0 * std::fmin (1.0, std::fmax (0.0, freezePct * 0.01))); }

} // namespace sousa::ecosystem::params

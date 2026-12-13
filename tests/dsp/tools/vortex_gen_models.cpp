// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates the VORTEX SHEET UI fixtures from real VortexEngine runs: the same engine and GUI telemetry consumer the
// plugin uses, so every `telemetry.*` name, array length and value range matches what the editor publishes
// (VortexTelemetryModel).
//
//   vortex.models.json       Hot, unbound: Heat 80 (1.42 Tc), Flow 0.8 Hz, Spin +40, Horizon 80, Size 0.7 ms, Tone 1.2 kHz,
//                            Resonance 35, Width 120, Mix 60. Captured at the first 60 Hz tick after 2.0 s that shows
//                            live +1 AND -1 vortices, at least one free (unbound) vortex and an active Lipschitz clamp.
//   vortex_cold.models.json  Cold, bound: Heat 15 (0.51 Tc), Flow 0.3 Hz, Spin +30, Horizon 75, Size 0.6 ms, Tone 900 Hz,
//                            Resonance 25, Width 100, Mix 50. Captured at the tick nearest 2.0 s (an aligned, vortex-free
//                            sheet turning as one body).
//   Input (both): a detuned saw pad (A minor 9: A2 C3 E3 G3 B3, 3 voices each, panned) plus a kick / hat groove at
//   120 BPM, 2.5 s long.
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/vortex_gen_models.cpp -o /tmp/vortex_gen_models
//   /tmp/vortex_gen_models hot  plugins/vortex_sheet/ui/vortex.models.json
//   /tmp/vortex_gen_models cold plugins/vortex_sheet/ui/vortex_cold.models.json

#include "plugins/vortex_sheet/dsp/vortex_engine.h"
#include "plugins/vortex_sheet/source/vortex_telemetry_consumer.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace sousa::vortex;

namespace
{
constexpr double kPi = std::numbers::pi;

template <typename T>
void arr (FILE* f, const char* name, const T* p, std::size_t n, bool last = false)
{
    std::fprintf (f, "    \"%s\": [", name);
    for (std::size_t i = 0; i < n; ++i)
        std::fprintf (f, "%s%.6g", i ? ", " : "", double (p[i]));
    std::fprintf (f, "]%s\n", last ? "" : ",");
}

void num (FILE* f, const char* name, double v) { std::fprintf (f, "    \"%s\": %.8g,\n", name, v); }
} // namespace

int main (int argc, char** argv)
{
    const std::string mode = argc > 1 ? argv[1] : "hot";
    const bool hot = mode != "cold";
    const double fs = 48000.0;
    const int block = 128;

    float values[params::count];
    for (int i = 0; i < params::count; ++i)
        values[i] = params::spec (i).defaultValue;
    auto set = [&] (int i, float v) { values[i] = v; };
    if (hot)
    {
        set (params::heat, 80.0f);
        set (params::flow, 0.8f);
        set (params::spin, 40.0f);
        set (params::horizon, 80.0f);
        set (params::size, 0.7f);
        set (params::toneHz, 1200.0f);
        set (params::resonance, 35.0f);
        set (params::width, 120.0f);
        set (params::mix, 60.0f);
    }
    else
    {
        set (params::heat, 15.0f);
        set (params::flow, 0.3f);
        set (params::spin, 30.0f);
        set (params::horizon, 75.0f);
        set (params::size, 0.6f);
        set (params::toneHz, 900.0f);
        set (params::resonance, 25.0f);
        set (params::width, 100.0f);
        set (params::mix, 50.0f);
    }
    set (params::outputDb, 0.0f);
    set (params::bypass, 0.0f);

    VortexEngine engine;
    sousa::MeteringSnapshot meters;
    engine.setMeteringSnapshot (&meters);
    for (int i = 0; i < params::count; ++i)
        engine.setParameter (i, values[i]);
    engine.prepare (fs); // smoothers at target; the sheet starts from its seed, pre-rolled: deterministic

    const std::size_t total = std::size_t (fs * 4.0);
    std::vector<float> L (total, 0.0f), R (total, 0.0f);
    // pad: A minor 9, three detuned saws per note (naive saws, band-limited enough for a fixture)
    const double notes[5] = { 110.0, 130.81, 164.81, 196.0, 246.94 };
    for (int nIdx = 0; nIdx < 5; ++nIdx)
        for (int v = 0; v < 3; ++v)
        {
            const double f = notes[nIdx] * std::pow (2.0, (v - 1) * 7.0 / 1200.0);
            const double pan = 0.5 + 0.3 * std::sin (1.7 * nIdx + 2.1 * v);
            double ph = 0.37 * (nIdx + v);
            for (std::size_t i = 0; i < total; ++i)
            {
                ph += f / fs;
                ph -= std::floor (ph);
                const double s = 0.018 * (2.0 * ph - 1.0) * std::min (1.0, double (i) / (0.05 * fs));
                L[i] += float (s * (1.0 - 0.5 * pan));
                R[i] += float (s * (0.5 + 0.5 * pan));
            }
        }
    // groove: kick on beats, hats on off-beats (120 BPM)
    std::mt19937 rng (7);
    std::normal_distribution<double> g (0.0, 1.0);
    for (double beat = 0.0; beat < 4.0; beat += 0.25)
    {
        const std::size_t at = std::size_t (beat * fs);
        const bool kick = std::fmod (beat, 0.5) < 1e-9;
        for (std::size_t i = 0; i < std::size_t (0.25 * fs) && at + i < total; ++i)
        {
            const double t = double (i) / fs;
            double s;
            if (kick)
                s = 0.5 * std::exp (-t / 0.09) * std::sin (2.0 * kPi * (48.0 * t + 90.0 * 0.03 * (1.0 - std::exp (-t / 0.03))));
            else
                s = 0.08 * std::exp (-t / 0.02) * g (rng);
            L[at + i] += float (s);
            R[at + i] += float (s * (kick ? 1.0 : 0.8));
        }
    }

    VortexTelemetryConsumer consumer;
    const double captureFrom = 2.0;
    VortexTelemetryConsumer::View picked {};
    bool found = false;
    double now = 0.0, nextTick = 1.0 / 60.0;
    for (std::size_t pos = 0; pos + block <= total && ! found; pos += block)
    {
        engine.process (L.data() + pos, R.data() + pos, block);
        now += double (block) / fs;
        if (now >= nextTick)
        {
            nextTick += 1.0 / 60.0;
            consumer.tick (engine.telemetry(), &meters, now);
            if (now >= captureFrom)
            {
                const auto& v = consumer.getView();
                const auto& fr = v.frame;
                const bool ok = v.live && v.hasFrame
                                && (hot ? (fr.vortices > 0.0f && fr.antivortices > 0.0f && fr.freeVortices > 0.0f && fr.clampActive > 0.0f)
                                        : (fr.vortices + fr.antivortices == 0.0f));
                if (ok)
                {
                    picked = v;
                    found = true;
                }
            }
        }
    }
    if (! found)
    {
        std::fprintf (stderr, "no presentation captured\n");
        return 1;
    }

    FILE* f = argc > 2 ? std::fopen (argv[2], "w") : stdout;
    if (f == nullptr)
        return 1;
    const auto& fr = picked.frame;
    std::fprintf (f, "{\n  \"params\": {\n");
    for (int i = 0; i < params::count; ++i)
        std::fprintf (f, "    \"%s\": %.8g%s\n", params::spec (i).id, double (values[i]), i + 1 < params::count ? "," : "");
    std::fprintf (f, "  },\n  \"telemetry\": {\n");
    num (f, "sequence", fr.sequence);
    num (f, "sampleRate", fr.sampleRate);
    num (f, "latencySamples", fr.latencySamples);
    num (f, "heat", fr.heat);
    num (f, "temperature", fr.temperature);
    num (f, "tOverTc", fr.tOverTc);
    num (f, "flowHz", fr.flowHz);
    num (f, "latticeRate", fr.latticeRate);
    num (f, "spin", fr.spin);
    num (f, "horizonMax", fr.horizonMax);
    num (f, "lipschitz", fr.lipschitz);
    num (f, "sizeMs", fr.sizeMs);
    num (f, "toneHz", fr.toneHz);
    num (f, "resonance", fr.resonance);
    num (f, "width", fr.width);
    num (f, "mix", fr.mix);
    num (f, "vortices", fr.vortices);
    num (f, "antivortices", fr.antivortices);
    num (f, "freeVortices", fr.freeVortices);
    num (f, "vortexDensity", fr.vortexDensity);
    num (f, "bondOrder", fr.bondOrder);
    num (f, "magnetisation", fr.magnetisation);
    num (f, "slipTurns", fr.slipTurns);
    num (f, "ripRate", fr.ripRate);
    num (f, "ripsNow", fr.ripsNow);
    num (f, "clampActive", fr.clampActive);
    num (f, "tapSpeed", fr.tapSpeed);
    num (f, "wetGainMax", fr.wetGainMax);
    num (f, "wetCorrelation", fr.wetCorrelation);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "wetRms", fr.wetRms);
    num (f, "wetDb", fr.wetDb);
    num (f, "bypassed", fr.bypassed);
    arr (f, "theta", fr.theta.data(), fr.theta.size());
    arr (f, "field", fr.field.data(), fr.field.size());
    arr (f, "coherence", fr.coherence.data(), fr.coherence.size());
    arr (f, "vortex", fr.vortex.data(), fr.vortex.size());
    arr (f, "vortexFree", fr.vortexFree.data(), fr.vortexFree.size());
    arr (f, "pickupAngle", fr.pickupAngle.data(), fr.pickupAngle.size());
    arr (f, "pickupHorizon", fr.pickupHorizon.data(), fr.pickupHorizon.size());
    arr (f, "pickupGradient", fr.pickupGradient.data(), fr.pickupGradient.size());
    arr (f, "pickupClamp", fr.pickupClamp.data(), fr.pickupClamp.size());
    arr (f, "pickupSpin", fr.pickupSpin.data(), fr.pickupSpin.size());
    arr (f, "spectrum", fr.spectrum.data(), fr.spectrum.size());
    arr (f, "densityHistory", picked.densityHistory.data(), picked.densityHistory.size());
    arr (f, "wetHistory", picked.wetHistory.data(), picked.wetHistory.size());
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    arr (f, "pickupX", kPickupX.data(), kPickupX.size());
    arr (f, "pickupY", kPickupY.data(), kPickupY.size());
    std::array<float, kSpectrumBands> hz {};
    for (std::size_t b = 0; b < hz.size(); ++b)
        hz[b] = float (kSpectrumLoHz * std::pow (double (kSpectrumHiHz) / kSpectrumLoHz, (double (b) + 0.5) / double (kSpectrumBands)));
    arr (f, "spectrumHz", hz.data(), hz.size(), true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);
    std::fprintf (stderr, "%s: captured at %.3f s, %0.f+ %0.f- (%0.f free), clamp %.2f, rips %.2f/s, corr %.2f\n", mode.c_str(), now,
                  double (fr.vortices), double (fr.antivortices), double (fr.freeVortices), double (fr.clampActive), double (fr.ripRate),
                  double (fr.wetCorrelation));
    return 0;
}

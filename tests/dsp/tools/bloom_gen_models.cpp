// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates plugins/bloom_matrix/ui/bloom.models.json (high Bloom: a swelling shoegaze crest) and
// bloom_tight.models.json (Bloom 0: the classic Ramanujan-GOE hall) from real BloomEngine runs: the same engine and GUI
// telemetry consumer the plugin uses, so every `telemetry.*` name, array length and value range matches what the
// editor publishes (BloomTelemetryModel).
//
//   bloom.models.json        Bloom 100 %, Swell 250 ms, Decay 5.00 s, Damping 35 %, Pre-Delay 0, Low Cut 80 Hz,
//                            Width 100 %, Mix 40 %, Output 0 dB. Input: an E-major open chord strummed at 0.10 s
//                            (6 strings, 10 ms apart, -12 dBFS) with a snare hit. Captured at the 60 Hz tick nearest the
//                            predicted crest (0.10 s + crestMs): the room is "inhaling" into its peak.
//   bloom_tight.models.json  Bloom 0 %, Swell 200 ms, Decay 1.80 s, Damping 45 %, Mix 25 %, others default. Same input.
//                            Captured 0.12 s after the strum (the hall's dense early tail).
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/bloom_gen_models.cpp -o /tmp/bloom_gen_models
//   /tmp/bloom_gen_models bloom plugins/bloom_matrix/ui/bloom.models.json
//   /tmp/bloom_gen_models tight plugins/bloom_matrix/ui/bloom_tight.models.json

#include "plugins/bloom_matrix/dsp/bloom_engine.h"
#include "plugins/bloom_matrix/source/bloom_telemetry_consumer.h"

#include <cstdio>
#include <cstring>
#include <numbers>
#include <random>
#include <vector>

using namespace sousa::bloom;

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

void num (FILE* f, const char* name, double v) { std::fprintf (f, "    \"%s\": %.6g,\n", name, v); }
} // namespace

int main (int argc, char** argv)
{
    const bool bloom = ! (argc > 1 && std::strcmp (argv[1], "tight") == 0);
    const double fs = 48000.0;
    const int block = 128;
    const double strum = 0.10;

    float values[params::count];
    for (int i = 0; i < params::count; ++i)
        values[i] = params::spec (i).defaultValue;
    if (bloom)
    {
        values[params::bloom] = 100.0f;
        values[params::swellMs] = 250.0f;
        values[params::decayS] = 5.0f;
        values[params::damping] = 35.0f;
        values[params::mix] = 40.0f;
    }
    else
    {
        values[params::bloom] = 0.0f;
        values[params::swellMs] = 200.0f;
        values[params::decayS] = 1.8f;
        values[params::damping] = 45.0f;
        values[params::mix] = 25.0f;
    }

    BloomEngine engine;
    sousa::MeteringSnapshot meters;
    engine.setMeteringSnapshot (&meters);
    for (int i = 0; i < params::count; ++i)
        engine.setParameter (i, values[i]);
    engine.prepare (fs); // smoothers start at their targets: the run is deterministic

    // E major open chord, strummed down (10 ms per string), plucked-string partials + a snare on the downbeat
    const std::size_t total = std::size_t (fs * 1.2);
    std::vector<float> L (total, 0.0f), R (total, 0.0f);
    const double strings[6] = { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 };
    std::mt19937 rng (2026);
    std::normal_distribution<float> g (0.0f, 1.0f);
    for (int s = 0; s < 6; ++s)
    {
        const std::size_t t0 = std::size_t ((strum + 0.010 * s) * fs);
        const double pan = 0.35 + 0.06 * s;
        for (int h = 1; h <= 10; ++h)
        {
            const double f = strings[s] * h * (1.0 + 0.0004 * h * h); // slight stiffness
            const double amp = 0.05 / h, tau = 1.4 / (1.0 + 0.35 * h);
            for (std::size_t i = t0; i < total; ++i)
            {
                const double t = double (i - t0) / fs;
                const float v = float (amp * std::exp (-t / tau) * std::sin (2.0 * kPi * f * t));
                L[i] += float (1.0 - pan) * v * 2.0f;
                R[i] += float (pan) * v * 2.0f;
            }
        }
    }
    for (std::size_t i = std::size_t (strum * fs); i < total; ++i)
    {
        const double t = double (i) / fs - strum;
        const float v = float (0.25 * g (rng) * std::exp (-t / 0.05) + 0.2 * std::sin (2.0 * kPi * 190.0 * t) * std::exp (-t / 0.04));
        L[i] += v;
        R[i] += 0.92f * v;
    }

    const auto pred = engine.getModel().predict (values[params::bloom] * 0.01, engine.swellRt(), values[params::decayS]);
    const double captureAt = bloom ? strum + pred.crestSeconds : strum + 0.12;

    BloomTelemetryConsumer consumer;
    const std::size_t capture = std::size_t (captureAt * fs);
    BloomTelemetryConsumer::View picked {};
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
            if (pos + block >= capture)
            {
                picked = consumer.getView();
                found = picked.live && picked.hasFrame;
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
        std::fprintf (f, "    \"%s\": %g%s\n", params::spec (i).id, double (values[i]), i + 1 < params::count ? "," : "");
    std::fprintf (f, "  },\n  \"telemetry\": {\n");
    // Same order as BloomTelemetryModel's entries.
    num (f, "sequence", fr.sequence);
    num (f, "sampleRate", fr.sampleRate);
    num (f, "bloom", fr.bloom);
    num (f, "swellMs", fr.swellMs);
    num (f, "decayS", fr.decayS);
    num (f, "damping", fr.damping);
    num (f, "predelayMs", fr.predelayMs);
    num (f, "lowCutHz", fr.lowCutHz);
    num (f, "mix", fr.mix);
    num (f, "width", fr.width);
    num (f, "swellRtS", fr.swellRtS);
    num (f, "crestMs", fr.crestMs);
    num (f, "swellCrestMs", fr.swellCrestMs);
    num (f, "swellDepthDb", fr.swellDepthDb);
    num (f, "numericalRadius", fr.numericalRadius);
    num (f, "matrixNorm", fr.matrixNorm);
    num (f, "transientGainDb", fr.transientGainDb);
    num (f, "loopGain", fr.loopGain);
    num (f, "guaranteeDb", fr.guaranteeDb);
    num (f, "swellShare", fr.swellShare);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "wetRms", fr.wetRms);
    num (f, "wetDb", fr.wetDb);
    num (f, "bypassed", fr.bypassed);
    arr (f, "coreEnergy", fr.coreEnergy.data(), fr.coreEnergy.size());
    arr (f, "swellEnergy", fr.swellEnergy.data(), fr.swellEnergy.size());
    arr (f, "bloomCurve", fr.bloomCurve.data(), fr.bloomCurve.size());
    arr (f, "wetHistory", picked.wetHistory.data(), picked.wetHistory.size());
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    float curveMs[kCurvePoints];
    for (std::size_t k = 0; k < kCurvePoints; ++k)
        curveMs[k] = float (1000.0 * BloomModel::kCurveSeconds * double (k) / double (kCurvePoints - 1));
    arr (f, "curveMs", curveMs, kCurvePoints);
    float nb[4 * kCoreLines];
    for (int i = 0; i < kCoreLines; ++i)
    {
        nb[4 * i + 0] = float ((i + kGenA) % kCoreLines);
        nb[4 * i + 1] = float ((i + kCoreLines - kGenA) % kCoreLines);
        nb[4 * i + 2] = float ((i + kGenB) % kCoreLines);
        nb[4 * i + 3] = float ((i + kCoreLines - kGenB) % kCoreLines);
    }
    arr (f, "coreNeighbours", nb, std::size_t (4 * kCoreLines), true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);

    int lit = 0;
    for (float v : fr.coreEnergy)
        lit += v > 0.5f;
    std::fprintf (stderr, "%s: seq %u at %.3f s, bloom %.2f, Ts %.3f s, crest %.1f ms (swell path %.1f), depth %+.1f dB, w %.4f, ||A|| %.4f, "
                          "transient %+.1f dB, loop %.5f, bound %.1f dB, swellShare %.3f, wet %.4f (%.1f dB), in %.4f, %d/32 core nodes > 0.5, active %u\n",
                  bloom ? "bloom" : "tight", fr.sequence, captureAt, double (fr.bloom), double (fr.swellRtS), double (fr.crestMs),
                  double (fr.swellCrestMs), double (fr.swellDepthDb), double (fr.numericalRadius), double (fr.matrixNorm), double (fr.transientGainDb),
                  double (fr.loopGain), double (fr.guaranteeDb), double (fr.swellShare), double (fr.wetRms), double (fr.wetDb), double (fr.inputRms),
                  lit, picked.activeVoiceOrModeCount);
    return 0;
}

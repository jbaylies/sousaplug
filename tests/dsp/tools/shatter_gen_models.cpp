// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates plugins/dimensional_shatter/ui/shatter.models.json (2D localized crystal) and shatter_3d.models.json
// (3D delocalized hall) from real ShatterEngine runs: the same engine and GUI telemetry consumer the plugin uses, so
// every `telemetry.*` name, array length and value range matches what the editor publishes.
//
//   shatter.models.json     Dimension 2.00, Disorder 85 %, Decay 4 s, Size 100 %, Damp 35 %, Width 100 %, Mix 40 %
//   shatter_3d.models.json  identical except Dimension 3.00 (the A/B the Dimension knob performs)
//
// Input: one snare-like hit (190 Hz body + decorrelated band-limited noise + 2 ms crack, as in phantom_gen_models).
// The captured presentation is the 60 Hz tick nearest 0.40 s: the late tail, where localization is a property of the
// field (2D: energy stays in islands around the six source points; 3D: it fills the volume). Sustained pure tones
// are NOT used: their lattice map is dominated by the source near-fields and by whichever modes sit at the note
// frequency, in both dimensions (T-011 report §3.4).
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/shatter_gen_models.cpp -o /tmp/shatter_gen_models
//   /tmp/shatter_gen_models 2d plugins/dimensional_shatter/ui/shatter.models.json
//   /tmp/shatter_gen_models 3d plugins/dimensional_shatter/ui/shatter_3d.models.json

#include "plugins/dimensional_shatter/dsp/shatter_engine.h"
#include "plugins/dimensional_shatter/source/shatter_telemetry_consumer.h"

#include <cstdio>
#include <cstring>
#include <numbers>
#include <random>
#include <vector>

using namespace sousa::shatter;

namespace
{
void arr (FILE* f, const char* name, const float* p, std::size_t n, bool last = false)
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
    const bool volume = argc > 1 && std::strcmp (argv[1], "3d") == 0;
    const double fs = 48000.0;
    const int block = 256;

    float values[params::count];
    for (int i = 0; i < params::count; ++i)
        values[i] = params::spec (i).defaultValue;
    values[params::dimension] = volume ? 3.0f : 2.0f;
    values[params::disorder] = 85.0f;
    values[params::decayS] = 4.0f;
    values[params::size] = 100.0f;
    values[params::damp] = 35.0f;
    values[params::width] = 100.0f;
    values[params::mix] = 40.0f;
    values[params::outputDb] = 0.0f;
    values[params::bypass] = 0.0f;

    ShatterEngine engine;
    sousa::MeteringSnapshot meters;
    engine.setMeteringSnapshot (&meters);
    for (int i = 0; i < params::count; ++i)
        engine.setParameter (i, values[i]);
    engine.prepare (fs); // smoothers start at their targets: the run is deterministic

    const std::size_t total = std::size_t (fs * 0.6);
    std::vector<float> L (total, 0.0f), R (total, 0.0f);
    std::mt19937 rng (2026);
    std::normal_distribution<float> g (0.0f, 1.0f);
    float lpL = 0.0f, lpR = 0.0f;
    for (std::size_t i = 0; i < std::size_t (fs * 0.25); ++i)
    {
        const double t = double (i) / fs;
        const float body = float (0.55 * std::sin (2.0 * std::numbers::pi * 190.0 * t) * std::exp (-t / 0.045));
        const float env = float (std::exp (-t / 0.012));
        const float crack = t < 0.002 ? float (0.6 * (1.0 - t / 0.002)) : 0.0f;
        lpL += 0.6f * (g (rng) - lpL);
        lpR += 0.6f * (g (rng) - lpR);
        L[i] = body + 0.30f * env * lpL + crack;
        R[i] = body + 0.30f * env * lpR + crack;
    }

    ShatterTelemetryConsumer consumer;
    const std::size_t capture = std::size_t (0.40 * fs);
    ShatterTelemetryConsumer::View picked {};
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
    num (f, "sequence", fr.sequence);
    num (f, "sampleRate", fr.sampleRate);
    num (f, "meshRate", fr.meshRate);
    num (f, "dimension", fr.dimension);
    num (f, "disorder", fr.disorder);
    num (f, "decaySeconds", fr.decaySeconds);
    num (f, "size", fr.size);
    num (f, "damp", fr.damp);
    num (f, "mix", fr.mix);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "wetRms", fr.wetRms);
    num (f, "participation", fr.participation);
    num (f, "localization", fr.localization);
    num (f, "activeNodes", fr.activeNodes);
    num (f, "meshEnergyDb", fr.meshEnergyDb);
    num (f, "centroidI", fr.centroidI);
    num (f, "centroidJ", fr.centroidJ);
    num (f, "centroidZ", fr.centroidZ);
    num (f, "stereoBalance", fr.stereoBalance);
    num (f, "bypassed", fr.bypassed);
    arr (f, "nodeLevel", fr.nodeLevel.data(), kTelemetryNodes);
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    float lay[5][kNodes];
    for (int n = 0; n < kNodes; ++n)
    {
        const auto c = nodeCoords (n);
        lay[0][n] = float (c.x);
        lay[1][n] = float (c.y);
        lay[2][n] = float (c.z);
        lay[3][n] = float (c.i);
        lay[4][n] = float (c.j);
    }
    arr (f, "nodeX", lay[0], kNodes);
    arr (f, "nodeY", lay[1], kNodes);
    arr (f, "nodeZ", lay[2], kNodes);
    arr (f, "nodeI", lay[3], kNodes);
    arr (f, "nodeJ", lay[4], kNodes, true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);

    int lit = 0;
    for (float v : fr.nodeLevel)
        lit += v > 0.5f;
    std::fprintf (stderr, "%s: seq %u, participation %.3f (%.1f active nodes, localization %.3f), %d nodes > 0.5, centroid (%.2f, %.2f, z %.2f), "
                          "mesh %.1f dB, in %.3f out %.3f\n",
                  volume ? "3d" : "2d", fr.sequence, double (fr.participation), double (fr.activeNodes), double (fr.localization), lit,
                  double (fr.centroidI), double (fr.centroidJ), double (fr.centroidZ), double (fr.meshEnergyDb), double (fr.inputPeak),
                  double (fr.outputPeak));
    return 0;
}

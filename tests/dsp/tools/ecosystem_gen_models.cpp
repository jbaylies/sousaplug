// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates the ECOSYSTEM GLASS UI fixtures from real EcosystemEngine runs: the same engine and GUI telemetry consumer
// the plugin uses, so every `telemetry.*` name, array length and value range matches what the editor publishes
// (EcosystemTelemetryModel).
//
//   ecosystem.models.json        Living organism + aged glass: defaults (Metabolism 2 Hz, Hunger +80, Depth 12 dB,
//                                Glass 40, Age Time 1 s, Freeze 60, Decay 0.4 s) with Glass 60. Input: a 120 BPM
//                                kick / snare / hat groove plus an A-major pad chord held from 0.2 s. Captured at the
//                                first 60 Hz tick after 3.0 s with phi >= 0.7 (aged glass, chord fossilising; the kicks
//                                briefly dilute the tonal presence, so a pad over drums ages a little more slowly than
//                                alone) and the organism visibly displaced from balance (max |x_i - 1| >= 0.05).
//   ecosystem_pluck.models.json  Fresh staccato plucks: same settings and groove, the chord plucked for 80 ms on every
//                                beat. Captured at the first tick after 2.0 s that is 40-120 ms after a pluck onset with
//                                phi <= 0.15 (young glass, brisk decay) and at least 3 sounding voices.
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/ecosystem_gen_models.cpp -o /tmp/ecosystem_gen_models
//   /tmp/ecosystem_gen_models aged  plugins/ecosystem_glass/ui/ecosystem.models.json
//   /tmp/ecosystem_gen_models pluck plugins/ecosystem_glass/ui/ecosystem_pluck.models.json

#include "plugins/ecosystem_glass/dsp/ecosystem_engine.h"
#include "plugins/ecosystem_glass/source/ecosystem_telemetry_consumer.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace sousa::ecosystem;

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
    const std::string mode = argc > 1 ? argv[1] : "aged";
    const bool aged = mode != "pluck";
    const double fs = 48000.0;
    const int block = 128;

    float values[params::count];
    for (int i = 0; i < params::count; ++i)
        values[i] = params::spec (i).defaultValue;
    values[params::glass] = 60.0f;
    values[params::outputDb] = 0.0f;
    values[params::bypass] = 0.0f;

    auto engine = std::make_unique<EcosystemEngine>();
    sousa::MeteringSnapshot meters;
    engine->setMeteringSnapshot (&meters);
    for (int i = 0; i < params::count; ++i)
        engine->setParameter (i, values[i]);
    engine->prepare (fs); // organism balanced, glass young: deterministic

    const std::size_t total = std::size_t (fs * 4.0);
    std::vector<float> L (total, 0.0f), R (total, 0.0f);
    // groove: kick on even beats, snare on odd beats, hats on eighths (120 BPM)
    std::mt19937 rng (7);
    std::uniform_real_distribution<double> u (-1.0, 1.0);
    const std::size_t beat = std::size_t (0.5 * fs);
    for (std::size_t n = 0; n < total; ++n)
    {
        const std::size_t b = n / beat, t = n % beat;
        double v = 0.0;
        if (b % 2 == 0)
            v += 0.7 * std::exp (-double (t) / (0.12 * fs)) * std::sin (2 * kPi * (50.0 * double (t) / fs + 2.0 * (1 - std::exp (-double (t) / (0.02 * fs)))));
        else
            v += 0.3 * std::exp (-double (t) / (0.08 * fs)) * u (rng) + 0.25 * std::exp (-double (t) / (0.05 * fs)) * std::sin (2 * kPi * 190.0 * double (t) / fs);
        v += 0.12 * std::exp (-double (n % (beat / 2)) / (0.015 * fs)) * u (rng);
        L[n] += float (v);
        R[n] += float (0.9 * v);
    }
    // A-major pad (A3 C#4 E4 A4, three harmonics): held from 0.2 s (aged), or plucked 80 ms on every beat (pluck)
    const double notes[4] = { 220.0, 277.18263, 329.62756, 440.0 };
    for (std::size_t n = 0; n < total; ++n)
    {
        double env;
        if (aged)
            env = n < std::size_t (0.2 * fs) ? 0.0 : std::min (1.0, double (n - std::size_t (0.2 * fs)) / (0.01 * fs));
        else
        {
            const double t = double (n % beat) / fs;
            env = t < 0.08 ? std::min ({ 1.0, t / 0.003, (0.08 - t) / 0.003 }) : 0.0;
        }
        if (env <= 0.0)
            continue;
        double s = 0.0;
        for (double f0 : notes)
            for (int h = 1; h <= 3; ++h)
                s += 0.05 / h * std::sin (2 * kPi * f0 * h * double (n) / fs);
        L[n] += float (env * s);
        R[n] += float (env * s);
    }

    EcosystemTelemetryConsumer consumer;
    EcosystemTelemetryConsumer::View picked {};
    bool found = false;
    double now = 0.0, nextTick = 1.0 / 60.0;
    for (std::size_t pos = 0; pos + std::size_t (block) <= total && ! found; pos += std::size_t (block))
    {
        engine->process (L.data() + pos, R.data() + pos, block);
        now += double (block) / fs;
        if (now >= nextTick)
        {
            nextTick += 1.0 / 60.0;
            consumer.tick (engine->telemetry(), &meters, now);
            const auto& v = consumer.getView();
            const auto& fr = v.frame;
            if (! v.live || ! v.hasFrame)
                continue;
            double disp = 0.0;
            for (float x : fr.population)
                disp = std::max (disp, std::abs (double (x) - 1.0));
            bool ok;
            if (aged)
                ok = now >= 3.0 && fr.fossilFraction >= 0.7f && disp >= 0.05;
            else
            {
                const double sinceOnset = std::fmod (now, 0.5);
                ok = now >= 2.0 && sinceOnset >= 0.04 && sinceOnset <= 0.12 && fr.fossilFraction <= 0.15f && fr.activeVoices >= 3.0f;
            }
            if (ok)
            {
                picked = v;
                found = true;
            }
        }
    }
    if (! found)
    {
        const auto& fr = consumer.getView().frame;
        std::fprintf (stderr, "no presentation captured (last: phi %.3f, presence %.2f, x = %.3f %.3f %.3f %.3f)\n", double (fr.fossilFraction),
                      double (fr.presence), double (fr.population[0]), double (fr.population[1]), double (fr.population[2]),
                      double (fr.population[3]));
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
    num (f, "metabolismHz", fr.metabolismHz);
    num (f, "kappa", fr.kappa);
    num (f, "kappaEff", fr.kappaEff);
    num (f, "hibernation", fr.hibernation);
    num (f, "hunger", fr.hunger);
    num (f, "depthDb", fr.depthDb);
    num (f, "drive", fr.drive);
    num (f, "xoverLowHz", fr.xoverLowHz);
    num (f, "xoverMidHz", fr.xoverMidHz);
    num (f, "xoverHighHz", fr.xoverHighHz);
    num (f, "glass", fr.glass);
    num (f, "ageTime", fr.ageTime);
    num (f, "freeze", fr.freeze);
    num (f, "fossilT60", fr.fossilT60);
    num (f, "youngT60", fr.youngT60);
    num (f, "tuneCents", fr.tuneCents);
    num (f, "mix", fr.mix);
    num (f, "totalMass", fr.totalMass);
    num (f, "minPopulation", fr.minPopulation);
    num (f, "permanenceFloor", fr.permanenceFloor);
    num (f, "orbitX", fr.orbitX);
    num (f, "orbitY", fr.orbitY);
    num (f, "breathRate", fr.breathRate);
    num (f, "fossilFraction", fr.fossilFraction);
    num (f, "glassAge", fr.glassAge);
    num (f, "holdSeconds", fr.holdSeconds);
    num (f, "presence", fr.presence);
    num (f, "glassClock", fr.glassClock);
    num (f, "psi", fr.psi);
    num (f, "overlapQ", fr.overlapQ);
    num (f, "voiceT60", fr.voiceT60);
    num (f, "activeVoices", fr.activeVoices);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "glassRms", fr.glassRms);
    num (f, "glassDb", fr.glassDb);
    num (f, "bypassed", fr.bypassed);
    arr (f, "population", fr.population.data(), fr.population.size());
    arr (f, "gainDb", fr.gainDb.data(), fr.gainDb.size());
    arr (f, "bandLevel", fr.bandLevel.data(), fr.bandLevel.size());
    arr (f, "contrast", fr.contrast.data(), fr.contrast.size());
    arr (f, "rate", fr.rate.data(), fr.rate.size());
    arr (f, "flux", fr.flux.data(), fr.flux.size());
    arr (f, "spin", fr.spin.data(), fr.spin.size());
    arr (f, "fossil", fr.fossil.data(), fr.fossil.size());
    arr (f, "voice", fr.voice.data(), fr.voice.size());
    arr (f, "edgeX", fr.edgeX.data(), fr.edgeX.size());
    arr (f, "spectrum", fr.spectrum.data(), fr.spectrum.size());
    arr (f, "populationHistory", picked.populationHistory.data(), picked.populationHistory.size());
    arr (f, "fossilHistory", picked.fossilHistory.data(), picked.fossilHistory.size());
    arr (f, "orbitHistoryX", picked.orbitHistoryX.data(), picked.orbitHistoryX.size());
    arr (f, "orbitHistoryY", picked.orbitHistoryY.data(), picked.orbitHistoryY.size());
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    std::array<float, kSpins> voiceHz {};
    for (std::size_t i = 0; i < voiceHz.size(); ++i)
        voiceHz[i] = float (EcosystemEngine::kVoiceBaseHz * std::pow (2.0, double (i) / 12.0));
    arr (f, "voiceHz", voiceHz.data(), voiceHz.size());
    const auto& gs = engine->glassSample();
    std::array<float, kEdgeTelemetry> edgeG {};
    for (int a = 0; a < kEdgeTelemetry; ++a)
        edgeG[std::size_t (a)] = a < gs.edgeModes ? float (gs.g[std::size_t (a)]) : 0.0f;
    arr (f, "edgeG", edgeG.data(), edgeG.size());
    num (f, "edgeModes", gs.edgeModes);
    std::array<float, kSpectrumBands> hz {};
    for (std::size_t b = 0; b < hz.size(); ++b)
        hz[b] = float (kSpectrumLoHz * std::pow (double (kSpectrumHiHz) / kSpectrumLoHz, (double (b) + 0.5) / double (kSpectrumBands)));
    arr (f, "spectrumHz", hz.data(), hz.size());
    std::array<float, kReactions * kSpecies> cx {};
    for (int c = 0; c < kReactions; ++c)
        for (int s = 0; s < kSpecies; ++s)
            cx[std::size_t (c * kSpecies + s)] = float (kComplex[c][s]);
    arr (f, "complexes", cx.data(), cx.size(), true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);
    std::fprintf (stderr, "%s: captured at %.3f s: x = (%.3f %.3f %.3f %.3f), gains (%.2f %.2f %.2f %.2f) dB, phi %.3f, voice T60 %.2f s, %.0f voices\n",
                  mode.c_str(), now, double (fr.population[0]), double (fr.population[1]), double (fr.population[2]), double (fr.population[3]),
                  double (fr.gainDb[0]), double (fr.gainDb[1]), double (fr.gainDb[2]), double (fr.gainDb[3]), double (fr.fossilFraction),
                  double (fr.voiceT60), double (fr.activeVoices));
    return 0;
}

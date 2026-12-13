// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates plugins/triadic_phantasm/ui/triadic.models.json (Self-Exciter on a harmonic triad) and
// triadic_sidechain.models.json (Ghost cross-synthesis, golden slopes, drum-loop sidechain) from real TriadicEngine
// runs: the same engine and GUI telemetry consumer the plugin uses, so every `telemetry.*` name, array length and
// value range matches what the editor publishes (TriadicTelemetryModel).
//
//   triadic.models.json            Mode Self, Morph 0 % (1:2:3), Resonance 30 %, Law 1.00, Low Cut 120 Hz,
//                                  Width 100 %, Mix 35 %, Output 0 dB (= the defaults). Input: a just-intonation
//                                  4:5:6 triad on A3 (220 / 275 / 330 Hz, 8 harmonics each at 1/h), -18 dBFS RMS,
//                                  with a breathy noise floor 30 dB down. Captured at the 60 Hz tick nearest 0.60 s.
//   triadic_sidechain.models.json  Mode Ghost, Morph 100 % (1:phi:phi^2), Resonance 30 %, Law 1.00, Low Cut 120 Hz,
//                                  Width 100 %, Mix 50 %. Main: an A minor 7 pad (-18 dBFS RMS). Sidechain: a 120 BPM
//                                  drum loop (kick on 1/3, snare on 2/4, closed hats on 8ths). Captured at the tick
//                                  nearest 1.02 s, just after the kick at 1.00 s (the ghost is sounding).
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/triadic_gen_models.cpp -o /tmp/triadic_gen_models
//   /tmp/triadic_gen_models self plugins/triadic_phantasm/ui/triadic.models.json
//   /tmp/triadic_gen_models sidechain plugins/triadic_phantasm/ui/triadic_sidechain.models.json

#include "plugins/triadic_phantasm/dsp/triadic_engine.h"
#include "plugins/triadic_phantasm/source/triadic_telemetry_consumer.h"

#include <cstdio>
#include <cstring>
#include <numbers>
#include <random>
#include <vector>

using namespace sousa::triadic;

namespace
{
constexpr double kPi = std::numbers::pi;

void arr (FILE* f, const char* name, const float* p, std::size_t n, bool last = false)
{
    std::fprintf (f, "    \"%s\": [", name);
    for (std::size_t i = 0; i < n; ++i)
        std::fprintf (f, "%s%.6g", i ? ", " : "", double (p[i]));
    std::fprintf (f, "]%s\n", last ? "" : ",");
}

void num (FILE* f, const char* name, double v) { std::fprintf (f, "    \"%s\": %.6g,\n", name, v); }

void addPartials (std::vector<float>& L, std::vector<float>& R, double fs, std::initializer_list<double> roots, int harmonics, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> ph (0.0, 2.0 * kPi);
    for (double f0 : roots)
        for (int h = 1; h <= harmonics; ++h)
        {
            const double f = f0 * h, pl = ph (rng), pr = ph (rng);
            if (f > 0.45 * fs)
                continue;
            for (std::size_t i = 0; i < L.size(); ++i)
            {
                const double t = double (i) / fs;
                L[i] += float (std::sin (2 * kPi * f * t + pl) / h);
                R[i] += float (std::sin (2 * kPi * f * t + pr) / h);
            }
        }
}

void normalise (std::vector<float>& L, std::vector<float>& R, double rmsTarget)
{
    double e = 0.0;
    for (std::size_t i = 0; i < L.size(); ++i)
        e += 0.5 * (double (L[i]) * L[i] + double (R[i]) * R[i]);
    const double g = rmsTarget / std::sqrt (e / double (L.size()));
    for (std::size_t i = 0; i < L.size(); ++i)
    {
        L[i] = float (L[i] * g);
        R[i] = float (R[i] * g);
    }
}
} // namespace

int main (int argc, char** argv)
{
    const bool cross = argc > 1 && std::strcmp (argv[1], "sidechain") == 0;
    const double fs = 48000.0;
    const int block = 128;

    float values[params::count];
    for (int i = 0; i < params::count; ++i)
        values[i] = params::spec (i).defaultValue;
    if (cross)
    {
        values[params::mode] = float (params::ghost);
        values[params::morph] = 100.0f;
        values[params::mix] = 50.0f;
    }

    TriadicEngine engine;
    sousa::MeteringSnapshot meters;
    engine.setMeteringSnapshot (&meters);
    for (int i = 0; i < params::count; ++i)
        engine.setParameter (i, values[i]);
    engine.prepare (fs); // smoothers start at their targets: the run is deterministic

    const std::size_t total = std::size_t (fs * 1.2);
    std::vector<float> L (total, 0.0f), R (total, 0.0f), sL, sR;
    std::mt19937 rng (2026);
    std::normal_distribution<float> g (0.0f, 1.0f);
    if (! cross)
    {
        addPartials (L, R, fs, { 220.0, 275.0, 330.0 }, 8, 4);
        normalise (L, R, 0.125893); // -18 dBFS
        for (std::size_t i = 0; i < total; ++i) // breath: noise 30 dB under the triad
        {
            L[i] += 0.004f * g (rng);
            R[i] += 0.004f * g (rng);
        }
    }
    else
    {
        addPartials (L, R, fs, { 220.0, 261.63, 329.63, 392.0 }, 6, 7);
        normalise (L, R, 0.125893);
        sL.assign (total, 0.0f);
        sR.assign (total, 0.0f);
        float lp = 0.0f;
        for (std::size_t i = 0; i < total; ++i)
        {
            const double t = double (i) / fs;
            const double beat = std::fmod (t, 0.5), eighth = std::fmod (t, 0.25), bar = std::fmod (t, 1.0);
            const bool kick = bar < 0.5 ? true : false; // beats 1 and 3 (t mod 1 in [0, 0.5): kick at 0; [0.5, 1): snare at 0.5)
            float v = 0.0f;
            if (kick)
                v += float (0.8 * std::sin (2 * kPi * (50.0 * beat + 60.0 * 0.03 * (1.0 - std::exp (-beat / 0.03)))) * std::exp (-beat / 0.09));
            else
                v += float (0.5 * g (rng) * std::exp (-beat / 0.06) + 0.3 * std::sin (2 * kPi * 190.0 * beat) * std::exp (-beat / 0.05));
            lp += 0.85f * (g (rng) - lp);
            v += float (0.15 * (g (rng) - lp) * std::exp (-eighth / 0.015)); // closed hat (high-passed noise)
            sL[i] = v;
            sR[i] = v * 0.95f;
        }
    }

    TriadicTelemetryConsumer consumer;
    const std::size_t capture = std::size_t ((cross ? 1.02 : 0.60) * fs);
    TriadicTelemetryConsumer::View picked {};
    bool found = false;
    double now = 0.0, nextTick = 1.0 / 60.0;
    for (std::size_t pos = 0; pos + block <= total && ! found; pos += block)
    {
        engine.process (L.data() + pos, R.data() + pos, cross ? sL.data() + pos : nullptr, cross ? sR.data() + pos : nullptr, block);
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
    // Same order as TriadicTelemetryModel's entries.
    num (f, "sequence", fr.sequence);
    num (f, "sampleRate", fr.sampleRate);
    num (f, "operatorRate", fr.operatorRate);
    num (f, "latencySamples", fr.latencySamples);
    num (f, "windowMs", fr.windowMs);
    num (f, "oversampling", fr.oversampling);
    num (f, "mode", fr.mode);
    num (f, "effectiveMode", fr.effectiveMode);
    num (f, "alpha1", fr.alpha1);
    num (f, "alpha2", fr.alpha2);
    num (f, "alpha3", fr.alpha3);
    num (f, "morph", fr.morph);
    num (f, "resonance", fr.resonance);
    num (f, "law", fr.law);
    num (f, "lowCutHz", fr.lowCutHz);
    num (f, "mix", fr.mix);
    num (f, "width", fr.width);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "wetRms", fr.wetRms);
    num (f, "sidechainRms", fr.sidechainRms);
    num (f, "sidechainPeak", fr.sidechainPeak);
    num (f, "envelopeDb", fr.envelopeDb);
    num (f, "sidechainEnvDb", fr.sidechainEnvDb);
    num (f, "normGainDb", fr.normGainDb);
    num (f, "triadRatio", fr.triadRatio);
    num (f, "triadResonance", fr.triadResonance);
    num (f, "limiter", fr.limiter);
    num (f, "latencyMs", 1000.0 * double (fr.latencySamples) / double (fr.sampleRate));
    num (f, "bypassed", fr.bypassed);
    num (f, "sidechainConnected", fr.sidechainConnected);
    num (f, "sidechainActive", fr.sidechainActive);
    num (f, "sidechainFallback", fr.sidechainFallback);
    arr (f, "inputBands", fr.inputBands.data(), kBands);
    arr (f, "wetBands", fr.wetBands.data(), kBands);
    arr (f, "phantomBands", fr.phantomBands.data(), kBands);
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    float hz[kBands];
    for (std::size_t b = 0; b < kBands; ++b)
        hz[b] = float (kBandLowHz * std::pow (double (kBandHighHz) / kBandLowHz, (double (b) + 0.5) / double (kBands)));
    arr (f, "bandHz", hz, kBands, true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);

    int phantom = 0;
    for (float v : fr.phantomBands)
        phantom += v > 0.5f;
    std::fprintf (stderr, "%s: seq %u, mode %.0f (effective %.0f), alphas %.3f:%.3f:%.3f, triadResonance %.3f, wetRms %.4f, inRms %.4f, "
                          "sidechain %u/%u/%u, %d bands mostly phantom, normGain %.1f dB, limiter %.3f\n",
                  cross ? "sidechain" : "self", fr.sequence, double (fr.mode), double (fr.effectiveMode), double (fr.alpha1),
                  double (fr.alpha2), double (fr.alpha3), double (fr.triadResonance), double (fr.wetRms), double (fr.inputRms),
                  fr.sidechainConnected, fr.sidechainActive, fr.sidechainFallback, phantom, double (fr.normGainDb), double (fr.limiter));
    return 0;
}

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates the SALEM FRACTALIZER UI fixtures from real SalemEngine runs: the same engine and GUI telemetry consumer
// the plugin uses, so every `telemetry.*` name, array length and value range matches what the editor publishes
// (SalemTelemetryModel).
//
//   salem.models.json       Beta knob 1.7224 with Detent 100 %: the magnet holds beta exactly on Salem I (Family 153,
//                           x^4 - x^3 - x^2 - x + 1): integral quartic, the exact unit-circle constellation. Crush 60,
//                           Fold 45, Crystal 70, Root 220 Hz (A3), Ring 1.2 s, Spread 60, Mix 100.
//   salem_dust.models.json  Beta 1.7900 (no landmark within 0.049), Detent 0: diffuse 1-bit dust. Crush 85, Fold 55,
//                           Crystal 35, Ring 600 ms, Spread 40, Mix 100.
//   salem_lock.models.json  Beta knob 1.6184, Detent 100 % -> golden ratio (Pisot): the choir lattice genuinely locks
//                           (T-017 report, F3). Crush 50, Fold 60, Crystal 80, Ring 2 s, Spread 50, Mix 100.
//   Input (all): an A pad (A2 saw-ish + A3 + E4 partials, -14 dBFS) entering at 0.05 s with a kick at 0.40 s;
//   captured at the 60 Hz tick nearest 0.80 s.
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/salem_gen_models.cpp -o /tmp/salem_gen_models
//   /tmp/salem_gen_models salem plugins/salem_fractalizer/ui/salem.models.json
//   /tmp/salem_gen_models dust  plugins/salem_fractalizer/ui/salem_dust.models.json
//   /tmp/salem_gen_models lock  plugins/salem_fractalizer/ui/salem_lock.models.json

#include "plugins/salem_fractalizer/dsp/salem_engine.h"
#include "plugins/salem_fractalizer/source/salem_telemetry_consumer.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

using namespace sousa::salem;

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
    const std::string mode = argc > 1 ? argv[1] : "salem";
    const double fs = 48000.0;
    const int block = 128;

    float values[params::count];
    for (int i = 0; i < params::count; ++i)
        values[i] = params::spec (i).defaultValue;
    auto set = [&] (int i, float v) { values[i] = v; };
    if (mode == "dust")
    {
        set (params::beta, 1.79f);
        set (params::detent, 0.0f);
        set (params::crush, 85.0f);
        set (params::fold, 55.0f);
        set (params::crystal, 35.0f);
        set (params::ringMs, 600.0f);
        set (params::spread, 40.0f);
    }
    else if (mode == "lock")
    {
        set (params::beta, 1.6184f);
        set (params::detent, 100.0f);
        set (params::crush, 50.0f);
        set (params::fold, 60.0f);
        set (params::crystal, 80.0f);
        set (params::ringMs, 2000.0f);
        set (params::spread, 50.0f);
    }
    else
    {
        set (params::beta, 1.7224f);
        set (params::detent, 100.0f);
        set (params::crush, 60.0f);
        set (params::fold, 45.0f);
        set (params::crystal, 70.0f);
        set (params::ringMs, 1200.0f);
        set (params::spread, 60.0f);
    }
    set (params::rootHz, 220.0f);
    set (params::mix, 100.0f);
    set (params::outputDb, 0.0f);
    set (params::bypass, 0.0f);

    SalemEngine engine;
    sousa::MeteringSnapshot meters;
    engine.setMeteringSnapshot (&meters);
    for (int i = 0; i < params::count; ++i)
        engine.setParameter (i, values[i]);
    engine.prepare (fs); // smoothers start at their targets: the run is deterministic

    const std::size_t total = std::size_t (fs * 1.2);
    std::vector<float> L (total, 0.0f), R (total, 0.0f);
    const double onset = 0.05, kick = 0.40;
    for (std::size_t i = std::size_t (onset * fs); i < total; ++i)
    {
        const double t = double (i) / fs - onset;
        const double env = std::min (1.0, t / 0.03);
        double s = 0.0;
        for (int h = 1; h <= 12; ++h) // A2 saw-ish
            s += std::sin (2.0 * kPi * 110.0 * h * t) / h * 0.6;
        s += 0.5 * std::sin (2.0 * kPi * 220.0 * t) + 0.35 * std::sin (2.0 * kPi * 329.63 * t + 0.4);
        const double v = 0.2 * env * s * 0.55;
        L[i] = float (v);
        R[i] = float (0.9 * v + 0.02 * std::sin (2.0 * kPi * 0.7 * t) * v);
    }
    for (std::size_t i = std::size_t (kick * fs); i < total; ++i)
    {
        const double t = double (i) / fs - kick;
        const double f = 45.0 + 110.0 * std::exp (-t / 0.03);
        const float v = float (0.45 * std::exp (-t / 0.12) * std::sin (2.0 * kPi * f * t));
        L[i] += v;
        R[i] += v;
    }

    SalemTelemetryConsumer consumer;
    const std::size_t capture = std::size_t (0.80 * fs);
    SalemTelemetryConsumer::View picked {};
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
        std::fprintf (f, "    \"%s\": %.8g%s\n", params::spec (i).id, double (values[i]), i + 1 < params::count ? "," : "");
    std::fprintf (f, "  },\n  \"telemetry\": {\n");
    // Same order as SalemTelemetryModel's entries.
    num (f, "sequence", fr.sequence);
    num (f, "sampleRate", fr.sampleRate);
    num (f, "latencySamples", fr.latencySamples);
    num (f, "oversampling", fr.oversampling);
    num (f, "betaKnob", fr.betaKnob);
    num (f, "beta", fr.beta);
    num (f, "lambda", fr.lambda);
    num (f, "detent", fr.detent);
    num (f, "crush", fr.crush);
    num (f, "fold", fr.fold);
    num (f, "foldDepth", fr.foldDepth);
    num (f, "crystal", fr.crystal);
    num (f, "rootHz", fr.rootHz);
    num (f, "ringMs", fr.ringMs);
    num (f, "spread", fr.spread);
    num (f, "mix", fr.mix);
    num (f, "landmarkIndex", fr.landmarkIndex);
    num (f, "landmarkBeta", fr.landmarkBeta);
    num (f, "landmarkClass", fr.landmarkClass);
    num (f, "landmarkOffset", fr.landmarkOffset);
    num (f, "lock", fr.lock);
    num (f, "captured", fr.captured);
    num (f, "quarticA", fr.quarticA);
    num (f, "quarticB", fr.quarticB);
    num (f, "salemResidual", fr.salemResidual);
    num (f, "cosTheta", fr.cosTheta);
    num (f, "theta", fr.theta);
    num (f, "bitDensity", fr.bitDensity);
    num (f, "dustRms", fr.dustRms);
    num (f, "dustDb", fr.dustDb);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "wetRms", fr.wetRms);
    num (f, "wetDb", fr.wetDb);
    num (f, "bypassed", fr.bypassed);
    arr (f, "rootRe", fr.rootRe.data(), fr.rootRe.size());
    arr (f, "rootIm", fr.rootIm.data(), fr.rootIm.size());
    arr (f, "voiceHz", fr.voiceHz.data(), fr.voiceHz.size());
    arr (f, "voiceLevel", fr.voiceLevel.data(), fr.voiceLevel.size());
    arr (f, "spectrum", fr.spectrum.data(), fr.spectrum.size());
    arr (f, "histogram", fr.histogram.data(), fr.histogram.size());
    arr (f, "foldCurve", fr.foldCurve.data(), fr.foldCurve.size());
    arr (f, "bits", picked.bits.data(), picked.bits.size());
    arr (f, "wetHistory", picked.wetHistory.data(), picked.wetHistory.size());
    arr (f, "betaHistory", picked.betaHistory.data(), picked.betaHistory.size());
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    float lb[kNumLandmarks], lc[kNumLandmarks], cr[kNumLandmarks];
    for (int i = 0; i < kNumLandmarks; ++i)
    {
        lb[i] = float (kLandmarks[std::size_t (i)].beta);
        lc[i] = float (int (kLandmarks[std::size_t (i)].kind));
        cr[i] = float (captureRadius (i));
    }
    arr (f, "landmarkBetas", lb, std::size_t (kNumLandmarks));
    arr (f, "landmarkClasses", lc, std::size_t (kNumLandmarks));
    std::fprintf (f, "    \"landmarkNames\": [");
    for (int i = 0; i < kNumLandmarks; ++i)
        std::fprintf (f, "%s\"%s\"", i ? ", " : "", kLandmarks[std::size_t (i)].name);
    std::fprintf (f, "],\n");
    arr (f, "captureRadii", cr, std::size_t (kNumLandmarks));
    float hz[kSpectrumBands];
    for (std::size_t b = 0; b < kSpectrumBands; ++b)
        hz[b] = float (kSpectrumLoHz * std::pow (double (kSpectrumHiHz) / kSpectrumLoHz, (double (b) + 0.5) / double (kSpectrumBands)));
    arr (f, "spectrumHz", hz, kSpectrumBands, true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);

    int lit = 0;
    for (float v : fr.spectrum)
        lit += v > 0.5f;
    std::fprintf (stderr, "%s: seq %u, beta %.7f (knob %.4f), landmark %d (%s) class %d lock %.2f captured %.0f, quartic a %.4f b %.6f residual %.2e, "
                          "theta %.4f, bits %.3f, dust %.1f dB, wet %.1f dB, in %.4f, %d/48 bands > 0.5, voices %u\n",
                  mode.c_str(), fr.sequence, double (fr.beta), double (fr.betaKnob), int (fr.landmarkIndex),
                  kLandmarks[std::size_t (fr.landmarkIndex)].name, int (fr.landmarkClass), double (fr.lock), double (fr.captured),
                  double (fr.quarticA), double (fr.quarticB), double (fr.salemResidual), double (fr.theta), double (fr.bitDensity),
                  double (fr.dustDb), double (fr.wetDb), double (fr.inputRms), lit, picked.activeVoiceOrModeCount);
    return 0;
}

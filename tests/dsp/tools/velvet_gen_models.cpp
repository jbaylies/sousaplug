// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates the VELVET TORUS UI fixtures from real VelvetEngine runs: the same engine and GUI telemetry consumer the
// plugin uses, so every `telemetry.*` name, array length and value range matches what the editor publishes
// (VelvetTelemetryModel).
//
//   velvet.models.json        Lush stereo ensemble, pitch-locked: Rate 0.6 Hz, Depth 60, Diffusion 70, Size 40, Cloud 0,
//                             Tone 12 kHz, Width 120, Bass Lock 90 Hz, Mix 100 (pitchLock 2 = exact: pure AM).
//   velvet_cloud.models.json  Deep velvet feedback cloud: Rate 0.3 Hz, Depth 40, Diffusion 90, Size 80, Cloud 85,
//                             Tone 7 kHz, Width 140, Bass Lock 120 Hz, Mix 45 (pitchLock 0: the loop adds bounded PM).
//   Input (both): a piano-like C major chord (C3 E3 G3 C4 E4, 10 inharmonic partials, exponential decays) struck at
//   0.05 s and an A4 pluck at 0.60 s; captured at the 60 Hz tick nearest 0.90 s (ensemble) / 1.60 s (cloud tail).
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/velvet_gen_models.cpp -o /tmp/velvet_gen_models
//   /tmp/velvet_gen_models velvet plugins/velvet_torus/ui/velvet.models.json
//   /tmp/velvet_gen_models cloud  plugins/velvet_torus/ui/velvet_cloud.models.json

#include "plugins/velvet_torus/dsp/velvet_engine.h"
#include "plugins/velvet_torus/source/velvet_telemetry_consumer.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

using namespace sousa::velvet;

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
    const std::string mode = argc > 1 ? argv[1] : "velvet";
    const bool cloud = mode == "cloud";
    const double fs = 48000.0;
    const int block = 128;

    float values[params::count];
    for (int i = 0; i < params::count; ++i)
        values[i] = params::spec (i).defaultValue;
    auto set = [&] (int i, float v) { values[i] = v; };
    if (cloud)
    {
        set (params::rate, 0.3f);
        set (params::depth, 40.0f);
        set (params::diffusion, 90.0f);
        set (params::size, 80.0f);
        set (params::cloud, 85.0f);
        set (params::toneHz, 7000.0f);
        set (params::width, 140.0f);
        set (params::bassLockHz, 120.0f);
        set (params::mix, 45.0f);
    }
    else
    {
        set (params::rate, 0.6f);
        set (params::depth, 60.0f);
        set (params::diffusion, 70.0f);
        set (params::size, 40.0f);
        set (params::cloud, 0.0f);
        set (params::toneHz, 12000.0f);
        set (params::width, 120.0f);
        set (params::bassLockHz, 90.0f);
        set (params::mix, 100.0f);
    }
    set (params::outputDb, 0.0f);
    set (params::bypass, 0.0f);

    VelvetEngine engine;
    sousa::MeteringSnapshot meters;
    engine.setMeteringSnapshot (&meters);
    for (int i = 0; i < params::count; ++i)
        engine.setParameter (i, values[i]);
    engine.prepare (fs); // smoothers start at their targets; the torus starts at its fixed points: deterministic

    const double captureAt = cloud ? 1.60 : 0.90;
    const std::size_t total = std::size_t (fs * (captureAt + 0.2));
    std::vector<float> L (total, 0.0f), R (total, 0.0f);
    const double chord[5] = { 130.81, 164.81, 196.00, 261.63, 329.63 };
    const double strike = 0.05, pluck = 0.60, B = 0.0004;
    for (int nIdx = 0; nIdx < 5; ++nIdx)
        for (int h = 1; h <= 10; ++h)
        {
            const double f = chord[nIdx] * h * std::sqrt (1.0 + B * h * h);
            const double a = 0.05 / (1.0 + 0.5 * (h - 1)) ;
            const double tau = 2.5 / (1.0 + 0.35 * (h - 1));
            const double pan = 0.5 + 0.35 * std::sin (1.3 * nIdx + 0.2 * h);
            for (std::size_t i = std::size_t (strike * fs); i < total; ++i)
            {
                const double t = double (i) / fs - strike;
                const double v = a * std::exp (-t / tau) * std::min (1.0, t / 0.002) * std::sin (2.0 * kPi * f * t + 0.3 * h);
                L[i] += float (v * (1.0 - 0.5 * pan));
                R[i] += float (v * (0.5 + 0.5 * pan));
            }
        }
    for (std::size_t i = std::size_t (pluck * fs); i < total; ++i)
    {
        const double t = double (i) / fs - pluck;
        double v = 0.0;
        for (int h = 1; h <= 6; ++h)
            v += std::sin (2.0 * kPi * 440.0 * h * t) / (h * h);
        v *= 0.12 * std::exp (-t / 0.35);
        L[i] += float (v * 0.7);
        R[i] += float (v * 0.9);
    }

    VelvetTelemetryConsumer consumer;
    const std::size_t capture = std::size_t (captureAt * fs);
    VelvetTelemetryConsumer::View picked {};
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
    // Same order as VelvetTelemetryModel's entries.
    num (f, "sequence", fr.sequence);
    num (f, "sampleRate", fr.sampleRate);
    num (f, "latencySamples", fr.latencySamples);
    num (f, "rate", fr.rate);
    num (f, "tickHz", fr.tickHz);
    num (f, "depth", fr.depth);
    num (f, "diffusion", fr.diffusion);
    num (f, "size", fr.size);
    num (f, "cloud", fr.cloud);
    num (f, "toneHz", fr.toneHz);
    num (f, "width", fr.width);
    num (f, "bassLockHz", fr.bassLockHz);
    num (f, "mix", fr.mix);
    num (f, "mapSteps", fr.mapSteps);
    num (f, "loopGain", fr.loopGain);
    num (f, "rt60", fr.rt60);
    num (f, "butterflyGain", fr.butterflyGain);
    num (f, "spreadLines", fr.spreadLines);
    num (f, "centreMs", fr.centreMs);
    num (f, "spanLoMs", fr.spanLoMs);
    num (f, "spanHiMs", fr.spanHiMs);
    num (f, "fading", fr.fading);
    num (f, "phaseError", fr.phaseError);
    num (f, "pitchLock", fr.pitchLock);
    num (f, "wetCorrelation", fr.wetCorrelation);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "wetRms", fr.wetRms);
    num (f, "wetDb", fr.wetDb);
    num (f, "bypassed", fr.bypassed);
    arr (f, "torusTheta", fr.torusTheta.data(), fr.torusTheta.size());
    arr (f, "torusU", fr.torusU.data(), fr.torusU.size());
    arr (f, "torusA", fr.torusA.data(), fr.torusA.size());
    arr (f, "trailTheta", fr.trailTheta.data(), fr.trailTheta.size());
    arr (f, "trailU", fr.trailU.data(), fr.trailU.size());
    arr (f, "trailA", fr.trailA.data(), fr.trailA.size());
    arr (f, "angles", fr.angles.data(), fr.angles.size());
    arr (f, "stageSwap", fr.stageSwap.data(), fr.stageSwap.size());
    arr (f, "tapL", fr.tapL.data(), fr.tapL.size());
    arr (f, "tapR", fr.tapR.data(), fr.tapR.size());
    arr (f, "offsetMs", fr.offsetMs.data(), fr.offsetMs.size());
    arr (f, "probeAmp", fr.probeAmp.data(), fr.probeAmp.size());
    arr (f, "spectrum", fr.spectrum.data(), fr.spectrum.size());
    arr (f, "wetHistory", picked.wetHistory.data(), picked.wetHistory.size());
    arr (f, "ampHistory", picked.ampHistory.data(), picked.ampHistory.size());
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    arr (f, "probeHz", kProbeHz.data(), kProbeHz.size());
    float hz[kSpectrumBands];
    for (std::size_t b = 0; b < kSpectrumBands; ++b)
        hz[b] = float (kSpectrumLoHz * std::pow (double (kSpectrumHiHz) / kSpectrumLoHz, (double (b) + 0.5) / double (kSpectrumBands)));
    arr (f, "spectrumHz", hz, kSpectrumBands);
    float lo[kRotations], hi[kRotations];
    for (int s = 0; s < kStages; ++s)
        for (int p = 0; p < kPairsPerStage; ++p)
        {
            lo[s * kPairsPerStage + p] = float (pairLow (s, p));
            hi[s * kPairsPerStage + p] = float (pairLow (s, p) | (1 << s));
        }
    arr (f, "pairLo", lo, std::size_t (kRotations));
    arr (f, "pairHi", hi, std::size_t (kRotations), true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);

    int lit = 0;
    for (float v : fr.spectrum)
        lit += v > 0.5f;
    std::fprintf (stderr, "%s: seq %u, steps %.0f, tick %.2f Hz, spread %.1f lines, stageSwap %.2f/%.2f/%.2f/%.2f/%.2f, centre %.2f ms span %.2f..%.2f, "
                          "loop %.3f rt60 %.2f s, bfGain %.6f, phaseErr %.1e, lock %.0f, corr %.3f, wet %.1f dB, %d/48 bands > 0.5, A440 %.3f\n",
                  mode.c_str(), fr.sequence, double (fr.mapSteps), double (fr.tickHz), double (fr.spreadLines), double (fr.stageSwap[0]),
                  double (fr.stageSwap[1]), double (fr.stageSwap[2]), double (fr.stageSwap[3]), double (fr.stageSwap[4]), double (fr.centreMs),
                  double (fr.spanLoMs), double (fr.spanHiMs), double (fr.loopGain), double (fr.rt60), double (fr.butterflyGain),
                  double (fr.phaseError), double (fr.pitchLock), double (fr.wetCorrelation), double (fr.wetDb), lit, double (fr.probeAmp[3]));
    return 0;
}

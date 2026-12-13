// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Generates plugins/phantom_transient/ui/phantom.models.json (and phantom_grain.models.json) from a real
// PhantomProcessorCore run: the same engine, kernel worker and GUI telemetry consumer the plugin uses, so
// every `telemetry.*` name, array length and value range matches what the editor publishes.
//
//   phantom.models.json        contract defaults (Fall, 5 ms, 80 Hz, Linked, 0 dB, bypass 0), a snare hit
//   phantom_grain.models.json  Littlewood Grain, 21 ms, M/S Wide, -1.5 dB: the coloured character mode
//
// The captured presentation is the 60 Hz tick where the hit's onset sits ~40 % into the 2048-sample scope.
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/tools/phantom_gen_models.cpp -o /tmp/phantom_gen_models
//   /tmp/phantom_gen_models default plugins/phantom_transient/ui/phantom.models.json
//   /tmp/phantom_gen_models grain   plugins/phantom_transient/ui/phantom_grain.models.json

#include "plugins/phantom_transient/dsp/phantom_processor_core.h"
#include "plugins/phantom_transient/source/phantom_telemetry_consumer.h"

#include <cstdio>
#include <cstring>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace sousa::phantom;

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
    const bool grain = argc > 1 && std::strcmp (argv[1], "grain") == 0;
    const double fs = 48000.0;
    const int block = 256;

    PhantomProcessorCore core;
    const float values[params::count] = { grain ? 3.0f : 0.0f, grain ? 21.0f : 5.0f, 80.0f, grain ? 1.0f : 0.0f, grain ? -1.5f : 0.0f, 0.0f };
    for (int i = 0; i < params::count; ++i)
        core.setParameter (i, values[i]);
    core.prepare (fs, block); // designs the kernel synchronously; parameters never change, so the run is deterministic

    PhantomTelemetryConsumer consumer;
    auto fetch = [&] (std::uint32_t gen, KernelResponse& r) { return core.getWorker().getResponse (gen, r); };

    // Snare: 190 Hz body + band-limited noise + 2 ms crack, stereo-decorrelated noise (shows M/S Wide).
    std::mt19937 rng (2026);
    std::normal_distribution<float> g (0.0f, 1.0f);
    const std::size_t onset = 9600, total = onset + 4096;
    std::vector<float> L (total, 0.0f), R (total, 0.0f);
    float lpL = 0.0f, lpR = 0.0f;
    for (std::size_t i = onset; i < total; ++i)
    {
        const double t = double (i - onset) / fs;
        const float body = float (0.55 * std::sin (2.0 * std::numbers::pi * 190.0 * t) * std::exp (-t / 0.045));
        const float env = float (std::exp (-t / 0.012));
        const float crack = t < 0.002 ? float (0.6 * (1.0 - t / 0.002)) : 0.0f;
        lpL += 0.6f * (g (rng) - lpL);
        lpR += 0.6f * (g (rng) - lpR);
        L[i] = body + 0.30f * env * lpL + crack;
        R[i] = body + 0.30f * env * lpR + crack;
    }

    const std::size_t capture = onset + std::size_t (0.6 * PhantomTelemetryConsumer::kScopePoints * 8); // onset 40 % in
    PhantomTelemetryConsumer::View picked {};
    bool found = false;
    double now = 0.0;
    for (std::size_t pos = 0; pos + block <= total && ! found; pos += block)
    {
        core.process (L.data() + pos, R.data() + pos, block, false);
        now += double (block) / fs;
        consumer.tick (core.telemetry(), &core.getMetering(), now, fetch);
        if (pos + block >= capture)
        {
            picked = consumer.getView();
            found = picked.hasKernel && picked.scopeCount == PhantomTelemetryConsumer::kScopePoints;
        }
    }
    if (! found)
    {
        std::fprintf (stderr, "no complete presentation captured\n");
        return 1;
    }

    FILE* f = argc > 2 ? std::fopen (argv[2], "w") : stdout;
    if (f == nullptr)
        return 1;
    const auto& fr = picked.frame;
    const auto& k = picked.kernel;
    constexpr auto kp = std::size_t (KernelResponse::kPoints);
    constexpr auto sp = std::size_t (PhantomTelemetryConsumer::kScopePoints);

    std::fprintf (f, "{\n  \"params\": {\n");
    std::fprintf (f, "    \"shape\": %g,\n    \"smear_ms\": %g,\n    \"focus_hz\": %g,\n    \"stereo\": %g,\n    \"output_db\": %g,\n    \"bypass\": %g\n",
                  double (values[0]), double (values[1]), double (values[2]), double (values[3]), double (values[4]), double (values[5]));
    std::fprintf (f, "  },\n  \"telemetry\": {\n");
    num (f, "sequence", fr.sequence);
    num (f, "kernelGeneration", fr.kernelGeneration);
    num (f, "sampleRate", fr.sampleRate);
    num (f, "smearMs", fr.smearMs);
    num (f, "fade", fr.fade);
    num (f, "inputPeak", fr.inputPeak);
    num (f, "outputPeak", fr.outputPeak);
    num (f, "inputRms", fr.inputRms);
    num (f, "outputRms", fr.outputRms);
    num (f, "peakReductionDb", fr.peakReductionDb);
    num (f, "shape", fr.shape);
    num (f, "stereo", fr.stereo);
    num (f, "bypassed", fr.bypassed);
    arr (f, "inMin", fr.inMin.data(), kTracePoints);
    arr (f, "inMax", fr.inMax.data(), kTracePoints);
    arr (f, "outMin", fr.outMin.data(), kTracePoints);
    arr (f, "outMax", fr.outMax.data(), kTracePoints);
    num (f, "inputPeakL", picked.inputPeakL);
    num (f, "inputPeakR", picked.inputPeakR);
    num (f, "outputPeakL", picked.outputPeakL);
    num (f, "outputPeakR", picked.outputPeakR);
    num (f, "activeVoiceOrModeCount", picked.activeVoiceOrModeCount);
    std::fprintf (f, "    \"live\": %s,\n", picked.live ? "true" : "false");
    num (f, "scopeCount", picked.scopeCount);
    arr (f, "scopeInMin", picked.scopeInMin.data(), sp);
    arr (f, "scopeInMax", picked.scopeInMax.data(), sp);
    arr (f, "scopeOutMin", picked.scopeOutMin.data(), sp);
    arr (f, "scopeOutMax", picked.scopeOutMax.data(), sp);
    num (f, "kernelShownGeneration", picked.kernelGeneration);
    num (f, "kernelTaps", k.taps);
    num (f, "kernelRippleMaxDb", k.rippleMaxDb);
    num (f, "kernelRippleMinDb", k.rippleMinDb);
    num (f, "kernelDiracPeakDb", k.diracPeakDb);
    arr (f, "kernelFreqHz", k.freqHz, kp);
    arr (f, "kernelMagDb", k.magDb, kp);
    arr (f, "kernelGroupDelayMs", k.groupDelayMs, kp, true);
    std::fprintf (f, "  }\n}\n");
    if (f != stdout)
        std::fclose (f);

    std::fprintf (stderr, "%s: seq %u gen %u taps %u smear %.2f ms, peak in %.3f out %.3f (reduction %.2f dB), ripple %+.4f/%+.4f dB\n",
                  grain ? "grain" : "default", fr.sequence, fr.kernelGeneration, k.taps, double (fr.smearMs), double (fr.inputPeak),
                  double (fr.outputPeak), double (fr.peakReductionDb), double (k.rippleMinDb), double (k.rippleMaxDb));
    return 0;
}

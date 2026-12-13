// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION engine / chord allocator / parameter contract validation harness (T-005).
// Framework-free: exercises exactly the code IgnitionProcessor runs, without YUP.
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//       tests/dsp/ignition_engine_validation.cpp -o /tmp/ignition_engine_validation
//   /tmp/ignition_engine_validation            # all sections
//   /tmp/ignition_engine_validation E4 E9      # selected sections
//
// E1  parameter contract table (HostIDs, IDs, ranges, defaults, skew, text round trip)
// E2  chord allocator (Root+Scale pools, fixture voicing, layers, folding, held notes)
// E3  focus voice selector (hold time, hysteresis, range)
// E4  host-block-size invariance with sample-accurate automation + MIDI (bit-identical)
// E5  Mix / Bypass: exact dry paths, 10 ms click-free crossfade, DSP suspended while bypassed
// E6  Mode switch: 20 ms wet crossfade, no step discontinuity
// E7  MIDI held-note chords, latch on release, Root+Scale fallback
// E8  telemetry cadence, focus within frames, MeteringSnapshot
// E9  stress: random automation + hostile input, no NaN/Inf, bounded output
// E10 real-time safety: zero heap allocations inside process()
// E11 GUI telemetry consumer (ignition_telemetry_consumer.h): drain bound, accumulation, history, liveness

#include "plugins/ignition/dsp/ignition_engine.h"
#include "plugins/ignition/source/ignition_telemetry_consumer.h"
#include "tests/dsp/dsp_test_util.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <random>
#include <set>
#include <string>
#include <vector>

// ---- allocation counter (E10) -------------------------------------------------------------------
namespace
{
std::atomic<long> gAllocations { 0 };
}

void* operator new (std::size_t n)
{
    gAllocations.fetch_add (1, std::memory_order_relaxed);
    if (void* ptr = std::malloc (n == 0 ? 1 : n))
        return ptr;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* ptr) noexcept { std::free (ptr); }
void operator delete[] (void* ptr) noexcept { std::free (ptr); }
void operator delete (void* ptr, std::size_t) noexcept { std::free (ptr); }
void operator delete[] (void* ptr, std::size_t) noexcept { std::free (ptr); }

namespace
{
using namespace sousa::ignition;
using sousa::test::db;
using sousa::test::kPi;
namespace P = sousa::ignition::params;

/// One sample-accurate event at an absolute sample position: a parameter value or a MIDI message.
struct Event
{
    long pos;
    int param;        ///< -1 for MIDI
    float value;
    std::uint8_t midi[3];
};

/// Mirrors IgnitionProcessor::processBlock: split the host block at event offsets, apply events in order.
void runEngine (IgnitionEngine& e, const std::vector<float>& inL, const std::vector<float>& inR, std::vector<float>& outL,
                std::vector<float>& outR, int block, const std::vector<Event>& events, bool hostBypass = false)
{
    const long N = long (inL.size());
    outL = inL;
    outR = inR;
    std::size_t ev = 0;
    for (long start = 0; start < N; start += block)
    {
        const long end = std::min (N, start + block);
        long pos = start;
        while (pos < end)
        {
            while (ev < events.size() && events[ev].pos <= pos)
            {
                const auto& x = events[ev++];
                if (x.param >= 0)
                    e.setParameter (x.param, x.value);
                else
                    e.handleMidi (x.midi, 3);
            }
            const long next = (ev < events.size()) ? std::min (end, std::max (pos, events[ev].pos)) : end;
            const long stop = next > pos ? next : end;
            e.process (&outL[std::size_t (pos)], &outR[std::size_t (pos)], int (stop - pos), hostBypass);
            pos = stop;
        }
    }
}

std::vector<float> chordInput (double fs, long N, double amp, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<double> g (0.0, 1.0);
    std::vector<float> x (static_cast<std::size_t> (N));
    const double fA = 65.406, fB = 98.0, fC = 155.56;
    for (long n = 0; n < N; ++n)
    {
        const double t = double (n) / fs;
        double v = amp * (std::sin (2 * kPi * fA * t) + 0.7 * std::sin (2 * kPi * fB * t) + 0.5 * std::sin (2 * kPi * fC * t)) / 2.2;
        if ((n / 4800) % 5 == 0)
            v += 0.05 * g (rng);
        x[std::size_t (n)] = float (v);
    }
    return x;
}

IgnitionEngine& freshEngine (std::unique_ptr<IgnitionEngine>& holder, double fs)
{
    holder = std::make_unique<IgnitionEngine>();
    holder->prepare (fs);
    return *holder;
}

// ---------------------------------------------------------------------------------------------
// E1
// ---------------------------------------------------------------------------------------------
void testContract()
{
    std::printf ("\n[E1] Parameter contract (ADR-006, HostID 1-16)\n");
    std::set<std::uint32_t> hostIds;
    std::set<std::string> ids;
    for (int i = 0; i < P::count; ++i)
    {
        const auto& s = P::spec (i);
        hostIds.insert (s.hostId);
        ids.insert (s.id);
        CHECK (s.hostId == std::uint32_t (i + 1), "%s: HostID %u at index %d", s.id, s.hostId, i);
        CHECK (s.minValue < s.maxValue && s.defaultValue >= s.minValue && s.defaultValue <= s.maxValue, "%s range/default", s.id);
        CHECK (P::legalise (i, s.defaultValue) == s.defaultValue, "%s default not legal", s.id);
        if (s.format == P::Format::choice)
            CHECK (s.numChoices == int (s.maxValue) + 1 && s.minValue == 0.0f && s.interval == 1.0f, "%s choices", s.id);
    }
    CHECK (hostIds.size() == 16 && ids.size() == 16, "duplicate HostID or string ID");

    // Locked string IDs and defaults (IGNITION_UI_SPEC parameter table, YUI bindings params.<id>).
    const char* expectId[] = { "mode", "freq", "ignite_db", "hysteresis", "bloom", "quench", "color", "output_db",
                               "mix", "voices", "chord_source", "chord_root", "chord_scale", "chord_octave",
                               "chord_spread", "bypass" };
    const float expectDef[] = { 0, 110, -24, 50, 0.03f, 0, 25, 0, 100, 6, 0, 0, 3, 2, 2, 0 };
    bool idsOk = true, defOk = true;
    for (int i = 0; i < P::count; ++i)
    {
        idsOk = idsOk && std::strcmp (P::spec (i).id, expectId[i]) == 0;
        defOk = defOk && P::spec (i).defaultValue == expectDef[i];
    }
    CHECK (idsOk, "string IDs differ from the locked contract");
    CHECK (defOk, "defaults differ from the locked contract");
    CHECK (std::strcmp (P::kScaleChoices[3], "Min7") == 0 && P::kNumScales == 8, "scale order");

    // Skew: centre value at normalised 0.5 (yup::NormalisableRange power-skew convention).
    for (int i : { int (P::freq), int (P::bloom) })
    {
        const auto& s = P::spec (i);
        const double k = P::skewFactor (s);
        const double prop = (double (s.skewCentre) - s.minValue) / (double (s.maxValue) - s.minValue);
        const double norm = std::pow (prop, k);
        std::printf ("  %-6s skew = %.4f (centre %.4g -> normalised %.6f)\n", s.id, k, double (s.skewCentre), norm);
        CHECK (std::abs (norm - 0.5) < 1e-5, "%s skew centre", s.id);
    }

    // Text round trip (host display strings and YUI edit()).
    int bad = 0;
    for (int i = 0; i < P::count; ++i)
    {
        const auto& s = P::spec (i);
        for (int k = 0; k <= 20; ++k)
        {
            const float v = P::legalise (i, s.minValue + (s.maxValue - s.minValue) * float (k) / 20.0f);
            const auto text = P::formatValue (i, v);
            float back = -1e9f;
            const bool ok = P::parseValue (i, text, back);
            // Display rounding: Hz 0.1 / 1, dB 0.1, % 1, mu 0.001.
            const float tol = s.format == P::Format::hz ? (v < 1000 ? 0.051f : 0.51f)
                              : s.format == P::Format::percent ? 0.51f
                              : s.format == P::Format::mu      ? 0.00051f
                              : (s.format == P::Format::db || s.format == P::Format::dbfs) ? 0.051f
                                                                                          : 0.0f;
            if (! ok || std::abs (back - v) > tol)
            {
                if (bad++ < 5)
                    std::printf ("  round trip %s: %g -> \"%s\" -> %g\n", s.id, double (v), text.c_str(), double (back));
            }
        }
    }
    CHECK (bad == 0, "%d text round-trip failures", bad);
    float v = 0;
    CHECK (P::parseValue (P::freq, "1.2k", v) && v == 1200.0f, "1.2k");
    CHECK (P::parseValue (P::chordSource, "MIDI", v) && v == 0.0f, "MIDI short form");
    CHECK (P::parseValue (P::chordScale, "min7", v) && v == 3.0f, "case-insensitive choice");
    CHECK (P::parseValue (P::mix, "150%", v) && v == 100.0f, "clamp on parse");
    CHECK (! P::parseValue (P::outputDb, "loud", v), "garbage rejected");
    std::printf ("  freq 110 -> \"%s\", 1234.5 -> \"%s\", ignite -24 -> \"%s\", bloom -> \"%s\", spread -> \"%s\"\n",
                 P::formatValue (P::freq, 110).c_str(), P::formatValue (P::freq, 1234.5f).c_str(),
                 P::formatValue (P::igniteDb, -24).c_str(), P::formatValue (P::bloom, 0.03f).c_str(),
                 P::formatValue (P::chordSpread, 2).c_str());
}

// ---------------------------------------------------------------------------------------------
// E2
// ---------------------------------------------------------------------------------------------
void testAllocator()
{
    std::printf ("\n[E2] Chord allocator\n");
    NotePool pool;
    std::array<double, kMaxVoices> hz {};

    buildRecipePool (0, 3, 2, 2, pool); // C Min7, octave 2, spread 2
    CHECK (pool.size == 8, "Min7 x 2 octaves pool size %d", pool.size);
    allocateVoices (pool, 6, 48000.0, hz);
    const double fixture[] = { 65.4064, 77.7818, 97.9989, 116.541, 130.813, 155.563 }; // ignition.models.json
    bool fx = true;
    for (int v = 0; v < 6; ++v)
        fx = fx && std::abs (hz[std::size_t (v)] - fixture[v]) < 0.001;
    std::printf ("  C Min7 oct 2 spread 2, 6 voices: %.3f %.3f %.3f %.3f %.3f %.3f Hz\n", hz[0], hz[1], hz[2], hz[3], hz[4], hz[5]);
    CHECK (fx, "voicing differs from ignition.models.json fixture");

    const int sizes[] = { 3, 3, 4, 4, 7, 7, 5, 12 };
    bool sizesOk = true;
    for (int sc = 0; sc < 8; ++sc)
        for (int sp = 1; sp <= 4; ++sp)
        {
            buildRecipePool (5, sc, 3, sp, pool);
            sizesOk = sizesOk && pool.size == sizes[sc] * sp;
            for (int k = 1; k < pool.size; ++k)
                sizesOk = sizesOk && pool.notes[std::size_t (k)] > pool.notes[std::size_t (k - 1)];
        }
    CHECK (sizesOk, "pool sizes / ascending order");

    // Layers: C Maj triad from octave 4 (C4 = MIDI 60), spread 1 (3 notes), 9 voices -> layers 0, +3c, -3c.
    buildRecipePool (0, 0, 4, 1, pool);
    allocateVoices (pool, 9, 48000.0, hz);
    const double c4 = midiToHz (60);
    const double up = 1200.0 * std::log2 (hz[3] / c4), dn = 1200.0 * std::log2 (hz[6] / c4);
    std::printf ("  Maj oct 4 spread 1, 9 voices: voice 0 = %.3f Hz, voice 3 = C4 %+.2f c, voice 6 = C4 %+.2f c\n", hz[0], up, dn);
    CHECK (std::abs (hz[0] - c4) < 1e-9 && std::abs (up - 3.0) < 1e-6 && std::abs (dn + 3.0) < 1e-6, "layer detune");

    // Range folding: extremes at 48 kHz and 22.05 kHz.
    bool foldOk = true;
    for (double fs : { 22050.0, 44100.0, 48000.0, 96000.0 })
        for (int oct : { 0, 6 })
        {
            buildRecipePool (11, 7, oct, 4, pool);
            allocateVoices (pool, 24, fs, hz);
            for (int v = 0; v < 24; ++v)
                foldOk = foldOk && hz[std::size_t (v)] >= kMinHz && hz[std::size_t (v)] <= maxVoiceHz (fs) * (1 + 1e-12);
        }
    CHECK (foldOk, "folded frequencies out of [20 Hz, min(16 kHz, 0.45 fs)]");
    buildRecipePool (0, 0, 0, 1, pool); // C0 = 16.35 Hz -> folded up to C1
    allocateVoices (pool, 1, 48000.0, hz);
    CHECK (std::abs (hz[0] - midiToHz (24)) < 1e-9, "C0 folds to C1 (%.3f)", hz[0]);

    // Held notes: multi-channel counting, ascending collection.
    HeldNotes h;
    CHECK (h.empty(), "empty");
    CHECK (h.noteOn (67) && h.noteOn (60) && h.noteOn (64), "note on changes");
    CHECK (! h.noteOn (60), "second channel same key: no set change");
    CHECK (! h.noteOff (60), "one of two note-offs: still held");
    buildHeldPool (h, pool);
    CHECK (pool.size == 3 && pool.notes[0] == 60 && pool.notes[1] == 64 && pool.notes[2] == 67, "held pool");
    CHECK (h.noteOff (60) && ! h.noteOff (60) && ! h.noteOn (200), "note off / out of range");
}

// ---------------------------------------------------------------------------------------------
// E3
// ---------------------------------------------------------------------------------------------
void testFocus()
{
    std::printf ("\n[E3] Focus voice selector\n");
    FocusVoiceSelector f;
    float r[24] {};
    auto rad = [&] (int v) { return r[v]; };
    r[0] = 0.0f;
    r[5] = 0.8f;
    int frames = 0;
    while (f.update (rad, 6, 38) != 5 && frames < 100)
        ++frames;
    std::printf ("  silent focus -> voice 5 after %d frames (hold 38 = 200 ms at 48 kHz)\n", frames + 1);
    CHECK (frames + 1 == 38, "hold time");
    r[2] = 1.0f; // only 1.25x the focus: no switch
    for (int k = 0; k < 100; ++k)
        f.update (rad, 6, 38);
    CHECK (f.current() == 5, "hysteresis: 1.25x does not steal focus");
    r[2] = 1.3f;
    r[5] = 0.8f;
    for (int k = 0; k < 20; ++k)
        f.update (rad, 6, 38);
    r[2] = 0.0f; // interrupted candidate resets
    f.update (rad, 6, 38);
    r[2] = 1.3f;
    for (int k = 0; k < 37; ++k)
        f.update (rad, 6, 38);
    CHECK (f.current() == 5, "interrupted candidate restarts its hold");
    f.update (rad, 6, 38);
    CHECK (f.current() == 2, "switch after a full hold");
    CHECK (f.update (rad, 2, 38) == 0, "focus beyond voice count resets to 0");
}

// ---------------------------------------------------------------------------------------------
// E4
// ---------------------------------------------------------------------------------------------
std::vector<Event> automationScript (double fs)
{
    std::vector<Event> ev;
    auto at = [&] (double t, int p, float v) { ev.push_back ({ long (t * fs) + 3, p, v, {} }); };
    auto midi = [&] (double t, std::uint8_t s, std::uint8_t d1, std::uint8_t d2) { ev.push_back ({ long (t * fs) + 5, -1, 0.0f, { s, d1, d2 } }); };
    at (0.00, P::mode, 1);
    at (0.00, P::chordSource, 1);
    at (0.05, P::voices, 8);
    at (0.10, P::igniteDb, -40);
    at (0.20, P::color, 80);
    at (0.25, P::chordScale, 6);
    at (0.30, P::quench, 30);
    at (0.40, P::mix, 60);
    at (0.45, P::outputDb, -6);
    at (0.50, P::chordSource, 0);
    midi (0.52, 0x90, 48, 100);
    midi (0.53, 0x91, 55, 90);
    midi (0.54, 0x90, 63, 80);
    at (0.60, P::quench, 70);
    at (0.65, P::hysteresis, 20);
    at (0.70, P::bloom, 0.12f);
    midi (0.72, 0x80, 55, 0);
    at (0.75, P::mode, 0);
    at (0.78, P::freq, 440);
    at (0.85, P::bypass, 1);
    at (0.90, P::bypass, 0);
    at (0.95, P::mode, 1);
    return ev;
}

void testBlockInvariance()
{
    std::printf ("\n[E4] Host block-size invariance (sample-accurate automation + MIDI)\n");
    const double fs = 48000.0;
    const long N = long (fs * 1.1);
    const auto inL = chordInput (fs, N, 0.3, 1), inR = chordInput (fs, N, 0.25, 2);
    const auto ev = automationScript (fs);

    std::unique_ptr<IgnitionEngine> h;
    std::vector<float> refL, refR;
    runEngine (freshEngine (h, fs), inL, inR, refL, refR, 512, ev);
    double peak = 0;
    for (auto x : refL)
        peak = std::max (peak, double (std::abs (x)));
    std::printf ("  reference (512): peak %.3f\n", peak);
    for (int block : { 1, 7, 16, 64, 333, 4096 })
    {
        std::vector<float> l, r;
        runEngine (freshEngine (h, fs), inL, inR, l, r, block, ev);
        long diff = 0;
        for (long n = 0; n < N; ++n)
            diff += (l[std::size_t (n)] != refL[std::size_t (n)] || r[std::size_t (n)] != refR[std::size_t (n)]) ? 1 : 0;
        std::printf ("  block %4d: %ld differing samples\n", block, diff);
        CHECK (diff == 0, "block %d not bit-identical", block);
    }
}

// ---------------------------------------------------------------------------------------------
// E5
// ---------------------------------------------------------------------------------------------
void testMixBypass()
{
    std::printf ("\n[E5] Mix / Bypass\n");
    const double fs = 48000.0;
    const long N = long (fs * 0.6);
    const auto in = chordInput (fs, N, 0.4, 3);
    std::unique_ptr<IgnitionEngine> h;
    std::vector<float> l, r;

    // Mix 0 % (snapped at prepare): exactly dry.
    {
        auto& e = *(h = std::make_unique<IgnitionEngine>());
        e.setParameter (P::mix, 0);
        e.prepare (fs);
        runEngine (e, in, in, l, r, 256, {});
        long diff = 0;
        for (long n = 0; n < N; ++n)
            diff += l[std::size_t (n)] != in[std::size_t (n)] ? 1 : 0;
        CHECK (diff == 0, "mix 0 not bit-exact dry (%ld)", diff);
    }

    // Bypass at 0.2 s, release at 0.4 s: 10 ms fades, exact dry while bypassed, DSP suspended.
    auto& e = freshEngine (h, fs);
    std::vector<Event> ev { { long (0.2 * fs), P::bypass, 1.0f, {} }, { long (0.4 * fs), P::bypass, 0.0f, {} } };
    runEngine (e, in, in, l, r, 256, ev);
    const long b0 = long (0.2 * fs), fade = long (0.010 * fs);
    long dryDiff = 0;
    for (long n = b0 + fade + IgnitionEngine::kSubBlock; n < long (0.4 * fs); ++n)
        dryDiff += l[std::size_t (n)] != in[std::size_t (n)] ? 1 : 0;
    CHECK (dryDiff == 0, "bypassed output not bit-exact dry (%ld)", dryDiff);
    double maxStep = 0, steadyStep = 0;
    for (long n = 1; n < N; ++n)
    {
        const double d = std::abs (double (l[std::size_t (n)]) - l[std::size_t (n - 1)]);
        if ((n > b0 - 10 && n < b0 + fade + 40) || (n > long (0.4 * fs) - 10 && n < long (0.4 * fs) + fade + 40))
            maxStep = std::max (maxStep, d);
        else
            steadyStep = std::max (steadyStep, d);
    }
    std::printf ("  max |step| during bypass fades %.4f vs %.4f elsewhere\n", maxStep, steadyStep);
    CHECK (maxStep <= steadyStep * 1.05 + 1e-6, "bypass crossfade introduces a step");

    // Host bypass (processBlockBypassed path) converges to dry too.
    auto& e2 = freshEngine (h, fs);
    runEngine (e2, in, in, l, r, 256, {}, true);
    long hostDiff = 0;
    for (long n = fade + IgnitionEngine::kSubBlock; n < N; ++n)
        hostDiff += l[std::size_t (n)] != in[std::size_t (n)] ? 1 : 0;
    CHECK (hostDiff == 0 && e2.bypassMix() == 0.0f, "host bypass not dry (%ld)", hostDiff);
}

// ---------------------------------------------------------------------------------------------
// E6
// ---------------------------------------------------------------------------------------------
void testModeSwitch()
{
    std::printf ("\n[E6] Mode switch crossfade (20 ms)\n");
    const double fs = 48000.0;
    const long N = long (fs * 1.0);
    const auto in = chordInput (fs, N, 0.5, 4);
    std::unique_ptr<IgnitionEngine> h;
    auto& e = freshEngine (h, fs);
    e.setParameter (P::igniteDb, -40);
    std::vector<float> l (static_cast<std::size_t> (N)), r (static_cast<std::size_t> (N));
    std::copy (in.begin(), in.end(), l.begin());
    std::copy (in.begin(), in.end(), r.begin());
    const long sw = long (0.5 * fs);
    long zeroAt = -1, backAt = -1, switchedAt = -1;
    for (long n = 0; n < N; n += 16)
    {
        if (n == sw)
            e.setParameter (P::mode, 1);
        e.process (&l[std::size_t (n)], &r[std::size_t (n)], 16, false);
        if (n >= sw && zeroAt < 0 && e.wetModeGain() == 0.0f)
            zeroAt = n + 16;
        if (switchedAt < 0 && e.activeModeIndex() == 1)
            switchedAt = n;
        if (zeroAt > 0 && backAt < 0 && e.wetModeGain() == 1.0f)
            backAt = n + 16;
    }
    std::printf ("  fade-out %.2f ms, switch at +%.2f ms, back to full wet at +%.2f ms\n", 1000.0 * (zeroAt - sw) / fs,
                 1000.0 * (switchedAt - sw) / fs, 1000.0 * (backAt - sw) / fs);
    CHECK (switchedAt > sw && backAt - sw <= long (0.0205 * fs) + 32, "mode crossfade timing");
    double maxStep = 0;
    for (long n = sw - 200; n < sw + long (0.03 * fs); ++n)
        maxStep = std::max (maxStep, double (std::abs (l[std::size_t (n)] - l[std::size_t (n - 1)])));
    // The crossfade must not step beyond what either steady regime does on its own.
    double refSingle = 0, refChord = 0;
    for (long n = long (0.3 * fs); n < sw; ++n)
        refSingle = std::max (refSingle, double (std::abs (l[std::size_t (n)] - l[std::size_t (n - 1)])));
    for (long n = sw + long (0.05 * fs); n < sw + long (0.45 * fs); ++n)
        refChord = std::max (refChord, double (std::abs (l[std::size_t (n)] - l[std::size_t (n - 1)])));
    std::printf ("  max |step| across switch %.4f (steady Single %.4f, steady Chord %.4f)\n", maxStep, refSingle, refChord);
    CHECK (maxStep <= 1.05 * std::max (refSingle, refChord) + 1e-6, "mode switch step");
}

// ---------------------------------------------------------------------------------------------
// E7
// ---------------------------------------------------------------------------------------------
void testMidiChords()
{
    std::printf ("\n[E7] MIDI held-note chords\n");
    const double fs = 48000.0;
    std::unique_ptr<IgnitionEngine> h;
    auto& e = *(h = std::make_unique<IgnitionEngine>());
    e.setParameter (P::mode, 1);
    e.prepare (fs);
    float l[64] {}, r[64] {};
    // Default source is MIDI; before any note the Root+Scale recipe (C Min7 oct 2) stands in.
    e.process (l, r, 64, false);
    CHECK (std::abs (e.voiceTargetHz (0) - 65.4064) < 1e-3 && std::abs (e.voiceTargetHz (3) - 116.541) < 1e-3, "fallback recipe");

    const std::uint8_t on1[] { 0x90, 60, 100 }, on2[] { 0x92, 64, 90 }, on3[] { 0x90, 67, 80 };
    const std::uint8_t off1[] { 0x80, 60, 0 }, off2[] { 0x92, 64, 0 }, off3[] { 0x90, 67, 0 };
    e.handleMidi (on1, 3);
    e.handleMidi (on2, 3);
    e.handleMidi (on3, 3);
    e.process (l, r, 64, false);
    const double c4 = midiToHz (60), e4 = midiToHz (64), g4 = midiToHz (67);
    std::printf ("  C E G held, 6 voices: %.2f %.2f %.2f | %.2f %.2f %.2f Hz\n", e.voiceTargetHz (0), e.voiceTargetHz (1),
                 e.voiceTargetHz (2), e.voiceTargetHz (3), e.voiceTargetHz (4), e.voiceTargetHz (5));
    CHECK (std::abs (e.voiceTargetHz (0) - c4) < 1e-9 && std::abs (e.voiceTargetHz (1) - e4) < 1e-9
               && std::abs (e.voiceTargetHz (2) - g4) < 1e-9 && std::abs (1200 * std::log2 (e.voiceTargetHz (3) / c4) - 3) < 1e-6,
           "held-note allocation");
    e.handleMidi (off1, 3);
    e.handleMidi (off2, 3);
    e.process (l, r, 64, false);
    CHECK (std::abs (e.voiceTargetHz (0) - g4) < 1e-9, "partial release retunes to remaining notes");
    e.handleMidi (off3, 3); // velocity-0 note-on = note-off
    e.process (l, r, 64, false);
    CHECK (std::abs (e.voiceTargetHz (0) - g4) < 1e-9 && std::abs (e.voiceTargetHz (5) - g4) > 0.1, "all released: chord stays latched");
    e.setParameter (P::voices, 12);
    e.process (l, r, 64, false);
    CHECK (std::abs (e.voiceTargetHz (11) - g4) > 0.1 && std::abs (1200 * std::log2 (e.voiceTargetHz (11) / g4)) < 40,
           "latched pool re-allocated on voice count change");
    e.setParameter (P::chordSource, 1);
    e.process (l, r, 64, false);
    CHECK (std::abs (e.voiceTargetHz (0) - 65.4064) < 1e-3, "Root+Scale source");
    e.setParameter (P::chordSource, 0);
    e.process (l, r, 64, false);
    CHECK (std::abs (e.voiceTargetHz (0) - g4) < 1e-9, "back to MIDI: latched chord retained");
}

// ---------------------------------------------------------------------------------------------
// E8
// ---------------------------------------------------------------------------------------------
void testTelemetryAndMeters()
{
    std::printf ("\n[E8] Telemetry cadence, focus and MeteringSnapshot\n");
    const double fs = 48000.0;
    auto ring = std::make_unique<TelemetryRing>();
    sousa::MeteringSnapshot meters;
    std::unique_ptr<IgnitionEngine> h;
    auto& e = *(h = std::make_unique<IgnitionEngine>());
    e.setParameter (P::mode, 1);
    e.setParameter (P::chordSource, 1);
    e.setParameter (P::igniteDb, -40);
    e.prepare (fs);
    e.setTelemetryRing (ring.get());
    e.setMeteringSnapshot (&meters);

    // Drive voice 2 (G2 = 98 Hz) only.
    const long N = long (fs);
    std::vector<float> l (static_cast<std::size_t> (N)), r (static_cast<std::size_t> (N));
    for (long n = 0; n < N; ++n)
        l[std::size_t (n)] = r[std::size_t (n)] = (n > 4800) ? float (0.2 * std::sin (2 * kPi * e.voiceTargetHz (2) * double (n) / fs)) : 0.0f;
    long frames = 0, gaps = 0, focusChanges = 0;
    std::uint32_t last = 0;
    int lastFocus = 0, finalFocus = -1;
    float maxInL = 0, maxOutL = 0;
    IgnitionTelemetryFrame fr;
    for (long n = 0; n < N; n += 480)
    {
        e.process (&l[std::size_t (n)], &r[std::size_t (n)], 480, false);
        maxInL = std::max (maxInL, meters.inputPeakL.exchange (0.0f));
        maxOutL = std::max (maxOutL, meters.outputPeakL.exchange (0.0f));
        while (ring->tryPop (fr))
        {
            gaps += (frames > 0 && fr.sequence != last + 1) ? 1 : 0;
            last = fr.sequence;
            ++frames;
            focusChanges += fr.focusVoice != lastFocus ? 1 : 0;
            lastFocus = fr.focusVoice;
            finalFocus = fr.focusVoice;
        }
    }
    std::printf ("  frames %ld (expected %ld), gaps %ld, focus changes %ld, final focus %d, in peak %.3f, out peak %.3f, active %u\n",
                 frames, N / 256, gaps, focusChanges, finalFocus, double (maxInL), double (maxOutL),
                 meters.activeVoiceOrModeCount.load());
    CHECK (frames == N / 256 && gaps == 0, "frame cadence");
    CHECK (finalFocus == 2 && focusChanges == 1, "focus follows the driven voice once");
    CHECK (std::abs (maxInL - 0.2f) < 1e-3 && maxOutL > 0.0f && meters.activeVoiceOrModeCount.load() == 6, "meters");
}

// ---------------------------------------------------------------------------------------------
// E9 / E10
// ---------------------------------------------------------------------------------------------
void testStressAndAllocations()
{
    std::printf ("\n[E9] Stress: random automation every block + hostile input (10 s at 96 kHz)\n");
    std::printf ("[E10] Heap allocations inside process(), handleMidi(), setParameter()\n");
    const double fs = 96000.0;
    auto ring = std::make_unique<TelemetryRing>();
    sousa::MeteringSnapshot meters;
    std::unique_ptr<IgnitionEngine> h;
    auto& e = freshEngine (h, fs);
    e.setTelemetryRing (ring.get());
    e.setMeteringSnapshot (&meters);
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> u (0.0f, 1.0f);
    std::vector<float> l (4096), r (4096);
    IgnitionTelemetryFrame fr;
    long bad = 0, nanInputs = 0, passedThrough = 0;
    double peak = 0;
    const long allocBefore = gAllocations.load();
    long totalSamples = 0;
    for (int blk = 0; blk < int (10 * fs / 512); ++blk) // random 1..1024-sample blocks, ~10 s in total
    {
        const int len = 1 + int (u (rng) * 1023);
        totalSamples += len;
        for (int k = 0; k < 2; ++k)
        {
            const int p = int (u (rng) * P::count) % P::count;
            const auto& s = P::spec (p);
            e.setParameter (p, s.minValue + (s.maxValue - s.minValue) * u (rng));
        }
        if (u (rng) < 0.3f)
        {
            const std::uint8_t m[] { std::uint8_t (u (rng) < 0.5f ? 0x90 : 0x80), std::uint8_t (u (rng) * 127), 100 };
            e.handleMidi (m, 3);
        }
        std::array<bool, 4096> nanIn {};
        for (int j = 0; j < len; ++j)
        {
            float x = 0.3f * (2 * u (rng) - 1);
            if (u (rng) < 1e-3f)
                x = (u (rng) < 0.5f ? -1 : 1) * 1000.0f;
            if (u (rng) < 1e-5f)
            {
                x = std::numeric_limits<float>::quiet_NaN();
                ++nanInputs;
                nanIn[std::size_t (j)] = true;
            }
            l[std::size_t (j)] = x;
            r[std::size_t (j)] = -x;
        }
        e.process (l.data(), r.data(), len, false);
        for (int j = 0; j < len; ++j)
        {
            const float a = l[std::size_t (j)], b = r[std::size_t (j)];
            // A fully bypassed engine is a bit-exact pass-through, so a NaN the host feeds in comes back out
            // at that sample only (by design). Everything else must be finite.
            if (! std::isfinite (a) || ! std::isfinite (b))
                nanIn[std::size_t (j)] ? ++passedThrough : ++bad;
            else
                peak = std::max (peak, double (std::max (std::abs (a), std::abs (b))));
        }
        while (ring->tryPop (fr))
        {
        }
    }
    const long allocs = gAllocations.load() - allocBefore;
    std::printf ("  %.2f s of audio: NaN inputs %ld (%ld passed through while fully bypassed), other non-finite outputs %ld, "
                 "peak |out| %.1f, allocations %ld\n",
                 double (totalSamples) / fs, nanInputs, passedThrough, bad, peak, allocs);
    CHECK (bad == 0, "non-finite output");
    CHECK (peak < 4000.0, "output bounded (dry spikes are x1000, +12 dB wet ceiling)");
    CHECK (allocs == 0, "audio-thread allocations: %ld", allocs);
}

// ---------------------------------------------------------------------------------------------
// E11
// ---------------------------------------------------------------------------------------------
void testConsumer()
{
    std::printf ("\n[E11] GUI telemetry consumer (drain bound, accumulation, history breaks, liveness)\n");
    using C = IgnitionTelemetryConsumer;
    auto ring = std::make_unique<TelemetryRing>();
    auto cons = std::make_unique<C>();
    sousa::MeteringSnapshot meters;
    auto frame = [] (std::uint32_t seq, std::uint8_t focus, float phase0) {
        IgnitionTelemetryFrame f;
        f.sequence = seq;
        f.sampleRate = 48000.0f;
        f.mode = 1;
        f.numVoices = 6;
        f.focusVoice = focus;
        for (std::size_t k = 0; k < kTracePoints; ++k)
        {
            const float ph = phase0 + 0.05f * float (k);
            f.traceX[k] = std::cos (ph);
            f.traceY[k] = std::sin (ph);
        }
        return f;
    };

    // Burst across four frames, both crossings on slot 2, plus out-of-range bits: both survive one drain.
    for (std::uint32_t s = 0; s < 4; ++s)
    {
        auto f = frame (100 + s, 2, 1.6f * float (s));
        f.inputPeak = 0.1f * float (s + 1);
        if (s == 1)
            f.ignitionEventMask = (1u << 2) | (1u << 20);
        if (s == 3)
            f.releaseEventMask = 1u << 2;
        f.latchedMask = s == 3 ? 0b101u : 0u;
        ring->tryPush (f);
    }
    meters.inputPeakL.store (0.5f);
    int popped = cons->tick (*ring, &meters, 10.0);
    const auto& v = cons->getView();
    std::printf ("  burst: popped %d, ignition 0x%x, release 0x%x, inputPeak %.2f, latchCount %d, history %d, meterL %.2f\n",
                 popped, v.frame.ignitionEventMask, v.frame.releaseEventMask, double (v.frame.inputPeak), v.latchCount,
                 v.historyCount, double (v.inputPeakL));
    CHECK (popped == 4 && v.frame.ignitionEventMask == (1u << 2) && v.frame.releaseEventMask == (1u << 2), "event OR / valid-slot mask");
    CHECK (std::abs (v.frame.inputPeak - 0.4f) < 1e-6f && v.latchCount == 2 && v.live && v.inputPeakL == 0.5f
               && meters.inputPeakL.load() == 0.0f,
           "peaks / latch count / meter exchange");
    CHECK (v.historyCount == 4 * int (kTracePoints) && v.historyBreak[0] == 1.0f && v.historyBreak[1] == 0.0f, "history join");
    CHECK (v.ignitionAge[2] == 0.0f && v.ignitionAge[20] == C::kAgeCap, "event ages");

    // No new frames: events are not replayed; ages grow.
    cons->tick (*ring, &meters, 10.1);
    CHECK (cons->getView().frame.ignitionEventMask == 0 && std::abs (cons->getView().ignitionAge[2] - 0.1f) < 1e-4f, "no replay");

    // Sequence gap and focus change break the history.
    ring->tryPush (frame (110, 2, 0.0f));
    cons->tick (*ring, &meters, 10.15);
    CHECK (cons->getView().historyCount == int (kTracePoints), "gap clears history");
    ring->tryPush (frame (111, 3, 0.0f));
    cons->tick (*ring, &meters, 10.16);
    CHECK (cons->getView().historyCount == int (kTracePoints), "focus change clears history");

    // Drain bound: the 64-slot ring holds 63; a tick pops at most 63.
    for (std::uint32_t s = 0; s < 70; ++s)
        ring->tryPush (frame (112 + s, 3, 0.0f));
    popped = cons->tick (*ring, &meters, 10.2);
    const auto& w = cons->getView();
    std::printf ("  full ring: popped %d, history %d (80 ms cap = %d pairs), newest-point age %.4f s, oldest %.4f s\n", popped,
                 w.historyCount, int (0.08 * 48000 / 8), double (w.historyAge[std::size_t (w.historyCount - 1)]),
                 double (w.historyAge[0]));
    CHECK (popped == 63 && w.historyCount == C::kHistoryPoints && w.historyAge[std::size_t (w.historyCount - 1)] == 0.0f
               && w.historyAge[0] <= 0.0801f,
           "drain bound / history presentation");
    bool olderAreDots = true;
    for (int i = 1; i < C::kHistoryPoints - C::kRecentPoints; ++i)
        olderAreDots = olderAreDots && w.historyBreak[std::size_t (i)] == 1.0f;
    CHECK (olderAreDots, "decimated older points never joined");

    // 250 ms without data -> not live, transients cleared.
    cons->tick (*ring, &meters, 10.5);
    CHECK (! cons->getView().live && cons->getView().historyCount == 0 && cons->getView().ignitionAge[2] == C::kAgeCap, "no-data timeout");
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter want { argc, argv };
    std::printf ("IGNITION engine / chord allocator / parameter contract validation harness (T-005)\n");
    std::printf ("sizeof(IgnitionEngine) = %zu bytes\n", sizeof (IgnitionEngine));
    if (want ("E1")) testContract();
    if (want ("E2")) testAllocator();
    if (want ("E3")) testFocus();
    if (want ("E4")) testBlockInvariance();
    if (want ("E5")) testMixBypass();
    if (want ("E6")) testModeSwitch();
    if (want ("E7")) testMidiChords();
    if (want ("E8")) testTelemetryAndMeters();
    if (want ("E9") || want ("E10")) testStressAndAllocations();
    if (want ("E11")) testConsumer();
    return sousa::test::summarise();
}

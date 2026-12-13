// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-002 standalone validation harness: 24-voice SoA SIMD bank, input soft clip, ADAA Color stage,
// telemetry, and the M4 CPU benchmark. No framework dependencies. Build & run from the repo root:
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//       tests/dsp/ignition_bank_validation.cpp -o /tmp/ignition_bank_validation
//   /tmp/ignition_bank_validation           # exits non-zero on any failed CHECK
//   /tmp/ignition_bank_validation T15       # CPU benchmark only
//
// Results: coordination/handoffs/T-002-ignition-simd-report.md

#include "plugins/ignition/dsp/ignition_voice_bank.h"
#include "tests/dsp/dsp_test_util.h"

#include <sousa_dsp/adaa_shaper.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <vector>

using namespace sousa::ignition;
using sousa::dsp::AsymTanhADAA;
using sousa::test::db;
using sousa::test::kPi;

namespace
{

using Bank = IgnitionVoiceBank;

/// 24 voice pitches spanning 55 Hz .. 16 kHz, including the locked ratio fs/4 = 12 kHz at 48k.
std::vector<double> testPitches()
{
    std::vector<double> f;
    for (int v = 0; v < 23; ++v)
        f.push_back (55.0 * std::pow (2.0, v * 8.0 / 22.0)); // 55 Hz .. 14.08 kHz
    f.push_back (12000.0);
    return f;
}

std::unique_ptr<Bank> makeChordBank (double fs, int voices, const IgnitionControls& c)
{
    auto b = std::make_unique<Bank>();
    b->prepare (fs);
    b->setMode (Bank::Mode::Chord);
    b->setNumVoices (voices);
    const auto f = testPitches();
    for (int v = 0; v < voices; ++v)
        b->setVoiceFrequency (v, f[std::size_t (v)]);
    b->setControls (c);
    b->snapSmoothers();
    return b;
}

/// Musical-ish test input: chord partials near some voice pitches + noise bursts, about -12 dBFS peak.
std::vector<float> testInput (double fs, long n, std::uint32_t seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> noise (0.0f, 1.0f);
    std::vector<float> s (static_cast<std::size_t> (n));
    const auto f = testPitches();
    for (long i = 0; i < n; ++i)
    {
        const double t = double (i) / fs;
        double v = 0.06 * std::sin (2 * kPi * f[3] * t) + 0.05 * std::sin (2 * kPi * f[9] * t)
                   + 0.04 * std::sin (2 * kPi * f[15] * t) * (t > 0.2 ? 1.0 : 0.0);
        const double burst = std::fmod (t, 0.25) < 0.01 ? 0.1 : 0.003;
        v += burst * noise (rng);
        s[std::size_t (i)] = float (v);
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
// T10: SIMD bank vs scalar oracle, block-size invariance, solver statistics, stress
// ---------------------------------------------------------------------------------------------
void testBankEquivalence()
{
    std::printf ("\n[T10] SIMD bank vs scalar QuinticLienardCore<double> oracle (24 voices, fs 48k, 1 s)\n");
    const double fs = 48000.0;
    IgnitionControls ctl;
    ctl.igniteDb = -30.0;
    ctl.bloom = 0.05;
    auto bank = makeChordBank (fs, 24, ctl);
    const auto design = mapping::designFor (ctl);
    std::printf ("  design: rho=%.4f mu=%.4f kappa=%.4f g=%.4f\n", design.r1, design.mu, design.kappa,
                 design.inputGain);

    const auto f = testPitches();
    std::vector<QuinticLienardCore<double>> ref (24);
    for (int v = 0; v < 24; ++v)
    {
        auto& r = ref[std::size_t (v)];
        r.prepare (fs);
        r.setFrequency (std::exp2 (std::log2 (f[std::size_t (v)])));
        r.setDesign (design);
        if (v % 3 == 0)
        {
            r.setState (0.0, 1.0);
            bank->setLaneState (v, 0.0f, 1.0f);
        }
    }

    const long N = long (fs);
    const auto in = testInput (fs, N, 11);
    std::vector<float> outL (static_cast<std::size_t> (N)), outR (static_cast<std::size_t> (N));
    double maxDiff = 0.0, maxRadDiff = 0.0;
    int worstLane = -1;
    for (long n = 0; n < N; ++n)
    {
        bank->process (&in[std::size_t (n)], &in[std::size_t (n)], &outL[std::size_t (n)], &outR[std::size_t (n)], 1);
        const double u = double (inputSoftClip (in[std::size_t (n)]));
        for (int v = 0; v < 24; ++v)
        {
            auto& r = ref[std::size_t (v)];
            r.process (u);
            const double d = std::abs (double (bank->laneX (v)) - r.getX());
            if (d > maxDiff)
            {
                maxDiff = d;
                worstLane = v;
            }
            maxRadDiff = std::max (maxRadDiff, std::abs (double (bank->laneRadius (v)) - r.radius()));
        }
    }
    int latchMismatch = 0, latchedRef = 0;
    for (int v = 0; v < 24; ++v)
    {
        const bool a = bank->laneRadius (v) > 0.9f, b = ref[std::size_t (v)].radius() > 0.9;
        latchMismatch += (a != b) ? 1 : 0;
        latchedRef += b ? 1 : 0;
    }
    const auto& st = bank->getStats();
    const double groupSamples = double (st.laneSolves) / 4.0;
    std::printf ("  max |x_simd - x_ref| = %.2e (lane %d, %.0f Hz)   max |r_simd - r_ref| = %.2e\n", maxDiff, worstLane,
                 worstLane >= 0 ? f[std::size_t (worstLane)] : 0.0, maxRadDiff);
    std::printf ("  latched at end: ref %d, mismatches %d\n", latchedRef, latchMismatch);
    std::printf ("  solver: mean SIMD corrections/group-sample %.2f, max %d, scalar fallbacks %llu, far-field %llu, "
                 "bisection lanes %llu\n",
                 double (st.simdIterationSum) / groupSamples, st.maxSimdIterations,
                 (unsigned long long) st.scalarFallbacks, (unsigned long long) st.farFieldLanes,
                 (unsigned long long) st.bisectionLanes);
    // float vs double over 48k samples: phase error accumulates ~1e-7 rad/sample at most.
    CHECK (maxDiff < 2e-2, "SIMD bank diverges from oracle: %.3e", maxDiff);
    CHECK (maxRadDiff < 2e-3, "SIMD bank radius diverges from oracle: %.3e", maxRadDiff);
    CHECK (latchMismatch == 0, "latch state mismatch in %d lanes", latchMismatch);
    CHECK (st.scalarFallbacks == 0, "scalar fallback used %llu times in normal playing",
           (unsigned long long) st.scalarFallbacks);
    CHECK (st.maxSimdIterations <= 4, "SIMD path needed %d corrections", st.maxSimdIterations);
    CHECK (st.bisectionLanes == 0, "bisections in normal playing: %llu", (unsigned long long) st.bisectionLanes);

    // --- Host block-size invariance (bit-exact), with automation at fixed absolute sample times ---
    std::printf ("  host block-size invariance (2 s, automation of all 4 shared controls + 3 glides):\n");
    struct Event { long t; int kind; };
    const Event events[] = { { 4800, 0 }, { 13331, 1 }, { 30001, 2 }, { 50000, 3 }, { 61234, 4 }, { 77777, 5 } };
    auto render = [&] (int block) {
        auto b = makeChordBank (fs, 24, ctl);
        const long M = long (2 * fs);
        const auto x = testInput (fs, M, 5);
        std::vector<float> l (static_cast<std::size_t> (M)), r (static_cast<std::size_t> (M));
        long n = 0;
        std::size_t e = 0;
        IgnitionControls c = ctl;
        while (n < M)
        {
            while (e < std::size(events) && events[e].t <= n)
            {
                switch (events[e].kind)
                {
                    case 0: c.igniteDb = -50.0; break;
                    case 1: c.hysteresis = 0.9; break;
                    case 2: c.bloom = 0.15; break;
                    case 3: c.quench = 0.7; break;
                    case 4: b->setVoiceFrequency (3, 300.0); break;
                    default: c.quench = 0.0; b->setVoiceFrequency (10, 2500.0); b->setNumVoices (13); break;
                }
                b->setControls (c);
                ++e;
            }
            long len = std::min<long> (block, M - n);
            if (e < std::size(events))
                len = std::min (len, events[e].t - n); // sample-accurate event split, as a host would
            b->process (&x[std::size_t (n)], &x[std::size_t (n)], &l[std::size_t (n)], &r[std::size_t (n)], int (len));
            n += len;
        }
        return std::make_pair (l, r);
    };
    const auto refOut = render (512);
    for (int block : { 1, 7, 16, 64, 333, 4096 })
    {
        const auto o = render (block);
        const bool same = std::memcmp (o.first.data(), refOut.first.data(), o.first.size() * sizeof (float)) == 0
                          && std::memcmp (o.second.data(), refOut.second.data(), o.second.size() * sizeof (float)) == 0;
        std::printf ("    block %-5d bit-identical to block 512: %s\n", block, same ? "yes" : "NO");
        CHECK (same, "output depends on host block size %d", block);
    }

    // --- Stress: hostile input and extreme controls ---
    {
        IgnitionControls hard;
        hard.igniteDb = -60.0; // maximal input gain
        hard.bloom = 0.2;
        hard.hysteresis = 0.0;
        auto b = makeChordBank (fs, 24, hard);
        std::mt19937 rng (99);
        std::uniform_real_distribution<float> U (0.0f, 1.0f);
        const long M = long (2 * fs);
        const auto sz = static_cast<std::size_t> (M);
        std::vector<float> l (sz), r (sz), x (sz);
        for (long n = 0; n < M; ++n)
        {
            float v = 2.0f * U (rng) - 1.0f;
            const float p = U (rng);
            if (p < 0.01f)
                v *= 1000.0f;
            else if (p < 0.0101f)
                v = std::numeric_limits<float>::quiet_NaN();
            else if (p < 0.0102f)
                v = std::numeric_limits<float>::infinity();
            x[std::size_t (n)] = v;
        }
        long nonFinite = 0;
        float peak = 0.0f;
        for (long n = 0; n < M; n += 256)
        {
            hard.quench = (n / 24000) % 2 ? 1.0 : 0.0;
            b->setControls (hard);
            const int len = int (std::min<long> (256, M - n));
            b->process (&x[std::size_t (n)], &x[std::size_t (n)], &l[std::size_t (n)], &r[std::size_t (n)], len);
            for (int j = 0; j < len; ++j)
            {
                const float a = l[std::size_t (n + j)], c = r[std::size_t (n + j)];
                nonFinite += (std::isfinite (a) && std::isfinite (c)) ? 0 : 1;
                peak = std::max (peak, std::max (std::abs (a), std::abs (c)));
            }
        }
        const auto& s = b->getStats();
        std::printf ("  stress (white noise, 1%% spikes x1000, NaN/Inf, igniteDb -60, bloom 0.2, quench 0/100%% "
                     "toggling): nonFinite=%ld peak=%.2f\n",
                     nonFinite, peak);
        std::printf ("    lane-solves=%llu scalarFallbacks=%llu (%.4f%%) farField=%llu maxSimdCorrections=%d\n",
                     (unsigned long long) s.laneSolves, (unsigned long long) s.scalarFallbacks,
                     100.0 * double (s.scalarFallbacks) / double (s.laneSolves), (unsigned long long) s.farFieldLanes,
                     s.maxSimdIterations);
        // Stability, not level: at 60 dB over threshold with full-scale white noise the driven amplitude is
        // set by physics (~(g U / mu)^(1/5) per voice, more for high-k chatter), summed over 24 voices.
        CHECK (nonFinite == 0, "bank produced %ld non-finite samples under stress", nonFinite);
        CHECK (peak < 100.0f, "bank output unbounded under stress: %.2f", peak);
        CHECK (s.scalarFallbacks * 1000 < s.laneSolves, "scalar fallback rate under stress above 0.1%%");
    }
}

// ---------------------------------------------------------------------------------------------
// T11: gain compensation, panning, Single-mode routing, voice-count changes
// ---------------------------------------------------------------------------------------------
void testGainAndPan()
{
    std::printf ("\n[T11] Gain compensation 1/sqrt(latched+1), stereo fan, routing\n");
    const double fs = 48000.0;
    IgnitionControls ctl;
    std::vector<float> zeros (48000, 0.0f), l (48000), r (48000);

    std::printf ("  latched | gain     expected\n");
    for (int k : { 0, 1, 2, 4, 8 })
    {
        auto b = makeChordBank (fs, 8, ctl);
        for (int v = 0; v < k; ++v)
            b->setLaneState (v, 0.0f, 1.0f);
        b->process (zeros.data(), zeros.data(), l.data(), r.data(), 12000); // 250 ms: gain smoother settles
        const double expect = 1.0 / std::sqrt (double (k) + 1.0);
        std::printf ("  %-7d | %.5f  %.5f  (latchedCount=%d)\n", k, b->currentGain(), expect, b->latchedCount());
        CHECK (std::abs (b->currentGain() - expect) < 1e-3, "gain comp for %d latched", k);
        CHECK (b->latchedCount() == k, "latched count %d != %d", b->latchedCount(), k);
    }

    // Pan law & alternating fan: latch exactly one voice, measure L/R energy.
    std::printf ("  voice | panL    panR    L^2+R^2  side   (N = 6)\n");
    double prevSide = 0.0;
    bool alternates = true;
    for (int v = 0; v < 6; ++v)
    {
        auto b = makeChordBank (fs, 6, ctl);
        b->setLaneState (v, 0.0f, 1.0f);
        const float pl = b->lanePanL (v), pr = b->lanePanR (v);
        const double side = double (pr) - double (pl);
        std::printf ("  %-5d | %.4f  %.4f  %.5f  %s\n", v, pl, pr, double (pl) * pl + double (pr) * pr,
                     side < 0 ? "L" : "R");
        CHECK (std::abs (double (pl) * pl + double (pr) * pr - 1.0) < 1e-5, "pan law not equal-power for voice %d", v);
        if (v > 0 && (side > 0) == (prevSide > 0))
            alternates = false;
        prevSide = side;
    }
    CHECK (alternates, "adjacent voices should alternate sides");

    // Single mode: left input drives voice 0 -> left output only.
    {
        Bank b;
        b.prepare (fs);
        b.setMode (Bank::Mode::Single);
        b.setSingleFrequency (440.0);
        IgnitionControls c;
        c.igniteDb = -40.0;
        b.setControls (c);
        b.snapSmoothers();
        std::vector<float> in (48000);
        for (std::size_t i = 0; i < in.size(); ++i)
            in[i] = float (0.1 * std::sin (2 * kPi * 440.0 * double (i) / fs));
        b.process (in.data(), zeros.data(), l.data(), r.data(), 48000);
        double el = 0, er = 0;
        for (std::size_t i = 24000; i < 48000; ++i)
        {
            el += double (l[i]) * l[i];
            er += double (r[i]) * r[i];
        }
        std::printf ("  Single mode, L-only input: L rms %.4f, R rms %.2e, voice0 r=%.3f voice1 r=%.2e\n",
                     std::sqrt (el / 24000), std::sqrt (er / 24000), b.laneRadius (0), b.laneRadius (1));
        CHECK (er == 0.0 && el > 0.01, "Single-mode routing leaks between channels");
        CHECK (b.laneRadius (0) > 0.9f, "Single-mode voice should latch at -20 dBFS input vs -40 dB threshold");
    }

    // Quench mapping through the bank: below 50 % a latched voice keeps singing; at 100 % it dies fast.
    // Prediction (T-001 §1.6): kappa_kill = 0.55/mu => amplitude decays e^{-0.275 * 2 pi} per cycle,
    // i.e. -60 dB in ~4 cycles, plus the 5 ms quench smoother.
    // Below the saddle the singing cycle moves inward to r_out = sqrt(m + sqrt(Delta - kappa)) and the voice
    // must keep singing there (and still be classed Latched).
    std::printf ("  quench | smoother | radius after 1 s  r_out(pred) | latchedCount | cycles to -60 dB (440 Hz)\n");
    for (double q : { 0.25, 0.45, 0.6, 1.0 })
        for (bool snap : { true, false })
        {
            if (q < 0.5 && ! snap)
                continue;
            Bank b;
            b.prepare (fs);
            b.setMode (Bank::Mode::Single);
            b.setSingleFrequency (440.0);
            IgnitionControls c;
            b.setControls (c);
            b.snapSmoothers();
            b.setLaneState (0, 0.0f, 1.0f);
            c.quench = q;
            b.setControls (c);
            if (snap)
                b.snapSmoothers();
            const auto& d = b.currentDesign();
            (void) d;
            const auto dTarget = mapping::designFor (c);
            const double delta = saddleNodeKappa (dTarget.r1, 1.0), m = 0.5 * (1.0 + dTarget.r1 * dTarget.r1);
            const double rOut = dTarget.kappa < delta ? std::sqrt (m + std::sqrt (delta - dTarget.kappa)) : 0.0;
            long dead = -1;
            float zero = 0.0f, lo = 0.0f, ro = 0.0f;
            for (long n = 0; n < long (fs); ++n)
            {
                b.process (&zero, &zero, &lo, &ro, 1);
                if (dead < 0 && b.laneRadius (0) < 1e-3f)
                    dead = n;
            }
            const double cycles = dead < 0 ? -1.0 : double (dead) * 440.0 / fs;
            std::printf ("  %-6.2f | %-8s | %-16.4f %-11.4f | %-12d | %s\n", q, snap ? "snapped" : "5 ms", b.laneRadius (0),
                         rOut, b.latchedCount(), dead < 0 ? "never" : std::to_string (cycles).c_str());
            if (q < 0.5)
            {
                CHECK (std::abs (b.laneRadius (0) - rOut) < 0.01 * rOut, "quench %.2f: voice not on moved cycle", q);
                CHECK (b.latchedCount() == 1, "quench %.2f: voice on moved cycle not classed latched", q);
            }
            else if (q == 1.0 && snap)
                CHECK (dead > 0 && cycles < 5.0, "kappa_kill should reach -60 dB in ~4 cycles (got %.2f)", cycles);
            else
                CHECK (dead > 0, "quench %.2f should release the voice", q);
        }

    // Gain compensation through a Quench release: 8 latched chord voices, Quench 0 -> 100 %. A hard latched
    // count would jump the gain from 1/3 to 1 while the voices still ring (+9.5 dB bump).
    {
        // Phase-independent output envelope: gain * sqrt(sum r_v^2) (equal-power pans). Short RMS windows
        // would be dominated by the 55 Hz voice's phase.
        auto b = makeChordBank (fs, 8, ctl);
        for (int v = 0; v < 8; ++v)
            b->setLaneState (v, 0.0f, 1.0f);
        b->process (zeros.data(), zeros.data(), l.data(), r.data(), 4800);
        auto envelope = [&] {
            double e = 0;
            for (int v = 0; v < 8; ++v)
                e += double (b->laneRadius (v)) * b->laneRadius (v);
            return double (b->currentGain()) * std::sqrt (e);
        };
        const double before = envelope();
        IgnitionControls q = ctl;
        q.quench = 1.0;
        b->setControls (q);
        double worst = 0;
        for (int n = 0; n < 9600; ++n)
        {
            b->process (zeros.data(), zeros.data(), l.data(), r.data(), 1);
            worst = std::max (worst, envelope());
        }
        std::printf ("  8-voice Quench release: envelope gain*sqrt(sum r^2) peaks at %+.2f dB re the steady chord\n",
                     db (worst / before));
        CHECK (worst < before * 1.0233, "gain compensation pumps during Quench release (%+.2f dB)", db (worst / before));
    }

    // Voice-count reduction: removed voices fade (no click) and return to rest.
    {
        auto b = makeChordBank (fs, 8, ctl);
        for (int v = 0; v < 8; ++v)
            b->setLaneState (v, 0.0f, 1.0f);
        b->process (zeros.data(), zeros.data(), l.data(), r.data(), 4800);
        float prevL = l[4799], maxStep = 0.0f;
        b->setNumVoices (4);
        b->process (zeros.data(), zeros.data(), l.data(), r.data(), 14400);
        for (int i = 0; i < 14400; ++i)
        {
            maxStep = std::max (maxStep, std::abs (l[std::size_t (i)] - prevL));
            prevL = l[std::size_t (i)];
        }
        // Reference: per-sample step of the steady 8-voice chord is ~ sum of w0 * amplitude.
        std::printf ("  8 -> 4 voices: removed lanes at rest after 300 ms: %s, max |dL| = %.3f, active groups %d\n",
                     b->laneRadius (7) == 0.0f ? "yes" : "no", maxStep, b->activeGroups());
        CHECK (b->laneRadius (7) == 0.0f && b->laneRadius (4) == 0.0f, "removed voices not reset");
        CHECK (b->activeGroups() == 1, "inactive groups still processed");
        CHECK (maxStep < 0.5f, "voice removal clicks (step %.3f)", maxStep);
    }
}

// ---------------------------------------------------------------------------------------------
// T12: input soft clip and spikes through the bank
// ---------------------------------------------------------------------------------------------
void testSoftClip()
{
    std::printf ("\n[T12] Input soft clip 2*tanh_pade(u/2) and spikes into a latched bank voice\n");
    double maxErr = 0.0;
    bool monotone = true;
    float prev = -10.0f;
    for (int i = -4000; i <= 4000; ++i)
    {
        const float z = float (i) / 1000.0f;
        const float p = tanhPade (z);
        maxErr = std::max (maxErr, std::abs (double (p) - std::tanh (double (z))));
        monotone = monotone && p >= prev - 2e-7f; // allow 1-2 ulp rounding wiggle
        prev = p;
    }
    const float atM6 = inputSoftClip (0.5f);
    std::printf ("  |tanh_pade - tanh| max on [-4,4] = %.4f, monotone=%d, clip(-6 dBFS) = %.2f dB, clip(NaN)=%g\n",
                 maxErr, int (monotone), db (atM6 / 0.5), double (inputSoftClip (std::numeric_limits<float>::quiet_NaN())));
    CHECK (monotone && maxErr < 0.025, "tanh_pade shape");
    CHECK (std::abs (db (atM6 / 0.5)) < 0.25, "soft clip colours normal levels");

    std::printf ("  %-8s | %-9s %-12s %-14s %-7s\n", "spike", "peak|x|", "maxNyq", "nyqSettle(smp)", "latched");
    for (double A : { 1.0, 10.0, 100.0, 1000.0 })
    {
        Bank b;
        b.prepare (48000.0);
        b.setMode (Bank::Mode::Single);
        b.setSingleFrequency (8000.0);
        IgnitionControls c;
        c.igniteDb = -55.0; // => g = mu Phi(rho) / U_th ~ 0.99, i.e. the same drive as T6 (g = 1)
        c.bloom = 0.05;
        b.setControls (c);
        b.snapSmoothers();
        b.setLaneState (0, 0.0f, 1.0f);
        std::vector<float> in (4096, 0.0f), zeros (4096, 0.0f), l (4096), r (4096), xs (4096);
        in[64] = float (A);
        b.process (zeros.data(), zeros.data(), l.data(), r.data(), 4096); // settle
        for (int n = 0; n < 4096; ++n)
        {
            b.process (&in[std::size_t (n)], &zeros[std::size_t (n)], &l[std::size_t (n)], &r[std::size_t (n)], 1);
            xs[std::size_t (n)] = b.laneX (0);
        }
        auto nyq = [&] (int s) {
            double acc = 0;
            for (int i = 0; i < 16; ++i)
                acc += ((i & 1) ? -1.0 : 1.0) * xs[std::size_t (s + i)];
            return std::abs (acc) / 16.0;
        };
        double base = 0;
        for (int s = 0; s < 40; ++s)
            base = std::max (base, nyq (s));
        double peak = 0, maxN = 0;
        int settle = 0;
        for (int s = 64; s + 16 < 4096; ++s)
        {
            peak = std::max (peak, double (std::abs (xs[std::size_t (s)])));
            const double nv = nyq (s);
            maxN = std::max (maxN, nv);
            if (nv > 2.0 * base + 1e-3)
                settle = s - 64;
        }
        std::printf ("  %-8.0f | %-9.3f %-12.4f %-14d %-7d\n", A, peak, maxN, settle, int (b.laneRadius (0) > 0.75f));
        CHECK (settle <= 8, "Nyquist chatter after spike %g lasts %d samples", A, settle);
        CHECK (b.laneRadius (0) > 0.75f, "spike %g knocked the voice off its cycle", A);
    }
}

// ---------------------------------------------------------------------------------------------
// T13: ADAA Color stage
// ---------------------------------------------------------------------------------------------
struct ColorAlias
{
    double worstAliasDbc = -300.0, h2Dbc = -300.0, h3Dbc = -300.0, dc = 0.0;
};

ColorAlias measureColor (double fs, double f0, double amp, double amount, bool adaa)
{
    AsymTanhADAA s;
    s.prepare (fs);
    s.updateShape (amount);
    // Integer number of cycles in the window is not required (Blackman-Harris), but keep f0 on a bin.
    const std::size_t N = 1 << 16;
    const double binHz = fs / double (N);
    f0 = std::round (f0 / binHz) * binHz;
    for (int n = 0; n < 48000; ++n) // settle DC blocker
    {
        const double xv = amp * std::sin (2 * kPi * f0 * n / fs);
        adaa ? s.process (xv, amount) : s.processNaive (xv, amount);
    }
    std::vector<std::complex<double>> buf (N);
    double mean = 0;
    for (std::size_t n = 0; n < N; ++n)
    {
        const double xv = amp * std::sin (2 * kPi * f0 * double (n + 48000) / fs);
        const double yv = adaa ? s.process (xv, amount) : s.processNaive (xv, amount);
        mean += yv;
        buf[n] = yv * sousa::test::blackmanHarris (n, N);
    }
    sousa::test::fft (buf);
    std::vector<double> mag (N / 2);
    for (std::size_t i = 0; i < N / 2; ++i)
        mag[i] = std::abs (buf[i]);
    auto peakNear = [&] (double hz) {
        const long c = long (std::lround (hz / binHz));
        double m = 0;
        for (long i = std::max (1L, c - 4); i <= std::min (long (N / 2) - 1, c + 4); ++i)
            m = std::max (m, mag[std::size_t (i)]);
        return m;
    };
    const double fund = peakNear (f0);
    ColorAlias r;
    r.dc = mean / double (N);
    r.h2Dbc = db (peakNear (2 * f0) / fund);
    r.h3Dbc = db (peakNear (3 * f0) / fund);
    // Every bin that is not within +-6 bins of a true harmonic (below Nyquist) or DC is alias/noise.
    std::vector<bool> legit (N / 2, false);
    for (int h = 1; h * f0 < fs / 2; ++h)
    {
        const long c = long (std::lround (h * f0 / binHz));
        for (long i = c - 6; i <= c + 6; ++i)
            if (i >= 0 && i < long (N / 2))
                legit[std::size_t (i)] = true;
    }
    for (long i = 0; i < 8; ++i)
        legit[std::size_t (i)] = true;
    double worst = 0.0;
    for (std::size_t i = 0; i < N / 2; ++i)
        if (! legit[i] && double (i) * binHz < 20000.0)
            worst = std::max (worst, mag[i]);
    r.worstAliasDbc = db (worst / fund);
    return r;
}

void testColor()
{
    std::printf ("\n[T13] Color: asymmetric tanh, 1st-order ADAA on the residual, 10 Hz DC blocker (fs 48k)\n");
    // c = 0: exact identity.
    {
        AsymTanhADAA s;
        s.prepare (48000.0);
        s.updateShape (0.0);
        std::mt19937 rng (3);
        std::normal_distribution<double> nd (0.0, 1.0);
        bool exact = true;
        for (int i = 0; i < 100000; ++i)
        {
            const double xv = nd (rng);
            exact = exact && (s.process (xv, 0.0) == xv);
        }
        std::printf ("  amount 0 is bit-exact identity: %s\n", exact ? "yes" : "NO");
        CHECK (exact, "Color 0%% is not an identity");
    }

    std::printf ("  %-6s %-6s %-4s | %-8s %-8s | %-12s %-12s %-8s\n", "f0", "amount", "amp", "H2 dBc", "H3 dBc",
                 "alias naive", "alias ADAA", "ADAA dB");
    // Tones deliberately NOT integer submultiples of fs, so aliases land between the harmonics.
    for (double amount : { 0.5, 1.0 })
        for (double f0 : { 1234.0, 3321.0, 5003.0, 7919.0, 10987.0 })
        {
            const auto nv = measureColor (48000.0, f0, 1.0, amount, false);
            const auto ad = measureColor (48000.0, f0, 1.0, amount, true);
            char h3[16];
            if (3 * f0 < 24000.0)
                std::snprintf (h3, sizeof (h3), "%.1f", ad.h3Dbc);
            else
                std::snprintf (h3, sizeof (h3), "n/a");
            std::printf ("  %-6.0f %-6.2f %-4.1f | %-8.1f %-8s | %-12.1f %-12.1f %-+8.1f  dc=%.1e\n", f0, amount, 1.0,
                         ad.h2Dbc, h3, nv.worstAliasDbc, ad.worstAliasDbc, ad.worstAliasDbc - nv.worstAliasDbc, ad.dc);
            CHECK (std::abs (ad.dc) < 1e-3, "Color leaves DC %.2e", ad.dc);
            if (f0 >= 5000.0)
                CHECK (ad.worstAliasDbc < nv.worstAliasDbc - 6.0, "ADAA gains < 6 dB at f0=%g amount=%g", f0, amount);
            if (f0 < 2000.0)
                CHECK (ad.h2Dbc > -40.0 && ad.h3Dbc > -40.0, "Color should add even and odd harmonics at amount %g",
                       amount);
        }

    // Automation: sweep amount 0 -> 1 in 16-sample control steps over 100 ms; no spikes.
    {
        AsymTanhADAA s;
        s.prepare (48000.0);
        s.updateShape (0.0);
        double prevY = 0.0, maxStep = 0.0, maxStepStatic = 0.0;
        for (int n = 0; n < 9600; ++n)
        {
            const double amount = std::min (1.0, double (n) / 4800.0);
            if (n % 16 == 0)
                s.updateShape (amount);
            const double yv = s.process (std::sin (2 * kPi * 3000.0 * n / 48000.0), amount);
            if (n > 0)
                (n < 4800 ? maxStep : maxStepStatic) = std::max (n < 4800 ? maxStep : maxStepStatic, std::abs (yv - prevY));
            prevY = yv;
        }
        std::printf ("  automation 0->100%% in 100 ms: max |dy| during sweep %.3f vs static 100%% %.3f\n", maxStep,
                     maxStepStatic);
        CHECK (maxStep < 1.25 * maxStepStatic + 0.05, "Color automation produces spikes");
    }
    // Ill-conditioned branch: constant input -> W(x) exactly, finite.
    {
        AsymTanhADAA s;
        s.prepare (48000.0);
        s.updateShape (1.0);
        double yv = 0;
        for (int n = 0; n < 200000; ++n)
            yv = s.process (0.7, 1.0);
        std::printf ("  constant input 0.7 at 100%%: output %.6f (DC-blocked residual -> dry 0.7)\n", yv);
        CHECK (std::isfinite (yv) && std::abs (yv - 0.7) < 1e-3, "constant-input path");
    }
}

// ---------------------------------------------------------------------------------------------
// T14: telemetry frames
// ---------------------------------------------------------------------------------------------
void testTelemetry()
{
    std::printf ("\n[T14] Telemetry: IgnitionTelemetryFrame every 256 samples through LockFreeTelemetryRing<.., 64>\n");
    const double fs = 48000.0;
    auto ring = std::make_unique<TelemetryRing>();
    Bank b;
    b.prepare (fs);
    b.setMode (Bank::Mode::Chord);
    b.setNumVoices (6);
    for (int v = 0; v < 6; ++v)
        b.setVoiceFrequency (v, 220.0 * std::pow (2.0, v / 3.0));
    IgnitionControls c;
    c.igniteDb = -30.0;
    b.setControls (c);
    b.snapSmoothers();
    b.setFocusVoice (2);
    b.setTelemetryRing (ring.get());

    // Drive voice 2 (220 * 2^(2/3) = 349.2 Hz) above threshold from t = 0.25 s.
    const long N = long (fs);
    const auto sz = static_cast<std::size_t> (N);
    std::vector<float> in (sz), l (sz), r (sz);
    const double f2 = 220.0 * std::pow (2.0, 2.0 / 3.0);
    for (long n = 0; n < N; ++n)
        in[std::size_t (n)] = (n > 12000 && n < 24000) ? float (0.25 * std::sin (2 * kPi * f2 * double (n) / fs)) : 0.0f;

    long frames = 0, gaps = 0;
    std::uint32_t lastSeq = 0, ignitions = 0, latchedSeen = 0;
    bool traceOnOrbit = true, statesOk = true;
    IgnitionTelemetryFrame fr;
    for (long n = 0; n < N; n += 480) // 100 "GUI paints" per second worth of draining
    {
        b.process (&in[std::size_t (n)], &in[std::size_t (n)], &l[std::size_t (n)], &r[std::size_t (n)], 480);
        while (ring->tryPop (fr))
        {
            if (frames > 0 && fr.sequence != lastSeq + 1)
                ++gaps;
            lastSeq = fr.sequence;
            ++frames;
            ignitions |= fr.ignitionEventMask;
            latchedSeen |= fr.latchedMask;
            for (std::size_t i = 0; i < kTracePoints; ++i)
            {
                const float rr = std::sqrt (fr.traceX[i] * fr.traceX[i] + fr.traceY[i] * fr.traceY[i]);
                traceOnOrbit = traceOnOrbit && rr <= fr.voiceRadius[2] * 1.0001f + 1e-6f;
            }
            statesOk = statesOk && fr.numVoices == 6 && fr.focusVoice == 2 && fr.mode == 1
                       && std::abs (fr.voiceFreqHz[2] - float (f2)) < 0.01f;
        }
    }
    std::printf ("  frames=%ld (expected %ld) seqGaps=%ld ignitionMask=0x%06x latchedMask(seen)=0x%06x traceOnOrbit=%d\n",
                 frames, N / long (kFrameSamples), gaps, ignitions, latchedSeen, int (traceOnOrbit));
    std::printf ("  last frame: voiceState[2]=%d voiceRadius[2]=%.3f rho=%.3f outputPeak=%.3f\n",
                 int (fr.voiceState[2]), fr.voiceRadius[2], fr.rho, fr.outputPeak);
    CHECK (frames == N / long (kFrameSamples) && gaps == 0, "telemetry frame cadence");
    CHECK ((ignitions & (1u << 2)) != 0 && (latchedSeen & (1u << 2)) != 0, "voice 2 ignition not reported");
    CHECK ((ignitions & ~(1u << 2)) == 0, "spurious ignition events 0x%06x", ignitions);
    CHECK (traceOnOrbit && statesOk, "telemetry field consistency");
    CHECK (fr.voiceState[2] == VoiceState::Latched, "voice 2 should be Latched");
}

// ---------------------------------------------------------------------------------------------
// T15: CPU benchmark (Apple M4 target; -O2, no -march flags)
// ---------------------------------------------------------------------------------------------
struct BenchResult
{
    double nsPerSample = 0, nsPerVoiceSample = 0, pctCore48k = 0;
};

BenchResult benchBank (Bank::Mode mode, int voices, bool withColor, double seconds)
{
    const double fs = 48000.0;
    Bank b;
    b.prepare (fs);
    b.setMode (mode);
    IgnitionControls c;
    c.igniteDb = -30.0;
    c.bloom = 0.05;
    b.setControls (c);
    if (mode == Bank::Mode::Chord)
    {
        b.setNumVoices (voices);
        for (int v = 0; v < voices; ++v)
            b.setVoiceFrequency (v, 110.0 * std::pow (2.0, v / 4.0));
    }
    else
        b.setSingleFrequency (220.0);
    b.snapSmoothers();
    for (int v = 0; v < voices; v += 3)
        b.setLaneState (v, 0.0f, 1.0f); // a third latched
    AsymTanhADAA colL, colR;
    colL.prepare (fs);
    colR.prepare (fs);
    colL.updateShape (0.6);
    colR.updateShape (0.6);

    constexpr int block = 256;
    std::mt19937 rng (7);
    std::normal_distribution<float> noise (0.0f, 0.05f);
    std::vector<float> inL (block), inR (block), outL (block), outR (block);
    const long blocks = long (seconds * fs / block);
    double sink = 0;
    double best = 1e30;
    for (int rep = 0; rep < 3; ++rep)
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (long k = 0; k < blocks; ++k)
        {
            for (int j = 0; j < block; ++j)
            {
                inL[std::size_t (j)] = noise (rng);
                inR[std::size_t (j)] = noise (rng);
            }
            b.process (inL.data(), inR.data(), outL.data(), outR.data(), block);
            if (withColor)
            {
                for (int j = 0; j < block; j += 16)
                {
                    colL.updateShape (0.6);
                    colR.updateShape (0.6);
                    for (int q = j; q < j + 16; ++q)
                    {
                        outL[std::size_t (q)] = float (colL.process (outL[std::size_t (q)], 0.6));
                        outR[std::size_t (q)] = float (colR.process (outR[std::size_t (q)], 0.6));
                    }
                }
            }
            sink += double (outL[0]) + double (outR[17]);
        }
        const auto t1 = std::chrono::steady_clock::now();
        best = std::min (best, std::chrono::duration<double> (t1 - t0).count());
    }
    // Input generation is included in the timing; measure and subtract it.
    const auto g0 = std::chrono::steady_clock::now();
    for (long k = 0; k < blocks; ++k)
        for (int j = 0; j < block; ++j)
        {
            inL[std::size_t (j)] = noise (rng);
            inR[std::size_t (j)] = noise (rng);
        }
    const auto g1 = std::chrono::steady_clock::now();
    sink += double (inL[3]);
    const double gen = std::chrono::duration<double> (g1 - g0).count();
    const double samples = double (blocks) * block;
    BenchResult r;
    r.nsPerSample = 1e9 * std::max (best - gen, 1e-12) / samples;
    r.nsPerVoiceSample = r.nsPerSample / double (voices);
    r.pctCore48k = 100.0 * r.nsPerSample * 1e-9 * fs;
    if (sink == 12345.678)
        std::printf (" ");
    return r;
}

void testCpu()
{
    std::printf ("\n[T15] CPU: SIMD bank (float, 4 lanes), best of 3 x 10 s of audio, 256-sample blocks, input-gen "
                 "time subtracted\n");
    std::printf ("  %-34s | %-11s %-15s %-14s\n", "configuration", "ns/sample", "ns/voice-sample", "% one core @48k");
    struct Cfg { const char* name; Bank::Mode mode; int voices; bool color; };
    const Cfg cfgs[] = { { "Chord, 24 voices", Bank::Mode::Chord, 24, false },
                         { "Chord, 24 voices + Color (L/R)", Bank::Mode::Chord, 24, true },
                         { "Chord, 12 voices", Bank::Mode::Chord, 12, false },
                         { "Chord, 6 voices (default)", Bank::Mode::Chord, 6, false },
                         { "Single (2 voices, L/R) + Color", Bank::Mode::Single, 2, true } };
    for (const auto& c : cfgs)
    {
        const auto r = benchBank (c.mode, c.voices, c.color, 10.0);
        std::printf ("  %-34s | %-11.2f %-15.3f %-14.3f\n", c.name, r.nsPerSample, r.nsPerVoiceSample, r.pctCore48k);
        if (c.mode == Bank::Mode::Chord && c.voices == 24 && ! c.color)
            CHECK (r.pctCore48k < 1.0, "24-voice bank exceeds the 1%% budget: %.3f%%", r.pctCore48k);
    }
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter want { argc, argv };
    std::printf ("IGNITION SIMD bank / Color / telemetry validation harness (T-002)\n");
    std::printf ("F4 backend: %s, sizeof(IgnitionVoiceBank) = %zu bytes, sizeof(IgnitionTelemetryFrame) = %zu\n",
                 SOUSA_SIMD4_VECTOR_EXT ? "GNU vector extensions (NEON/SSE)" : "scalar fallback", sizeof (Bank),
                 sizeof (IgnitionTelemetryFrame));
    if (want ("T10")) testBankEquivalence();
    if (want ("T11")) testGainAndPan();
    if (want ("T12")) testSoftClip();
    if (want ("T13")) testColor();
    if (want ("T14")) testTelemetry();
    if (want ("T15")) testCpu();
    return sousa::test::summarise();
}

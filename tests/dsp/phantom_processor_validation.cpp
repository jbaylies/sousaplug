// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-009 PHANTOM TRANSIENT processor-logic harness (framework-free: PhantomProcessorCore, PhantomKernelWorker,
// PhantomTelemetryConsumer, parameter text). Sections:
//   Q1  Design key: quantisation, focus/smear reduction, key -> spec round trip at 44.1 / 48 / 96 / 192 kHz
//   Q2  Async worker: change applied off-thread, 0 allocations on the audio thread, response filed per generation
//   Q3  End to end: settled output == direct convolution with the kernel the key describes (Linked + M/S, mono)
//   Q4  Offline render: kernel automation lands at the same block on every bounce (bit-identical renders)
//   Q5  Automation stress: random kernel-parameter changes every block, finite output, converges to the final
//       key, every telemetry generation has a fetchable KernelResponse
//   Q6  Bypass (parameter and host), output gain, metering snapshot
//   Q7  Telemetry consumer: scope scroll / gap restart, peak accumulation, kernel fetch + retry, live timeout
//   Q8  Parameter text, skew, contract labels
//   Q9  Lifecycle: repeated prepare / release with the worker running, sample-rate change, cache reuse
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/phantom_processor_validation.cpp -o phantom_processor_validation && ./phantom_processor_validation
// Add -fsanitize=thread to check the worker / mailbox / response-table handoffs for data races.

#include "plugins/phantom_transient/dsp/phantom_processor_core.h"
#include "plugins/phantom_transient/source/phantom_telemetry_consumer.h"
#include "tests/dsp/dsp_test_util.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <random>
#include <set>
#include <thread>
#include <vector>

// ---- allocation counter (counts only on threads that opted in: the simulated audio thread) ---------------
namespace
{
thread_local bool tCountAllocs = false;
std::atomic<long> gAudioAllocs { 0 };
} // namespace

void* operator new (std::size_t n)
{
    if (tCountAllocs)
        gAudioAllocs.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (n == 0 ? 1 : n))
        return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

using namespace sousa;
using namespace sousa::phantom;
using sousa::test::db;

namespace
{

struct AudioScope
{
    AudioScope() { tCountAllocs = true; }
    ~AudioScope() { tCountAllocs = false; }
};

void sleepMs (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); }

std::vector<float> transients (std::size_t n, double fs, std::mt19937& rng)
{
    std::normal_distribution<float> g (0.0f, 1.0f);
    std::vector<float> x (n, 0.0f);
    for (std::size_t start = 0; start < n; start += std::size_t (0.125 * fs))
        for (std::size_t i = 0; i < std::size_t (0.03 * fs) && start + i < n; ++i)
            x[start + i] = 0.5f * g (rng) * std::exp (-float (i) / float (0.004 * fs));
    return x;
}

std::vector<double> convolve (const std::vector<float>& x, const std::vector<float>& h)
{
    std::vector<double> y (x.size(), 0.0);
    for (std::size_t n = 0; n < x.size(); ++n)
    {
        double s = 0.0;
        for (std::size_t k = 0; k < h.size() && k <= n; ++k)
            s += double (h[k]) * x[n - k];
        y[n] = s;
    }
    return y;
}

/// Run blocks until the engine's active generation's kernel matches `k` and no fade / pending post remains.
bool settle (PhantomProcessorCore& core, std::vector<float>& L, std::vector<float>& R, int block, double timeoutSec)
{
    const auto t0 = std::chrono::steady_clock::now();
    while (std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() < timeoutSec)
    {
        std::fill (L.begin(), L.end(), 0.0f);
        std::fill (R.begin(), R.end(), 0.0f);
        core.process (L.data(), R.data(), block, false);
        if (core.getWorker().hasPosted (core.currentKey()) && ! core.getEngine().kernelPending() && ! core.getEngine().isFading())
            return true;
        sleepMs (1);
    }
    return false;
}

// ---- Q1 ----------------------------------------------------------------------------------------------------
void q1_key()
{
    std::printf ("\n[Q1] Design key\n");
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        std::set<DesignKey> keys[4];
        int roundTripFail = 0, checked = 0;
        for (int sh = 0; sh < 4; ++sh)
            for (float ms = 1.0f; ms <= 40.0f; ms *= 1.01f)
                for (int st = 0; st < 2; ++st)
                {
                    const auto k = makeDesignKey (float (sh), ms, 80.0f, float (st), fs);
                    keys[sh].insert (k);
                    const auto s = specFromKey (k, fs);
                    ++checked;
                    if (designedLength (s) != key::tapsOf (k) || int (s.shape) != sh || key::stereoOf (k) != st)
                        ++roundTripFail;
                }
        std::printf ("  %6.1f kHz: distinct kernels over Smear 1-40 ms x Stereo: Fall %zu, Rise %zu, Scatter %zu, Littlewood %zu; "
                     "key->spec round-trip failures %d / %d\n",
                     fs / 1000, keys[0].size(), keys[1].size(), keys[2].size(), keys[3].size(), roundTripFail, checked);
        CHECK (roundTripFail == 0, "key -> spec -> designedLength round trip @ %g", fs);
        CHECK (keys[3].size() <= 2 * kLittlewoodBank.size(), "Littlewood keyed by bank length");
        CHECK (keys[0].size() >= 200, "Fall resolves the quantised Smear steps");
    }

    const double fs = 48000.0;
    // Focus only matters for Fall / Rise.
    CHECK (makeDesignKey (2, 10, 50, 0, fs) == makeDesignKey (2, 10, 500, 0, fs), "Scatter ignores focus");
    CHECK (makeDesignKey (3, 10, 50, 0, fs) == makeDesignKey (3, 10, 500, 0, fs), "Littlewood ignores focus");
    CHECK (makeDesignKey (0, 10, 50, 0, fs) != makeDesignKey (0, 10, 500, 0, fs), "Fall keys focus");
    // Quantisation: tiny moves do not change the kernel, 1/24 oct does.
    CHECK (makeDesignKey (0, 10.0f, 80, 0, fs) == makeDesignKey (0, 10.05f, 80.5f, 0, fs), "sub-step moves share a kernel");
    CHECK (makeDesignKey (0, 10.0f, 80, 0, fs) != makeDesignKey (0, 10.0f * std::exp2 (1.0f / 24.0f), 80, 0, fs), "1/24 oct smear step");
    CHECK (makeDesignKey (0, 10.0f, 80, 0, fs) != makeDesignKey (0, 10.0f, 80 * std::exp2 (1.0f / 12.0f), 0, fs), "1/12 oct focus step");
    // Focus extremes stay in range after the key round trip.
    for (float f : { 20.0f, 1000.0f })
    {
        const auto s = specFromKey (makeDesignKey (0, 5, f, 0, fs), fs);
        CHECK (s.focusHz >= 20.0 && s.focusHz <= 1000.0, "focus %g in range after key", double (f));
    }
    // Junk input is legalised.
    CHECK (makeDesignKey (std::nanf (""), 1e9f, -5, 7, fs) == makeDesignKey (0, 40, 20, 1, fs), "non-finite / out of range values legalised");

    gAudioAllocs = 0;
    {
        AudioScope a;
        volatile DesignKey sink = 0;
        for (int i = 0; i < 1000; ++i)
            sink = sink + makeDesignKey (float (i % 4), 1.0f + float (i % 40), 20.0f + float (i), float (i % 2), fs);
    }
    CHECK (gAudioAllocs.load() == 0, "makeDesignKey allocation-free (%ld)", gAudioAllocs.load());
}

// ---- Q2 ----------------------------------------------------------------------------------------------------
void q2_async()
{
    std::printf ("\n[Q2] Async worker\n");
    const double fs = 48000.0;
    const int block = 128;
    PhantomProcessorCore core;
    core.prepare (fs, block);
    const auto gen0 = core.getEngine().kernelGeneration();
    KernelResponse r0;
    // 5 ms quantises to 2^(56/24) = 5.04 ms = 242 taps at 48 kHz
    CHECK (core.getWorker().getResponse (gen0, r0) && r0.taps == 242, "initial kernel (Fall 5.04 ms = 242 taps) designed in prepare, response filed (gen %u, %u taps)", gen0, r0.taps);
    CHECK (core.getWorker().isRunning(), "worker running after prepare");

    std::vector<float> L (block, 0.0f), R (block, 0.0f);
    // Ask for an expensive kernel (Scatter 40 ms M/S) and keep the audio thread going in (simulated) real time.
    gAudioAllocs = 0;
    long blocksWhileDesigning = 0;
    double maxBlockSec = 0.0;
    const auto t0 = std::chrono::steady_clock::now();
    {
        AudioScope a;
        core.setParameter (params::shape, 2);
        core.setParameter (params::smearMs, 40);
        core.setParameter (params::stereo, 1);
        while (core.getEngine().kernelGeneration() == gen0 && blocksWhileDesigning < 200000)
        {
            const auto b0 = std::chrono::steady_clock::now();
            core.process (L.data(), R.data(), block, false);
            maxBlockSec = std::max (maxBlockSec, std::chrono::duration<double> (std::chrono::steady_clock::now() - b0).count());
            ++blocksWhileDesigning;
            std::this_thread::sleep_for (std::chrono::microseconds (500));
        }
    }
    const double tSwap = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("  Scatter 40 ms M/S requested: swap started after %.0f ms wall, %ld audio blocks ran meanwhile, "
                 "max block time %.3f ms, audio-thread allocations %ld\n",
                 tSwap * 1e3, blocksWhileDesigning, maxBlockSec * 1e3, gAudioAllocs.load());
    CHECK (core.getEngine().kernelGeneration() != gen0, "new kernel picked up");
    CHECK (blocksWhileDesigning > 5, "audio kept running while the worker designed");
    CHECK (gAudioAllocs.load() == 0, "no allocation on the audio thread");
    // The design takes ~300 ms; a block that waited for it would show that. 50 ms leaves room for OS preemption
    // on a loaded CI machine (measured on M4: < 0.1 ms).
    CHECK (maxBlockSec < 0.050 && maxBlockSec * 4 < tSwap, "audio block never waited for the design (%.3f ms)", maxBlockSec * 1e3);
    KernelResponse r1;
    CHECK (core.getWorker().getResponse (core.getEngine().kernelGeneration(), r1) && r1.taps == 1920, "response for the new generation (%u taps)", r1.taps);
    CHECK (core.getWorker().designsCompleted() == 2, "two designs (initial + Scatter)");
}

// ---- Q3 ----------------------------------------------------------------------------------------------------
void q3_endToEnd()
{
    std::printf ("\n[Q3] Settled output == convolution with the keyed kernel\n");
    const double fs = 48000.0;
    const int block = 96;
    std::mt19937 rng (3);
    struct Case
    {
        int shape;
        float ms, focus;
        int stereo;
        bool mono;
    };
    for (const Case c : { Case { 0, 7.3f, 150.0f, 0, false }, Case { 1, 12.0f, 60.0f, 1, false }, Case { 2, 3.0f, 80.0f, 1, false },
                          Case { 3, 9.0f, 80.0f, 0, false }, Case { 0, 5.0f, 80.0f, 1, true } })
    {
        PhantomProcessorCore core;
        core.prepare (fs, block);
        core.setParameter (params::shape, float (c.shape));
        core.setParameter (params::smearMs, c.ms);
        core.setParameter (params::focusHz, c.focus);
        core.setParameter (params::stereo, float (c.stereo));
        std::vector<float> L (block), R (block);
        CHECK (settle (core, L, R, block, 10.0), "settled");
        core.reset(); // clear history; kernel stays

        const auto k = core.currentKey();
        const auto pair = designKernelPair (specFromKey (k, fs), Stereo (key::stereoOf (k)));
        const std::size_t n = std::size_t (0.25 * fs);
        auto xl = transients (n, fs, rng), xr = transients (n, fs, rng);
        if (c.mono)
            xr = xl;
        std::vector<float> yl (xl), yr (xr);
        for (std::size_t pos = 0; pos < n; pos += std::size_t (block))
        {
            const int len = int (std::min<std::size_t> (std::size_t (block), n - pos));
            core.process (yl.data() + pos, c.mono ? nullptr : yr.data() + pos, len, false);
        }
        std::vector<float> m (n), s (n);
        for (std::size_t i = 0; i < n; ++i)
        {
            m[i] = 0.5f * (xl[i] + xr[i]);
            s[i] = 0.5f * (xl[i] - xr[i]);
        }
        const auto ym = convolve (m, pair.mid), ys = convolve (s, pair.side);
        double err = 0.0, peak = 0.0;
        for (std::size_t i = 0; i < n; ++i)
        {
            err = std::max (err, std::fabs (ym[i] + ys[i] - yl[i]));
            if (! c.mono)
                err = std::max (err, std::fabs (ym[i] - ys[i] - yr[i]));
            peak = std::max (peak, std::fabs (ym[i] + ys[i]));
        }
        std::printf ("  %-10s %5.1f ms focus %4.0f Hz %-8s %-6s taps %4zu: max |core - reference| = %.2e (peak %.2f)\n",
                     params::kShapeChoices[c.shape], double (c.ms), double (c.focus), params::kStereoChoices[c.stereo], c.mono ? "mono" : "stereo",
                     pair.mid.size(), err, peak);
        CHECK (err < 1e-4, "core output equals the keyed kernel's convolution");
    }
}

// ---- Q4 ----------------------------------------------------------------------------------------------------
std::vector<float> offlineBounce (double fs, const std::vector<int>& blocks, const std::vector<float>& x, bool offline)
{
    PhantomProcessorCore core;
    core.prepare (fs, 512);
    std::vector<float> L (x), R (x);
    std::size_t pos = 0;
    for (std::size_t b = 0; b < blocks.size() && pos < x.size(); ++b)
    {
        // automation: shape / smear / focus / stereo change at fixed blocks
        if (b == 20) core.setParameter (params::smearMs, 22.0f);
        if (b == 45) core.setParameter (params::shape, 2.0f);
        if (b == 50) core.setParameter (params::stereo, 1.0f);
        if (b == 90) { core.setParameter (params::shape, 1.0f); core.setParameter (params::focusHz, 300.0f); }
        if (b == 130) core.setParameter (params::shape, 3.0f);
        const int n = int (std::min<std::size_t> (std::size_t (blocks[b]), x.size() - pos));
        core.process (L.data() + pos, R.data() + pos, n, false, offline);
        pos += std::size_t (n);
    }
    L.resize (pos);
    return L;
}

void q4_offline()
{
    std::printf ("\n[Q4] Offline bounce determinism\n");
    const double fs = 48000.0;
    std::mt19937 rng (4);
    std::uniform_int_distribution<int> bl (32, 512);
    std::vector<int> blocks (400);
    for (auto& b : blocks)
        b = bl (rng);
    const auto x = transients (std::size_t (3.0 * fs), fs, rng);
    const auto a = offlineBounce (fs, blocks, x, true);
    const auto b = offlineBounce (fs, blocks, x, true);
    std::size_t diff = 0;
    for (std::size_t i = 0; i < std::min (a.size(), b.size()); ++i)
        diff += a[i] != b[i];
    std::printf ("  two offline bounces with 5 kernel automation points (Scatter / Littlewood designs incl.): %zu samples differ of %zu\n", diff, a.size());
    CHECK (a.size() == b.size() && diff == 0, "offline bounces are bit-identical");
}

// ---- Q5 ----------------------------------------------------------------------------------------------------
void q5_stress()
{
    std::printf ("\n[Q5] Automation stress (random kernel parameters every block, 96 kHz)\n");
    const double fs = 96000.0;
    const int block = 64;
    PhantomProcessorCore core;
    core.prepare (fs, block);
    PhantomTelemetryConsumer consumer;
    std::mt19937 rng (5);
    std::uniform_real_distribution<float> u (0.0f, 1.0f);
    std::normal_distribution<float> g (0.0f, 0.3f);
    std::vector<float> L (block), R (block);
    long nonFinite = 0, frames = 0, fetchMisses = 0;
    std::set<std::uint32_t> gensSeen;
    gAudioAllocs = 0;
    const auto t0 = std::chrono::steady_clock::now();
    int iter = 0;
    while (std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() < 2.0)
    {
        {
            AudioScope a;
            if (iter % 3 == 0)
            {
                core.setParameter (params::shape, float (int (u (rng) * 4)));
                core.setParameter (params::smearMs, 1.0f + 39.0f * u (rng) * u (rng));
                core.setParameter (params::focusHz, 20.0f + 980.0f * u (rng));
                core.setParameter (params::stereo, u (rng) < 0.5f ? 0.0f : 1.0f);
                core.setParameter (params::outputDb, -24.0f + 36.0f * u (rng));
            }
            for (int i = 0; i < block; ++i)
            {
                L[std::size_t (i)] = g (rng);
                R[std::size_t (i)] = g (rng);
            }
            core.process (L.data(), R.data(), block, false);
            for (int i = 0; i < block; ++i)
                nonFinite += ! std::isfinite (L[std::size_t (i)]) || ! std::isfinite (R[std::size_t (i)]);
        }
        ++iter;
        if (iter % 4 == 0) // GUI: ~ every 4 blocks
        {
            frames += consumer.tick (core.telemetry(), &core.getMetering(), 0.0,
                                     [&] (std::uint32_t gen, KernelResponse& r) { return core.getWorker().getResponse (gen, r); });
            const auto& v = consumer.getView();
            if (v.hasFrame)
            {
                gensSeen.insert (v.frame.kernelGeneration);
                fetchMisses += v.kernelGeneration != v.frame.kernelGeneration;
            }
        }
        std::this_thread::sleep_for (std::chrono::microseconds (300)); // ~ 2x real time at 64 / 96k
    }
    // stop moving, settle, check convergence to the final key
    core.setParameter (params::outputDb, 0.0f);
    const bool settled = settle (core, L, R, block, 10.0);
    KernelResponse r;
    const bool have = core.getWorker().getResponse (core.getEngine().kernelGeneration(), r);
    const auto k = core.currentKey();
    std::printf ("  %d blocks, %ld telemetry frames, designs %u, cache hits %u, posts %u, generations shown %zu, GUI fetch misses %ld\n",
                 iter, frames, core.getWorker().designsCompleted(), core.getWorker().cacheHits(), core.getWorker().postsCompleted(), gensSeen.size(), fetchMisses);
    std::printf ("  non-finite samples %ld, audio-thread allocations %ld, final kernel taps %u (key wants %zu)\n", nonFinite, gAudioAllocs.load(),
                 have ? r.taps : 0u, key::tapsOf (k));
    CHECK (nonFinite == 0, "finite output");
    CHECK (gAudioAllocs.load() == 0, "no allocation on the audio thread");
    CHECK (settled && have && r.taps == key::tapsOf (k), "converges to the final key");
    CHECK (fetchMisses == 0, "every generation shown by telemetry had a filed KernelResponse");
}

// ---- Q6 ----------------------------------------------------------------------------------------------------
void q6_bypassGain()
{
    std::printf ("\n[Q6] Bypass, output gain, metering\n");
    const double fs = 48000.0;
    const int block = 256;
    std::mt19937 rng (6);
    for (int host = 0; host < 2; ++host)
    {
        PhantomProcessorCore core;
        core.setParameter (params::smearMs, 20.0f);
        core.setParameter (params::outputDb, -6.0f); // bypass must also bypass the output gain
        core.prepare (fs, block);
        const auto x = transients (std::size_t (fs), fs, rng);
        std::vector<float> L (x), R (x);
        if (! host)
            core.setParameter (params::bypass, 1.0f);
        for (std::size_t pos = 0; pos < x.size(); pos += block)
            core.process (L.data() + pos, R.data() + pos, block, host == 1);
        double err = 0.0;
        for (std::size_t i = std::size_t (0.05 * fs); i < x.size(); ++i)
            err = std::max (err, double (std::fabs (L[i] - x[i])));
        std::printf ("  %s bypass (Output -6 dB): max |out - in| after the 30 ms fade = %.2e, activeVoiceOrModeCount %u\n", host ? "host" : "parameter",
                     err, core.getMetering().activeVoiceOrModeCount.load());
        CHECK (err == 0.0, "bypass is bit-transparent after the fade");
        CHECK (core.getMetering().activeVoiceOrModeCount.load() == 0, "metering reports no active kernel");
    }
    PhantomProcessorCore core;
    core.setParameter (params::outputDb, -12.0f);
    core.prepare (fs, block);
    std::vector<float> L (block), R (block);
    float peakIn = 0, peakOut = 0;
    for (int b = 0; b < 100; ++b)
    {
        for (int i = 0; i < block; ++i)
            L[std::size_t (i)] = R[std::size_t (i)] = 0.5f * std::sin (float (b * block + i) * 0.05f);
        for (float v : L) peakIn = std::max (peakIn, std::fabs (v));
        core.process (L.data(), R.data(), block, false);
        for (float v : L) peakOut = std::max (peakOut, std::fabs (v));
    }
    const float mIn = core.getMetering().inputPeakL.load(), mOut = core.getMetering().outputPeakL.load();
    std::printf ("  output -12 dB (set before prepare, no ramp): sine peak %.2f dB; meters in %.3f out %.3f, active %u\n",
                 db (peakOut / peakIn), double (mIn), double (mOut), core.getMetering().activeVoiceOrModeCount.load());
    CHECK (std::fabs (db (peakOut / peakIn) + 12.0) < 0.3, "output gain");
    CHECK (std::fabs (mIn - peakIn) < 1e-6f && mOut > 0.1f && mOut < 0.2f, "metering peaks merged");
    CHECK (core.getMetering().activeVoiceOrModeCount.load() == 1, "one kernel slot active when settled");
}

// ---- Q7 ----------------------------------------------------------------------------------------------------
void q7_consumer()
{
    std::printf ("\n[Q7] Telemetry consumer\n");
    using C = PhantomTelemetryConsumer;
    auto ring = std::make_unique<C::Ring>();
    C c;
    int fetchCalls = 0;
    bool fetchOk = false;
    auto fetch = [&] (std::uint32_t gen, KernelResponse& r) {
        ++fetchCalls;
        if (! fetchOk)
            return false;
        r = {};
        r.taps = gen * 10;
        return true;
    };
    auto frame = [] (std::uint32_t seq, float peak, std::uint32_t gen) {
        PhantomTelemetryFrame f {};
        f.sequence = seq;
        f.sampleRate = 48000.0f;
        f.kernelGeneration = gen;
        f.inputPeak = peak;
        f.outputPeak = peak * 0.5f;
        for (std::size_t i = 0; i < kTracePoints; ++i)
            f.inMax[i] = float (seq) + float (i) / 100.0f;
        return f;
    };
    for (std::uint32_t s = 1; s <= 3; ++s)
        ring->tryPush (frame (s, s == 2 ? 0.9f : 0.1f, 7));
    CHECK (c.tick (*ring, nullptr, 1.0, fetch) == 3, "drains 3 frames");
    auto v = c.getView();
    CHECK (v.live && v.scopeCount == 96, "scope holds 3 frames (%d)", v.scopeCount);
    CHECK (v.scopeInMax[C::kScopePoints - 1] == 3.31f && v.scopeInMax[C::kScopePoints - 96] == 1.0f, "scope right-aligned, oldest first");
    CHECK (v.frame.inputPeak == 0.9f && v.frame.outputPeak == 0.45f, "peaks accumulated over the tick");
    CHECK (! v.hasKernel && fetchCalls == 1, "failed fetch leaves no kernel");
    fetchOk = true;
    c.tick (*ring, nullptr, 1.01, fetch);
    v = c.getView();
    CHECK (v.hasKernel && v.kernelGeneration == 7 && v.kernel.taps == 70 && fetchCalls == 2, "fetch retried next tick");
    c.tick (*ring, nullptr, 1.02, fetch);
    CHECK (fetchCalls == 2, "no refetch for an unchanged generation");
    for (std::uint32_t s = 4; s <= 12; ++s)
        ring->tryPush (frame (s, 0.1f, 8));
    c.tick (*ring, nullptr, 1.03, fetch);
    v = c.getView();
    CHECK (v.scopeCount == C::kScopePoints && v.kernelGeneration == 8, "scope full after 9 more frames, new generation fetched");
    ring->tryPush (frame (20, 0.1f, 8)); // gap
    c.tick (*ring, nullptr, 1.04, fetch);
    CHECK (c.getView().scopeCount == 32, "sequence gap restarts the scope");
    c.tick (*ring, nullptr, 1.04 + C::kLiveTimeout + 0.01, fetch);
    CHECK (! c.getView().live && c.getView().frame.inputPeak == 0.0f, "live timeout clears peaks");
    for (int i = 0; i < 100; ++i)
        ring->tryPush (frame (100 + std::uint32_t (i), 0.1f, 8));
    CHECK (c.tick (*ring, nullptr, 3.0, fetch) == C::kMaxPopsPerTick, "bounded drain");
    c.discardPending (*ring);
    CHECK (c.getView().scopeCount == 0 && c.tick (*ring, nullptr, 3.1, fetch) == 0, "discardPending empties ring and scope");
}

// ---- Q8 ----------------------------------------------------------------------------------------------------
void q8_params()
{
    std::printf ("\n[Q8] Parameter text\n");
    using namespace params;
    float v = 0;
    CHECK (formatValue (shape, 3) == "Littlewood Grain", "shape 3 labelled Littlewood Grain");
    CHECK (parseValue (shape, "littlewood", v) && v == 3.0f, "parse Littlewood");
    CHECK (parseValue (shape, "Littlewood Grain", v) && v == 3.0f, "parse Littlewood Grain");
    CHECK (parseValue (shape, "scatter", v) && v == 2.0f, "parse Scatter");
    CHECK (parseValue (stereo, "M/S Wide", v) && v == 1.0f && parseValue (stereo, "wide", v) && v == 1.0f, "parse M/S Wide");
    CHECK (formatValue (smearMs, 12.34f) == "12.3 ms" && parseValue (smearMs, "12 ms", v) && v == 12.0f, "smear text");
    CHECK (formatValue (focusHz, 141.4f) == "141 Hz" && parseValue (focusHz, "0.2k", v) && v == 200.0f, "focus text");
    CHECK (formatValue (outputDb, -6.0f) == "-6.0 dB" && parseValue (outputDb, "-30", v) && v == -24.0f, "output text + clamp");
    CHECK (formatValue (bypass, 1) == "On" && parseValue (bypass, "off", v) && v == 0.0f, "bypass text");
    CHECK (! parseValue (smearMs, "abc", v), "junk rejected");
    const double skS = skewFactor (spec (smearMs)), skF = skewFactor (spec (focusHz));
    auto mid = [] (const Spec& s, double sk) { return s.minValue + (s.maxValue - s.minValue) * std::pow (0.5, 1.0 / sk); };
    std::printf ("  skew: smear %.4f (mid %.3f ms), focus %.4f (mid %.2f Hz)\n", skS, mid (spec (smearMs), skS), skF, mid (spec (focusHz), skF));
    CHECK (std::fabs (mid (spec (smearMs), skS) - 6.3246) < 1e-3 && std::fabs (mid (spec (focusHz), skF) - 141.42) < 1e-2, "skew centres");
    for (int i = 0; i < count; ++i)
        CHECK (spec (i).hostId == std::uint32_t (i + 1), "HostID %d", i + 1);
}

// ---- Q9 ----------------------------------------------------------------------------------------------------
void q9_lifecycle()
{
    std::printf ("\n[Q9] Lifecycle\n");
    PhantomProcessorCore core;
    std::vector<float> L (512), R (512);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i)
    {
        const double fs = (i % 3 == 0) ? 44100.0 : (i % 3 == 1 ? 48000.0 : 96000.0);
        core.prepare (fs, 512);
        core.setParameter (params::smearMs, 2.0f + float (i % 7));
        core.process (L.data(), R.data(), 512, false);
        if (i % 2)
            core.release();
    }
    core.release();
    const double t = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("  50 prepare / release cycles across 44.1 / 48 / 96 kHz with requests in flight: %.0f ms, no deadlock\n", t * 1e3);
    CHECK (! core.getWorker().isRunning(), "worker stopped after release");
    CHECK (core.tailSamples() == 0, "no tail when released");

    // cache: A -> B -> A reuses A
    PhantomProcessorCore c2;
    c2.prepare (48000.0, 256);
    std::vector<float> l (256), r (256);
    c2.setParameter (params::shape, 2.0f);
    settle (c2, l, r, 256, 10.0);
    c2.setParameter (params::shape, 0.0f);
    settle (c2, l, r, 256, 10.0);
    std::printf ("  Fall -> Scatter -> Fall: designs %u, cache hits %u; tail %d samples @ 48k\n", c2.getWorker().designsCompleted(),
                 c2.getWorker().cacheHits(), c2.tailSamples());
    CHECK (c2.getWorker().designsCompleted() == 2 && c2.getWorker().cacheHits() == 1, "returning to a kernel reuses the cache");
    CHECK (c2.tailSamples() == 1921, "tail = 40 ms kernel + 1");
    c2.prepare (48000.0, 256); // same rate: cache kept
    CHECK (c2.getWorker().designsCompleted() == 2, "re-prepare at the same rate reuses the cache");
    c2.prepare (96000.0, 256);
    CHECK (c2.getWorker().designsCompleted() == 3, "rate change redesigns");
}

} // namespace

int main (int argc, char** argv)
{
    test::SectionFilter run { argc, argv };
    std::printf ("T-009 PHANTOM TRANSIENT processor-logic validation\n");
    if (run ("Q1")) q1_key();
    if (run ("Q2")) q2_async();
    if (run ("Q3")) q3_endToEnd();
    if (run ("Q4")) q4_offline();
    if (run ("Q5")) q5_stress();
    if (run ("Q6")) q6_bypassGain();
    if (run ("Q7")) q7_consumer();
    if (run ("Q8")) q8_params();
    if (run ("Q9")) q9_lifecycle();
    return test::summarise();
}

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT background kernel designer (T-009, ADR-008 §4). Framework-free.
//
// Kernel design (phantom_kernels.h) allocates and takes 1-800 ms, so it never runs on the audio thread:
//
//   audio thread     makeDesignKey() + request(key)        wait-free: arithmetic + one atomic store
//   worker thread    polls the requested key every kPollMs; on change designs (or takes from an LRU cache) the
//                    kernel pair + KernelResponse, files the response under a new generation id, then posts the
//                    kernels to PhantomEngine's lock-free "latest wins" mailbox. The engine crossfades
//                    equal-gain over 30 ms and reports the generation in every telemetry frame.
//   GUI thread       getResponse (generation) — mutex shared with the worker only (never the audio thread).
//   message thread   prepare() / designNow() / start() / stop() with the worker stopped and audio not running.
//
// Design key: the quantised parameters reduced to what actually changes the kernel, so knob moves that land on
// the same kernel never redesign or crossfade:
//   * smear is quantised to 1/24 octave (params::quantiseSmearMs) and keyed by the resulting tap count
//     (Littlewood: by the snapped bank length — many Smear values share one ±1 kernel);
//   * focus is quantised to 1/12 octave and only keyed for Fall / Rise (Scatter and Littlewood ignore it).
//   bit 31 valid | bits 29-30 shape | bit 28 stereo | bits 14-27 taps (< 16384) | bits 0-6 focus step (1/12 oct).

#pragma once

#include "phantom_engine.h"
#include "phantom_kernels.h"
#include "phantom_params.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace sousa::phantom
{

using DesignKey = std::uint32_t;

namespace key
{
    inline constexpr DesignKey kValid = 1u << 31;

    inline int shapeOf (DesignKey k) noexcept { return int ((k >> 29) & 3u); }
    inline int stereoOf (DesignKey k) noexcept { return int ((k >> 28) & 1u); }
    inline std::size_t tapsOf (DesignKey k) noexcept { return std::size_t ((k >> 14) & 0x3FFFu); }
    inline int focusStepOf (DesignKey k) noexcept { return int (k & 0x7Fu); }
} // namespace key

/// Max kernel length for a rate: the 40 ms Smear maximum (same formula as PhantomEngine::prepare).
inline std::size_t maxTapsFor (double sampleRate) noexcept
{
    return std::size_t (std::ceil (double (params::spec (params::smearMs).maxValue) * 1e-3 * sampleRate)) + 1;
}

/// Display-unit parameter values -> design key. Allocation-free (audio-thread safe).
inline DesignKey makeDesignKey (float shapeValue, float smearMsValue, float focusHzValue, float stereoValue, double sampleRate) noexcept
{
    const int sh = params::toInt (params::legalise (params::shape, shapeValue));
    const int st = params::toInt (params::legalise (params::stereo, stereoValue));

    KernelSpec s;
    s.shape = Shape (sh);
    s.smearMs = params::quantiseSmearMs (smearMsValue);
    s.sampleRate = sampleRate;
    s.maxTaps = std::min<std::size_t> (maxTapsFor (sampleRate), 0x3FFFu);
    const std::size_t taps = designedLength (s);

    int focusStep = 0;
    if (s.shape == Shape::Fall || s.shape == Shape::Rise)
        focusStep = int (std::lround (12.0 * std::log2 (double (params::quantiseFocusHz (focusHzValue)))));

    return key::kValid | (DesignKey (sh & 3) << 29) | (DesignKey (st & 1) << 28) | (DesignKey (taps & 0x3FFFu) << 14)
           | DesignKey (focusStep & 0x7F);
}

/// Design key -> kernel spec (the inverse used by the worker).
inline KernelSpec specFromKey (DesignKey k, double sampleRate) noexcept
{
    KernelSpec s;
    s.shape = Shape (key::shapeOf (k));
    s.sampleRate = sampleRate;
    s.maxTaps = maxTapsFor (sampleRate);
    s.smearMs = double (key::tapsOf (k)) * 1e3 / sampleRate; // kernelLength() rounds back to exactly tapsOf(k)
    const int step = key::focusStepOf (k);
    s.focusHz = step > 0 ? double (params::legalise (params::focusHz, float (std::exp2 (double (step) / 12.0))))
                         : double (params::spec (params::focusHz).defaultValue);
    s.seed = 1;
    return s;
}

class PhantomKernelWorker
{
public:
    static constexpr int kPollMs = 5;          ///< idle poll period (design starts <= 5 ms after a change)
    static constexpr std::size_t kCacheSize = 16;
    /// Generations kept for the GUI. The worker posts at most once per kPollMs (<= 7 per 30 ms fade), so the
    /// audible generation stays filed even during a fast sweep at any host block size.
    static constexpr std::size_t kResponseHistory = 32;

    explicit PhantomKernelWorker (PhantomEngine& engineToFeed) : engine (engineToFeed) {}
    ~PhantomKernelWorker() { stop(); }

    PhantomKernelWorker (const PhantomKernelWorker&) = delete;
    PhantomKernelWorker& operator= (const PhantomKernelWorker&) = delete;

    //==============================================================================
    // Message thread, worker stopped, after engine.prepare().

    void prepare (double newSampleRate)
    {
        if (newSampleRate != sampleRate)
            cache.clear(); // tap counts and responses depend on the rate
        sampleRate = newSampleRate;
    }

    /// Designs (or reuses) the kernel for `k` and loads it into the engine without a fade.
    void designNow (DesignKey k)
    {
        auto pair = obtain (k);
        const auto gen = fileResponse (*pair);
        engine.setKernelsImmediately (*pair, gen);
        postedKey = k;
        requested.store (k, std::memory_order_release);
        postedKeyPublic.store (k, std::memory_order_release);
    }

    void start()
    {
        if (thread.joinable())
            return;
        {
            std::lock_guard lock (wakeMutex);
            quit = false;
        }
        thread = std::thread ([this] { run(); });
    }

    void stop()
    {
        {
            std::lock_guard lock (wakeMutex);
            quit = true;
        }
        wake.notify_all();
        if (thread.joinable())
            thread.join();
    }

    bool isRunning() const noexcept { return thread.joinable(); }

    //==============================================================================
    // Audio thread (wait-free).

    void request (DesignKey k) noexcept { requested.store (k, std::memory_order_release); }

    /// True once the kernel for `k` has been handed to the engine (it may still be waiting for a running fade).
    bool hasPosted (DesignKey k) const noexcept { return postedKeyPublic.load (std::memory_order_acquire) == k; }

    //==============================================================================
    // GUI thread.

    /// The KernelResponse filed under `generation` (the id in PhantomTelemetryFrame::kernelGeneration).
    bool getResponse (std::uint32_t gen, KernelResponse& out) const
    {
        std::lock_guard lock (responseMutex);
        for (const auto& r : responses)
            if (r.generation == gen && gen != 0)
                return (out = r.response), true;
        return false;
    }

    //==============================================================================
    // Statistics (tests / diagnostics).
    std::uint32_t designsCompleted() const noexcept { return designs.load (std::memory_order_relaxed); }
    std::uint32_t cacheHits() const noexcept { return hits.load (std::memory_order_relaxed); }
    std::uint32_t postsCompleted() const noexcept { return posts.load (std::memory_order_relaxed); }

private:
    struct CacheEntry
    {
        DesignKey key = 0;
        std::shared_ptr<const KernelPair> pair;
    };

    struct FiledResponse
    {
        std::uint32_t generation = 0;
        KernelResponse response;
    };

    std::shared_ptr<const KernelPair> obtain (DesignKey k)
    {
        for (std::size_t i = 0; i < cache.size(); ++i)
            if (cache[i].key == k)
            {
                auto entry = cache[i];
                cache.erase (cache.begin() + std::ptrdiff_t (i));
                cache.insert (cache.begin(), entry); // most recent first
                hits.fetch_add (1, std::memory_order_relaxed);
                return entry.pair;
            }

        auto pair = std::make_shared<KernelPair> (designKernelPair (specFromKey (k, sampleRate), Stereo (key::stereoOf (k))));
        designs.fetch_add (1, std::memory_order_relaxed);
        cache.insert (cache.begin(), CacheEntry { k, pair });
        if (cache.size() > kCacheSize)
            cache.pop_back();
        return pair;
    }

    std::uint32_t fileResponse (const KernelPair& pair)
    {
        std::lock_guard lock (responseMutex);
        const auto gen = ++generation;
        responses[responseHead] = FiledResponse { gen, pair.response };
        responseHead = (responseHead + 1) % kResponseHistory;
        return gen;
    }

    void run()
    {
        for (;;)
        {
            {
                std::unique_lock lock (wakeMutex);
                if (quit)
                    return;
                const DesignKey want = requested.load (std::memory_order_acquire);
                if (want == 0 || want == postedKey)
                {
                    wake.wait_for (lock, std::chrono::milliseconds (kPollMs), [this] { return quit; });
                    continue;
                }
            }

            // Latest wins: whatever is requested now is designed; if it changes meanwhile the next loop catches
            // up and the engine's mailbox replaces the not-yet-played kernel.
            const DesignKey k = requested.load (std::memory_order_acquire);
            auto pair = obtain (k);
            const auto gen = fileResponse (*pair);
            while (! engine.postKernels (*pair, gen)) // busy only while the audio thread copies the mailbox out
            {
                if (quitRequested())
                    return;
                std::this_thread::sleep_for (std::chrono::microseconds (200));
            }
            posts.fetch_add (1, std::memory_order_relaxed);
            postedKey = k;
            postedKeyPublic.store (k, std::memory_order_release);

            // Rate limit: at most one post per poll period (bounds generations filed during one 30 ms fade).
            std::unique_lock lock (wakeMutex);
            wake.wait_for (lock, std::chrono::milliseconds (kPollMs), [this] { return quit; });
        }
    }

    bool quitRequested()
    {
        std::lock_guard lock (wakeMutex);
        return quit;
    }

    PhantomEngine& engine;
    double sampleRate = 0.0;

    std::atomic<DesignKey> requested { 0 };
    std::atomic<DesignKey> postedKeyPublic { 0 };
    DesignKey postedKey = 0; // worker thread (or message thread while stopped)

    std::vector<CacheEntry> cache; // worker thread (or message thread while stopped)

    mutable std::mutex responseMutex; // worker <-> GUI only
    std::array<FiledResponse, kResponseHistory> responses {};
    std::size_t responseHead = 0;
    std::uint32_t generation = 0;

    std::mutex wakeMutex;
    std::condition_variable wake;
    bool quit = false;
    std::thread thread;

    std::atomic<std::uint32_t> designs { 0 }, hits { 0 }, posts { 0 };
};

} // namespace sousa::phantom

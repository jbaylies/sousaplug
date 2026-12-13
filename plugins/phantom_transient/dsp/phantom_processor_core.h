// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT processor core (T-009). Framework-free: everything PhantomTransientProcessor does except
// talking to YUP, so the threading and parameter logic is unit-tested without building YUP
// (tests/dsp/phantom_processor_validation.cpp).
//
//   * Owns PhantomEngine (heap: the 64-frame telemetry ring is ~36 KB), PhantomKernelWorker and the host
//     MeteringSnapshot.
//   * setParameter(): display values, any order. output_db and bypass are applied at the call (the processor
//     calls it at automation offsets, so they are sample-accurate); kernel parameters are reduced to a design
//     key and requested from the worker at the next process() call (one atomic store, no allocation).
//   * prepare(): stops the worker, prepares the engine, designs the current kernel synchronously (so the first
//     block is already correct), restarts the worker. Reports 0 latency; tail = longest kernel.
//   * process(): in place, stereo or mono (mono runs as L = R through the stereo engine: identical to the Linked
//     mid path). Allocation-free and lock-free in real-time mode.
//   * Offline rendering (host bounce): process (…, offline = true) waits for the worker to post the requested
//     kernel before rendering, so automated kernel changes land at the same audio time on every bounce. This
//     is the only blocking path and it is never taken in real-time mode.

#pragma once

#include "phantom_engine.h"
#include "phantom_kernel_worker.h"
#include "phantom_params.h"

#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

namespace sousa::phantom
{

class PhantomProcessorCore
{
public:
    using TelemetryRing = PhantomEngine::TelemetryRing;

    /// Upper bound for the offline wait per block (a 40 ms Scatter M/S design at 192 kHz takes ~1.6 s).
    static constexpr double kOfflineWaitSeconds = 10.0;

    PhantomProcessorCore()
        : engine (std::make_unique<PhantomEngine>())
        , worker (std::make_unique<PhantomKernelWorker> (*engine))
    {
        for (int i = 0; i < params::count; ++i)
            values[std::size_t (i)] = params::spec (i).defaultValue;
        engine->setMeteringSnapshot (&metering);
    }

    ~PhantomProcessorCore() { worker->stop(); }

    PhantomProcessorCore (const PhantomProcessorCore&) = delete;
    PhantomProcessorCore& operator= (const PhantomProcessorCore&) = delete;

    //==============================================================================
    /// Display value (ms, Hz, dB, choice index, 0/1). Audio thread while running; any thread while stopped.
    void setParameter (int index, float value) noexcept
    {
        if (index < 0 || index >= params::count)
            return;
        values[std::size_t (index)] = params::legalise (index, value);
        if (index == params::outputDb)
            engine->setOutputGainDb (values[std::size_t (index)]);
        else if (index == params::bypass)
            engine->setBypassed (values[std::size_t (index)] >= 0.5f || hostBypassed);
    }

    float getParameter (int index) const noexcept { return values[std::size_t (index)]; }

    /// Message thread, audio stopped. Allocates and designs the current kernel synchronously.
    void prepare (double sampleRate, int maxBlockSize)
    {
        worker->stop();
        maxBlock = std::size_t (std::max (1, maxBlockSize));
        engine->prepare (sampleRate, maxBlock);
        monoScratch.assign (maxBlock, 0.0f);
        worker->prepare (sampleRate);
        engine->setOutputGainDb (values[params::outputDb]);
        engine->setBypassed (values[params::bypass] >= 0.5f);
        engine->reset(); // snaps gain and bypass fade to their targets
        requestedKey = currentKey();
        worker->designNow (requestedKey);
        prepared = true;
        worker->start();
    }

    /// Message thread. Stops the worker; the engine keeps its buffers until the next prepare().
    void release()
    {
        worker->stop();
        engine->reset();
        prepared = false;
    }

    /// Clears audio history (host flush / transport jump). Audio thread or audio stopped.
    void reset() noexcept { engine->reset(); }

    /// In place. `right` may be null (mono). `hostBypassed` comes from processBlockBypassed().
    void process (float* left, float* right, int numSamples, bool isHostBypassed, bool offline = false) noexcept
    {
        if (! prepared || numSamples <= 0 || left == nullptr)
            return;

        if (isHostBypassed != hostBypassed)
        {
            hostBypassed = isHostBypassed;
            engine->setBypassed (values[params::bypass] >= 0.5f || hostBypassed);
        }

        const DesignKey k = currentKey();
        if (k != requestedKey)
        {
            requestedKey = k;
            worker->request (k);
        }
        if (offline)
            waitForWorker (k);

        if (right != nullptr)
        {
            engine->process (left, right, std::size_t (numSamples));
            return;
        }

        // Mono: run L = R (side = 0), keep L.
        std::size_t done = 0;
        while (done < std::size_t (numSamples))
        {
            const std::size_t n = std::min (std::size_t (numSamples) - done, maxBlock);
            std::copy_n (left + done, n, monoScratch.data());
            engine->process (left + done, monoScratch.data(), n);
            done += n;
        }
    }

    //==============================================================================
    /// Samples of output after the input goes silent (longest kernel at this rate).
    int tailSamples() const noexcept { return prepared ? int (engine->maxKernelTaps()) : 0; }

    DesignKey currentKey() const noexcept
    {
        return makeDesignKey (values[params::shape], values[params::smearMs], values[params::focusHz], values[params::stereo],
                              engine->sampleRate());
    }

    TelemetryRing& telemetry() noexcept { return engine->telemetry(); }
    MeteringSnapshot& getMetering() noexcept { return metering; }
    PhantomKernelWorker& getWorker() noexcept { return *worker; }
    const PhantomKernelWorker& getWorkerConst() const noexcept { return *worker; }
    PhantomEngine& getEngine() noexcept { return *engine; }

private:
    void waitForWorker (DesignKey k) noexcept
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double> (kOfflineWaitSeconds);
        while (! worker->hasPosted (k) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for (std::chrono::microseconds (500));
    }

    std::unique_ptr<PhantomEngine> engine;
    std::unique_ptr<PhantomKernelWorker> worker;
    MeteringSnapshot metering;

    std::array<float, std::size_t (params::count)> values {};
    std::vector<float> monoScratch;
    std::size_t maxBlock = 512;
    DesignKey requestedKey = 0;
    bool hostBypassed = false;
    bool prepared = false;
};

} // namespace sousa::phantom

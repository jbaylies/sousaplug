// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT · 02 — YUP AudioProcessor (T-009).
//
// A thin YUP adaptor around sousa::phantom::PhantomProcessorCore (plugins/phantom_transient/dsp/):
//  * 6 locked parameters built from params::kSpecs (ADR-008: explicit HostID 1-6 and string IDs; HostID 5 is
//    the OutputGain category, HostID 6 the host bypass via withBypass (true)).
//  * Stereo main in/out (mono/mono also accepted). Zero latency (setLatencySamples (0)); tail = 40 ms kernel.
//  * processBlock splits the host block at every parameter-automation offset: output_db and bypass are
//    sample-accurate; kernel parameters (shape, smear, focus, stereo) are quantised into a design key that the
//    background PhantomKernelWorker designs off the audio thread and the engine crossfades in over 30 ms.
//    Offline rendering (isOfflineProcessing) waits for the worker so bounces are deterministic.
//  * Versioned DataTree state ("PhantomTransientState", version 1), restored by string ID with safe defaults.
//  * DSP -> GUI: PhantomTelemetryFrame every 256 samples into a LockFreeTelemetryRing<.., 64> plus a
//    sousa::MeteringSnapshot; KernelResponse curves by kernel generation from the worker (mutex shared with the
//    worker only, never touched by the audio thread).

#pragma once

#include <yup_audio_processors/yup_audio_processors.h>

#include "../dsp/phantom_processor_core.h"

#include <array>
#include <memory>

class PhantomTransientProcessor final : public yup::AudioProcessor
{
public:
    static constexpr int kStateVersion = 1;
    static constexpr const char* kStateType = "PhantomTransientState";

    using TelemetryRing = sousa::phantom::PhantomProcessorCore::TelemetryRing;

    PhantomTransientProcessor();
    ~PhantomTransientProcessor() override;

    //==============================================================================
    using yup::AudioProcessor::processBlock;         // keep the (unused) double overloads visible
    using yup::AudioProcessor::processBlockBypassed;

    void prepareToPlay (const yup::AudioSpec& spec) override;
    void releaseResources() override;
    void processBlock (yup::AudioProcessContext<float>& context) override;
    void processBlockBypassed (yup::AudioProcessContext<float>& context) override;
    void flush() override;

    /// A finite FIR: output ends one kernel length (<= 40 ms) after the input does.
    int getTailSamples() override { return core.tailSamples(); }

    bool isBusLayoutSupported (const yup::AudioBusLayout& layout) const override;

    //==============================================================================
    bool hasEditor() const override { return true; }
    yup::AudioProcessorEditor* createEditor() override;

    //==============================================================================
    int getCurrentPreset() const noexcept override { return 0; }
    void setCurrentPreset (int) noexcept override {}
    int getNumPresets() const override { return 0; }
    yup::String getPresetName (int) const override { return {}; }
    void setPresetName (int, yup::StringRef) override {}

    bool supportsDataTreeState() const noexcept override { return true; }
    yup::Result saveStateIntoDataTree (yup::DataTree& state) override;
    yup::Result loadStateFromDataTree (const yup::DataTree& state) override;

    //==============================================================================
    // Message-thread consumers (editor)
    TelemetryRing& getTelemetryRing() noexcept { return core.telemetry(); }
    sousa::MeteringSnapshot& getMetering() noexcept { return core.getMetering(); }

    /// KernelResponse for a telemetry frame's kernelGeneration (GUI thread; false if not filed yet).
    bool getKernelResponse (std::uint32_t generation, sousa::phantom::KernelResponse& out) const
    {
        return core.getWorkerConst().getResponse (generation, out);
    }

    yup::AudioParameter::Ptr getParameter (sousa::phantom::params::Index index) const { return parameters[std::size_t (index)]; }

private:
    static yup::AudioBusLayout makeBusLayout();
    void render (yup::AudioProcessContext<float>& context, bool hostBypassed) noexcept;

    std::array<yup::AudioParameter::Ptr, std::size_t (sousa::phantom::params::count)> parameters;
    sousa::phantom::PhantomProcessorCore core;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhantomTransientProcessor)
};

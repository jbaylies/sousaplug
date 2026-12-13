// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VELVET TORUS & THORP BUTTERFLY · 07 · Families 144 + 238 — YUP AudioProcessor (T-019).
//
// A thin YUP adaptor around sousa::velvet::VelvetEngine (plugins/velvet_torus/dsp/velvet_engine.h):
//  * 11 parameters built from params::kSpecs (explicit HostID 1-11 and string IDs; HostID 10 is the OutputGain
//    category, HostID 11 the host bypass via withBypass (true)).
//  * Buses: stereo in/out (mono/mono also accepted).
//  * Latency: 0 samples at every rate. Mix 0 % and bypass deliver the input bit-exactly.
//  * processBlock splits the host block at every parameter-automation offset: every parameter is sample-accurate
//    (the engine smooths each one), so output is independent of the host block size.
//  * Versioned DataTree state ("VelvetTorusState", version 1), restored by string ID with safe defaults.
//  * DSP -> GUI: VelvetTelemetryFrame every 256 samples into a LockFreeTelemetryRing<.., 32> plus a
//    sousa::MeteringSnapshot. Both are owned by the engine / processor and drained by the editor.

#pragma once

#include <yup_audio_processors/yup_audio_processors.h>

#include "../dsp/velvet_engine.h"

#include <array>
#include <memory>

class VelvetTorusProcessor final : public yup::AudioProcessor
{
public:
    static constexpr int kStateVersion = 1;
    static constexpr const char* kStateType = "VelvetTorusState";

    using TelemetryRing = sousa::velvet::VelvetEngine::TelemetryRing;

    VelvetTorusProcessor();
    ~VelvetTorusProcessor() override;

    //==============================================================================
    using yup::AudioProcessor::processBlock;         // keep the (unused) double overloads visible
    using yup::AudioProcessor::processBlockBypassed;

    void prepareToPlay (const yup::AudioSpec& spec) override;
    void releaseResources() override;
    void processBlock (yup::AudioProcessContext<float>& context) override;
    void processBlockBypassed (yup::AudioProcessContext<float>& context) override;
    void flush() override;

    /// Latest tap plus the Cloud ring-out (1.5 x predicted RT60).
    int getTailSamples() override { return engine->tailSamples(); }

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
    TelemetryRing& getTelemetryRing() noexcept { return engine->telemetry(); }
    sousa::MeteringSnapshot& getMetering() noexcept { return metering; }
    yup::AudioParameter::Ptr getParameter (sousa::velvet::params::Index index) const { return parameters[std::size_t (index)]; }

private:
    static yup::AudioBusLayout makeBusLayout();
    void render (yup::AudioProcessContext<float>& context, bool hostBypassed) noexcept;

    std::array<yup::AudioParameter::Ptr, std::size_t (sousa::velvet::params::count)> parameters;
    sousa::MeteringSnapshot metering;
    std::unique_ptr<sousa::velvet::VelvetEngine> engine; // 32 delay lines, FFT state and the telemetry ring on the heap

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VelvetTorusProcessor)
};

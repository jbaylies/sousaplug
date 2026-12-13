// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// DIMENSIONAL SHATTER · 03 · Family 261 — YUP AudioProcessor (T-011).
//
// A thin YUP adaptor around sousa::shatter::ShatterEngine (plugins/dimensional_shatter/dsp/shatter_engine.h):
//  * 9 parameters built from params::kSpecs (explicit HostID 1-9 and string IDs; HostID 8 is the OutputGain
//    category, HostID 9 the host bypass via withBypass (true)).
//  * Stereo main in/out (mono/mono also accepted). Zero latency (setLatencySamples (0)); tail = 1.25 x Decay.
//  * processBlock splits the host block at every parameter-automation offset: every parameter is sample-accurate
//    (the engine smooths each one), so output is independent of the host block size.
//  * Versioned DataTree state ("DimensionalShatterState", version 1), restored by string ID with safe defaults.
//  * DSP -> GUI: ShatterTelemetryFrame every 256 samples into a LockFreeTelemetryRing<.., 64> plus a
//    sousa::MeteringSnapshot. Both are owned by the engine / processor and drained by the editor.

#pragma once

#include <yup_audio_processors/yup_audio_processors.h>

#include "../dsp/shatter_engine.h"

#include <array>
#include <memory>

class DimensionalShatterProcessor final : public yup::AudioProcessor
{
public:
    static constexpr int kStateVersion = 1;
    static constexpr const char* kStateType = "DimensionalShatterState";

    using TelemetryRing = sousa::shatter::ShatterEngine::TelemetryRing;

    DimensionalShatterProcessor();
    ~DimensionalShatterProcessor() override;

    //==============================================================================
    using yup::AudioProcessor::processBlock;         // keep the (unused) double overloads visible
    using yup::AudioProcessor::processBlockBypassed;

    void prepareToPlay (const yup::AudioSpec& spec) override;
    void releaseResources() override;
    void processBlock (yup::AudioProcessContext<float>& context) override;
    void processBlockBypassed (yup::AudioProcessContext<float>& context) override;
    void flush() override;

    /// A reverb: the tail lasts 1.25 x the Decay (RT60) setting.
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
    yup::AudioParameter::Ptr getParameter (sousa::shatter::params::Index index) const { return parameters[std::size_t (index)]; }

private:
    static yup::AudioBusLayout makeBusLayout();
    void render (yup::AudioProcessContext<float>& context, bool hostBypassed) noexcept;

    std::array<yup::AudioParameter::Ptr, std::size_t (sousa::shatter::params::count)> parameters;
    sousa::MeteringSnapshot metering;
    std::unique_ptr<sousa::shatter::ShatterEngine> engine; // ~70 KB of coefficients/state + a 44 KB ring (lines on the heap)

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DimensionalShatterProcessor)
};

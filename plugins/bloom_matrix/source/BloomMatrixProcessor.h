// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BLOOM MATRIX · 05 · Families 325 / 178 / 219 — YUP AudioProcessor (T-015).
//
// A thin YUP adaptor around sousa::bloom::BloomEngine (plugins/bloom_matrix/dsp/bloom_engine.h):
//  * 10 parameters built from params::kSpecs (explicit HostID 1-10 and string IDs; HostID 9 is the OutputGain
//    category, HostID 10 the host bypass via withBypass (true)).
//  * Buses: stereo in/out (mono/mono also accepted).
//  * Latency: 0 samples (setLatencySamples (0)). The tail is reported from the current Decay.
//  * processBlock splits the host block at every parameter-automation offset: every parameter is sample-accurate
//    (the engine smooths each one), so output is independent of the host block size.
//  * Versioned DataTree state ("BloomMatrixState", version 1), restored by string ID with safe defaults.
//  * DSP -> GUI: BloomTelemetryFrame every 256 samples into a LockFreeTelemetryRing<.., 64> plus a
//    sousa::MeteringSnapshot. Both are owned by the engine / processor and drained by the editor.

#pragma once

#include <yup_audio_processors/yup_audio_processors.h>

#include "../dsp/bloom_engine.h"

#include <array>
#include <memory>

class BloomMatrixProcessor final : public yup::AudioProcessor
{
public:
    static constexpr int kStateVersion = 1;
    static constexpr const char* kStateType = "BloomMatrixState";

    using TelemetryRing = sousa::bloom::BloomEngine::TelemetryRing;

    BloomMatrixProcessor();
    ~BloomMatrixProcessor() override;

    //==============================================================================
    using yup::AudioProcessor::processBlock;         // keep the (unused) double overloads visible
    using yup::AudioProcessor::processBlockBypassed;

    void prepareToPlay (const yup::AudioSpec& spec) override;
    void releaseResources() override;
    void processBlock (yup::AudioProcessContext<float>& context) override;
    void processBlockBypassed (yup::AudioProcessContext<float>& context) override;
    void flush() override;

    /// The reverb tail: ~1.5 x Decay (to -90 dB) plus pre-delay and swell.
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
    yup::AudioParameter::Ptr getParameter (sousa::bloom::params::Index index) const { return parameters[std::size_t (index)]; }

private:
    static yup::AudioBusLayout makeBusLayout();
    void render (yup::AudioProcessContext<float>& context, bool hostBypassed) noexcept;

    std::array<yup::AudioParameter::Ptr, std::size_t (sousa::bloom::params::count)> parameters;
    sousa::MeteringSnapshot metering;
    std::unique_ptr<sousa::bloom::BloomEngine> engine; // tank (48 lines, ~1 MB at 192 kHz), pre-delay line, telemetry ring on the heap

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BloomMatrixProcessor)
};

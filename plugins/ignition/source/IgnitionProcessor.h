// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION · 01 · Family 143 — YUP AudioProcessor (T-005).
//
// A thin YUP adaptor around sousa::ignition::IgnitionEngine (plugins/ignition/dsp/ignition_engine.h):
//  * 16 locked parameters built from params::kSpecs (explicit HostID 1-16 and string IDs, HostID 16 is
//    the host bypass via withBypass (true)).
//  * Stereo main in/out (mono/mono also accepted) + one MIDI input bus for Chord Mode "MIDI held notes".
//  * processBlock splits the host block at every parameter-automation and MIDI offset, so automation is
//    sample-accurate and output is independent of the host block size.
//  * Versioned DataTree state ("IgnitionState", version 1), restored by string ID with safe defaults.
//  * DSP -> GUI: IgnitionTelemetryFrame every 256 samples into a LockFreeTelemetryRing<.., 64>, plus a
//    sousa::MeteringSnapshot. Both are owned here and drained by the editor on the message thread.

#pragma once

#include <yup_audio_processors/yup_audio_processors.h>

#include "../dsp/ignition_engine.h"

#include <array>
#include <memory>

class IgnitionProcessor final : public yup::AudioProcessor
{
public:
    static constexpr int kStateVersion = 1;
    static constexpr const char* kStateType = "IgnitionState";

    IgnitionProcessor();
    ~IgnitionProcessor() override;

    //==============================================================================
    using yup::AudioProcessor::processBlock;         // keep the (unused) double overloads visible
    using yup::AudioProcessor::processBlockBypassed;

    void prepareToPlay (const yup::AudioSpec& spec) override;
    void releaseResources() override;
    void processBlock (yup::AudioProcessContext<float>& context) override;
    void processBlockBypassed (yup::AudioProcessContext<float>& context) override;
    void flush() override;

    /// A latched voice sings on with silent input (bistable core), so the tail never ends by itself.
    int getTailSamples() override { return infiniteTailSamples; }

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
    sousa::ignition::TelemetryRing& getTelemetryRing() noexcept { return *telemetryRing; }
    sousa::MeteringSnapshot& getMetering() noexcept { return metering; }
    yup::AudioParameter::Ptr getParameter (sousa::ignition::params::Index index) const { return parameters[std::size_t (index)]; }

private:
    static yup::AudioBusLayout makeBusLayout();
    void render (yup::AudioProcessContext<float>& context, bool hostBypassed) noexcept;

    std::array<yup::AudioParameter::Ptr, std::size_t (sousa::ignition::params::count)> parameters;
    std::unique_ptr<sousa::ignition::TelemetryRing> telemetryRing; // 33 KB, kept off the processor object
    sousa::MeteringSnapshot metering;
    sousa::ignition::IgnitionEngine engine;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IgnitionProcessor)
};

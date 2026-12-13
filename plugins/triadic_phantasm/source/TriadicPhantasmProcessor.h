// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// TRIADIC PHANTASM · 04 · Family 086 — YUP AudioProcessor (T-013).
//
// A thin YUP adaptor around sousa::triadic::TriadicEngine (plugins/triadic_phantasm/dsp/triadic_engine.h):
//  * 9 parameters built from params::kSpecs (explicit HostID 1-9 and string IDs; HostID 8 is the OutputGain
//    category, HostID 9 the host bypass via withBypass (true)).
//  * Buses: stereo main in/out (mono/mono also accepted) + an optional stereo AUXILIARY "Sidechain" input
//    (Role::Auxiliary, not active by default; mono or disabled layouts accepted). When the sidechain delivers no
//    audio (bus inactive, unconnected AU element, VST3 silence flags), Ghost / Imprint run as Self until a sidechain
//    signal first appears (the engine latches it; telemetry `sidechainFallback`).
//  * Latency: the engine's look-ahead (195 samples at 44.1/48 kHz, 330 at 88.2/96 kHz, 645 at 176.4/192 kHz; always
//    < 5 ms), reported with setLatencySamples() on every prepare. The dry path is delayed by exactly the same amount,
//    so Mix is phase-coherent and a settled bypass is the bit-exact, latency-aligned input.
//  * processBlock splits the host block at every parameter-automation offset: every parameter is sample-accurate
//    (the engine smooths each one), so output is independent of the host block size.
//  * Versioned DataTree state ("TriadicPhantasmState", version 1), restored by string ID with safe defaults.
//  * DSP -> GUI: TriadicTelemetryFrame every 256 samples into a LockFreeTelemetryRing<.., 64> plus a
//    sousa::MeteringSnapshot. Both are owned by the engine / processor and drained by the editor.

#pragma once

#include <yup_audio_processors/yup_audio_processors.h>

#include "../dsp/triadic_engine.h"

#include <array>
#include <memory>

class TriadicPhantasmProcessor final : public yup::AudioProcessor
{
public:
    static constexpr int kStateVersion = 1;
    static constexpr const char* kStateType = "TriadicPhantasmState";

    using TelemetryRing = sousa::triadic::TriadicEngine::TelemetryRing;

    TriadicPhantasmProcessor();
    ~TriadicPhantasmProcessor() override;

    //==============================================================================
    using yup::AudioProcessor::processBlock;         // keep the (unused) double overloads visible
    using yup::AudioProcessor::processBlockBypassed;

    void prepareToPlay (const yup::AudioSpec& spec) override;
    void releaseResources() override;
    void processBlock (yup::AudioProcessContext<float>& context) override;
    void processBlockBypassed (yup::AudioProcessContext<float>& context) override;
    void flush() override;

    /// The wet drains the look-ahead window after the input stops.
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
    yup::AudioParameter::Ptr getParameter (sousa::triadic::params::Index index) const { return parameters[std::size_t (index)]; }

private:
    static yup::AudioBusLayout makeBusLayout();
    void render (yup::AudioProcessContext<float>& context, bool hostBypassed) noexcept;

    std::array<yup::AudioParameter::Ptr, std::size_t (sousa::triadic::params::count)> parameters;
    sousa::MeteringSnapshot metering;
    std::unique_ptr<sousa::triadic::TriadicEngine> engine; // ~10 KB state + 33 KB telemetry ring; histories, dry line, FFT on the heap

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TriadicPhantasmProcessor)
};

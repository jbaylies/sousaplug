// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for PHANTOM TRANSIENT (message thread only).
//
// Names match plugins/phantom_transient/ui/phantom.models.json 1:1. All values are numbers except `live`
// (boolean) and the fixed-length flat number arrays:
//
//   Frame (newest; peaks max-accumulated per tick)   sequence, kernelGeneration, sampleRate, smearMs, fade,
//       inputPeak, outputPeak, inputRms, outputRms, peakReductionDb, shape (0-3), stereo (0-1), bypassed (0/1),
//       inMin / inMax / outMin / outMax [32]          (newest frame's mid-channel min/max, 8 samples per bucket)
//   Metering                                          inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount
//                                                     (kernel slots audible: 2 while crossfading, 0 bypassed)
//   Derived                                           live, scopeCount,
//       scopeInMin / scopeInMax / scopeOutMin / scopeOutMax [256]  (rolling 42.7 ms @ 48 kHz, oldest first,
//                                                     right-aligned: the newest bucket is index 255)
//   Kernel curves (static per kernel generation)      kernelShownGeneration, kernelTaps, kernelRippleMaxDb,
//       kernelRippleMinDb, kernelDiracPeakDb, kernelFreqHz / kernelMagDb / kernelGroupDelayMs [48]
//                                                     (log-spaced 20 Hz .. Nyquist)
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "phantom_telemetry_consumer.h"

#include <functional>
#include <memory>
#include <vector>

class PhantomTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::phantom::PhantomTelemetryConsumer::Ring;
    using FetchResponse = std::function<bool (std::uint32_t, sousa::phantom::KernelResponse&)>;

    PhantomTelemetryModel();
    ~PhantomTelemetryModel() override;

    /// Drops queued frames (editor open) so no stale scope is shown.
    void discardPending (Ring& ring);

    /// One 60 Hz presentation: drain, accumulate, refresh kernel curves on a generation change, publish changes.
    void tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds, const FetchResponse& fetch);

    //==============================================================================
    std::vector<Property> getProperties() const override;
    yup::var getValue (const yup::Identifier& name) const override;
    void setValue (const yup::Identifier&, const yup::var&) override {} // read-only model

private:
    struct Entry
    {
        yup::Identifier name;
        yup::ComponentProperty::Type type;
        yup::var value;
    };

    void add (const char* name, yup::ComponentProperty::Type type, yup::var initial);
    void publish (bool force);
    void update (int field, yup::var newValue);

    template <typename Array>
    static yup::var toVar (const Array& values);
    static yup::var toVar (const float* values, int count);

    std::unique_ptr<sousa::phantom::PhantomTelemetryConsumer> consumer;
    std::unique_ptr<sousa::phantom::PhantomTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhantomTelemetryModel)
};

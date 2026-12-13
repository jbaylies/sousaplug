// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for IGNITION (message thread only).
//
// Names match plugins/ignition/ui/ignition.models.json 1:1 (the 19 IgnitionTelemetryFrame fields except
// `reserved`, plus the five MeteringSnapshot projections). Masks and the uint32 sequence are widened to
// exactly representable numbers; arrays are fixed-length flat number arrays; voiceState is 0-4.
//
// Derived values the GUI may bind (see IgnitionTelemetryConsumer for semantics):
//   live (boolean), latchCount, historyCount,
//   historyX / historyY / historyAge / historyBreak [256], ignitionAge / releaseAge [24] (seconds, capped 1).
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "ignition_telemetry_consumer.h"

#include <memory>
#include <vector>

class IgnitionTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::ignition::IgnitionTelemetryConsumer::Ring; // == sousa::ignition::TelemetryRing

    IgnitionTelemetryModel();
    ~IgnitionTelemetryModel() override;

    /// Drops queued frames (editor open) so no stale history is shown.
    void discardPending (Ring& ring);

    /// One 60 Hz presentation: drain, accumulate, publish changed values.
    void tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds);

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

    int add (const char* name, yup::ComponentProperty::Type type, yup::var initial);
    void publish (bool force);
    void update (int field, yup::var newValue);

    template <typename Array>
    static yup::var toVar (const Array& values);

    std::unique_ptr<sousa::ignition::IgnitionTelemetryConsumer> consumer;
    std::unique_ptr<sousa::ignition::IgnitionTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IgnitionTelemetryModel)
};

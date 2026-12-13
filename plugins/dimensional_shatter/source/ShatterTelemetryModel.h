// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for DIMENSIONAL SHATTER (message thread only).
//
// Names match plugins/dimensional_shatter/ui/shatter.models.json 1:1. All values are numbers except `live`
// (boolean) and the fixed-length flat number arrays:
//
//   Frame (newest; peaks max-accumulated per tick)   sequence, sampleRate, meshRate, dimension (2..3),
//       disorder (0..1), decaySeconds, size (0.5..2), damp (0..1), mix (0..1), inputPeak, outputPeak, inputRms,
//       outputRms, wetRms, participation (1/144..1), localization (0..1), activeNodes (1..144), meshEnergyDb,
//       centroidI, centroidJ (0..11), centroidZ (0..3), stereoBalance (-1..1), bypassed (0/1),
//       nodeLevel [144]                              (node RMS / loudest node RMS, 0..1, index n = x + 6y + 36z)
//   Metering                                         inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount
//                                                    (= round (activeNodes))
//   Derived                                          live
//   Static node layout (constant arrays [144])       nodeX, nodeY, nodeZ (3D box 0..5, 0..5, 0..3),
//                                                    nodeI, nodeJ (2D sheet 0..11)
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "shatter_telemetry_consumer.h"

#include <memory>
#include <vector>

class ShatterTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::shatter::ShatterTelemetryConsumer::Ring;

    ShatterTelemetryModel();
    ~ShatterTelemetryModel() override;

    /// Drops queued frames (editor open) so no stale lattice is shown.
    void discardPending (Ring& ring);

    /// One 60 Hz presentation: drain, accumulate, publish changes.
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

    void add (const char* name, yup::ComponentProperty::Type type, yup::var initial);
    void publish (bool force);
    void update (int field, yup::var newValue);

    template <typename Array>
    static yup::var toVar (const Array& values);

    std::unique_ptr<sousa::shatter::ShatterTelemetryConsumer> consumer;
    std::unique_ptr<sousa::shatter::ShatterTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShatterTelemetryModel)
};

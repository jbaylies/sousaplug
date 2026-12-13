// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for BLOOM MATRIX (message thread only).
//
// Names match plugins/bloom_matrix/ui/bloom.models.json 1:1 (and bloom_tight.models.json). All values are numbers
// except `live` (boolean) and the fixed-length flat number arrays:
//
//   Frame (newest; peaks max-accumulated per tick)   sequence, sampleRate, bloom, swellMs, decayS, damping,
//       predelayMs, lowCutHz, mix, width, swellRtS, crestMs, swellCrestMs, swellDepthDb, numericalRadius, matrixNorm,
//       transientGainDb, loopGain, guaranteeDb, swellShare, inputPeak, outputPeak, inputRms, outputRms, wetRms, wetDb,
//       bypassed (0/1),
//       coreEnergy [32], swellEnergy [16]        (node level 0..1 over -96..0 dBFS)
//       bloomCurve [48]                          (predicted wet envelope 0..1.2 s, 0..1 over -48..0 dB re its max)
//   Consumer                                     wetHistory [64] (live wet level, newest last, 0..1 over -72..0 dB)
//   Metering                                     inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount (active nodes 0..48)
//   Derived                                      live
//   Static (constant arrays)                     curveMs [48] (time of each bloomCurve point),
//                                                coreNeighbours [128] (node i's 4 neighbours at 4i .. 4i+3: i+1, i-1, i+4, i-4 mod 32)
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "bloom_telemetry_consumer.h"

#include <memory>
#include <vector>

class BloomTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::bloom::BloomTelemetryConsumer::Ring;

    BloomTelemetryModel();
    ~BloomTelemetryModel() override;

    /// Drops queued frames (editor open) so no stale node energies are shown.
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

    std::unique_ptr<sousa::bloom::BloomTelemetryConsumer> consumer;
    std::unique_ptr<sousa::bloom::BloomTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BloomTelemetryModel)
};

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for TRIADIC PHANTASM (message thread only).
//
// Names match plugins/triadic_phantasm/ui/triadic.models.json 1:1 (and triadic_sidechain.models.json). All values
// are numbers except `live` (boolean) and the fixed-length flat number arrays:
//
//   Frame (newest; peaks max-accumulated per tick)   sequence, sampleRate, operatorRate, latencySamples, latencyMs,
//       windowMs, oversampling, mode, effectiveMode (0 Self / 1 Ghost / 2 Imprint), alpha1, alpha2, alpha3, morph,
//       resonance, law, lowCutHz, mix, width, inputPeak, outputPeak, inputRms, outputRms, wetRms, sidechainRms,
//       sidechainPeak, envelopeDb, sidechainEnvDb, normGainDb, triadRatio, triadResonance, limiter, bypassed,
//       sidechainConnected, sidechainActive, sidechainFallback (0/1),
//       inputBands [32], wetBands [32]           (band level 0..1 over -96..0 dBFS)
//       phantomBands [32]                        (wet / (wet + dry) energy share per band, 0..1)
//   Metering                                     inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount (= effectiveMode)
//   Derived                                      live
//   Static (constant array [32])                 bandHz (geometric band centres, 40 Hz .. 20 kHz)
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "triadic_telemetry_consumer.h"

#include <memory>
#include <vector>

class TriadicTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::triadic::TriadicTelemetryConsumer::Ring;

    TriadicTelemetryModel();
    ~TriadicTelemetryModel() override;

    /// Drops queued frames (editor open) so no stale spectrum is shown.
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

    std::unique_ptr<sousa::triadic::TriadicTelemetryConsumer> consumer;
    std::unique_ptr<sousa::triadic::TriadicTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TriadicTelemetryModel)
};

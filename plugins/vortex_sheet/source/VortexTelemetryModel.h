// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for VORTEX SHEET (message thread only).
//
// Names match plugins/vortex_sheet/ui/vortex.models.json 1:1 (and vortex_cold.models.json). All values are numbers
// except `live` (boolean) and the fixed-length flat arrays (numbers):
//
//   Frame (newest; peaks / ripsNow / tapSpeed / wetGainMax max-accumulated per tick)   sequence, sampleRate,
//       latencySamples, heat, temperature, tOverTc, flowHz, latticeRate, spin, horizonMax, lipschitz, sizeMs, toneHz,
//       resonance, width, mix, vortices, antivortices, freeVortices, vortexDensity, bondOrder, magnetisation, slipTurns,
//       ripRate, ripsNow, clampActive, tapSpeed, wetGainMax, wetCorrelation, inputPeak, outputPeak, inputRms,
//       outputRms, wetRms, wetDb, bypassed (0/1),
//       theta [100], field [100], coherence [100]      (site i = y * 10 + x; angles / 2 pi in [0, 1))
//       vortex [81] (+1 / -1 / 0), vortexFree [81] (0/1)   (plaquette p = py * 9 + px)
//       pickupAngle [6], pickupHorizon [6], pickupGradient [6], pickupClamp [6], pickupSpin [6]
//       spectrum [48]     (wet, 30 Hz..16 kHz log bands, 0..1 over -96..0 dB)
//   Consumer                                     densityHistory [64] (0..1, newest last), wetHistory [64]
//   Metering                                     inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount (live vortices)
//   Derived                                      live
//   Static (constant arrays)                     pickupX [6], pickupY [6] (lattice sites; 0-2 left, 3-5 right),
//                                                spectrumHz [48]
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "vortex_telemetry_consumer.h"

#include <memory>
#include <vector>

class VortexTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::vortex::VortexTelemetryConsumer::Ring;

    VortexTelemetryModel();
    ~VortexTelemetryModel() override;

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
        yup::ComponentProperty::Type elementType;
        yup::var value;
    };

    void add (const char* name, yup::ComponentProperty::Type type, yup::var initial,
              yup::ComponentProperty::Type elementType = yup::ComponentProperty::Type::number);
    void publish (bool force);
    void update (int field, yup::var newValue);

    template <typename Array>
    static yup::var toVar (const Array& values);

    std::unique_ptr<sousa::vortex::VortexTelemetryConsumer> consumer;
    std::unique_ptr<sousa::vortex::VortexTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VortexTelemetryModel)
};

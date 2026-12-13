// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for ECOSYSTEM GLASS (message thread only).
//
// Names match plugins/ecosystem_glass/ui/ecosystem.models.json 1:1 (and ecosystem_pluck.models.json). All values are
// numbers except `live` (boolean) and the fixed-length flat arrays (numbers):
//
//   Frame (newest; inputPeak / outputPeak max-accumulated per tick)      sequence, sampleRate, latencySamples,
//       metabolismHz, kappa, kappaEff, hibernation, hunger, depthDb, drive, xoverLowHz, xoverMidHz, xoverHighHz,
//       glass, ageTime, freeze, fossilT60, youngT60, tuneCents, mix, totalMass, minPopulation, permanenceFloor,
//       orbitX, orbitY, breathRate, fossilFraction, glassAge, holdSeconds, presence, glassClock, psi, overlapQ,
//       voiceT60, activeVoices, inputPeak, outputPeak, inputRms, outputRms, glassRms, glassDb, bypassed (0/1),
//       population [4], gainDb [4], bandLevel [4], contrast [4]   (0 Sub, 1 Low-Mid, 2 Presence, 3 Air)
//       rate [4], flux [4]                                         (reaction r: complex r -> complex r + 1)
//       spin [64], fossil [64], voice [64]                         (site i = row * 8 + col = voice A1 + i semitones)
//       edgeX [8]                                                  (critical coordinates, slowest first)
//       spectrum [48]                                              (output, 30 Hz..16 kHz log bands, 0..1)
//   Consumer          populationHistory [256] (band-major 4 x 64, x / 4, newest last), fossilHistory [64],
//                     orbitHistoryX [64], orbitHistoryY [64]
//   Metering          inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount (sounding glass voices)
//   Derived           live
//   Static            voiceHz [64] (at Tune 0), edgeG [8] (critical gaps g_a of the glass sample; 0 beyond the
//                     edge window), edgeModes, spectrumHz [48], complexes [16] (stoichiometry, complex-major:
//                     complexes[c * 4 + species])
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "ecosystem_telemetry_consumer.h"

#include <memory>
#include <vector>

class EcosystemTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::ecosystem::EcosystemTelemetryConsumer::Ring;

    EcosystemTelemetryModel();
    ~EcosystemTelemetryModel() override;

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

    std::unique_ptr<sousa::ecosystem::EcosystemTelemetryConsumer> consumer;
    std::unique_ptr<sousa::ecosystem::EcosystemTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EcosystemTelemetryModel)
};

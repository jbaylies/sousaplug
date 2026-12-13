// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for SALEM FRACTALIZER (message thread only).
//
// Names match plugins/salem_fractalizer/ui/salem.models.json 1:1 (and salem_dust.models.json). All values are numbers
// except `live` (boolean) and the fixed-length flat arrays (numbers; landmarkNames: strings):
//
//   Frame (newest; peaks max-accumulated per tick)   sequence, sampleRate, latencySamples, oversampling, betaKnob, beta,
//       lambda, detent, crush, fold, foldDepth, crystal, rootHz, ringMs, spread, mix, landmarkIndex, landmarkBeta,
//       landmarkClass, landmarkOffset, lock, captured, quarticA, quarticB, salemResidual, cosTheta, theta, bitDensity,
//       dustRms, dustDb, inputPeak, outputPeak, inputRms, outputRms, wetRms, wetDb, bypassed (0/1),
//       rootRe [4], rootIm [4]       (constellation: beta, 1/beta, e^{+i theta}, e^{-i theta})
//       voiceHz [5], voiceLevel [5]  (Galois choir, Root x beta^k for k = -2..2; level 0..1 over -72..0 dBFS)
//       spectrum [48]                (wet, 30 Hz..16 kHz log bands, 0..1 over -96..0 dB)
//       histogram [32]               (encoder state y / (c env) over [-1, 1], peak-normalised)
//       foldCurve [33]               (fold transfer at u = -1.5..1.5, / 1.5)
//   Consumer                                     bits [64] (0/1, oldest first), wetHistory [64] (0..1, newest last),
//                                                betaHistory [64] (effective beta, newest last)
//   Metering                                     inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount (sounding voices 0..5)
//   Derived                                      live
//   Static (constant arrays)                     landmarkBetas [15], landmarkClasses [15], landmarkNames [15],
//                                                captureRadii [15], spectrumHz [48] (band centres)
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "salem_telemetry_consumer.h"

#include <memory>
#include <vector>

class SalemTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::salem::SalemTelemetryConsumer::Ring;

    SalemTelemetryModel();
    ~SalemTelemetryModel() override;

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

    std::unique_ptr<sousa::salem::SalemTelemetryConsumer> consumer;
    std::unique_ptr<sousa::salem::SalemTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SalemTelemetryModel)
};

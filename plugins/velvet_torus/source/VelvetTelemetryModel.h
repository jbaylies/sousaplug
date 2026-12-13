// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Read-only `telemetry` YUI model for VELVET TORUS (message thread only).
//
// Names match plugins/velvet_torus/ui/velvet.models.json 1:1 (and velvet_cloud.models.json). All values are numbers
// except `live` (boolean) and the fixed-length flat arrays (numbers):
//
//   Frame (newest; peaks max-accumulated per tick)   sequence, sampleRate, latencySamples, rate, tickHz, depth,
//       diffusion, size, cloud, toneHz, width, bassLockHz, mix, mapSteps, loopGain, rt60, butterflyGain, spreadLines,
//       centreMs, spanLoMs, spanHiMs, fading, phaseError, pitchLock, wetCorrelation, inputPeak, outputPeak, inputRms,
//       outputRms, wetRms, wetDb, bypassed (0/1),
//       torusTheta [16], torusU [16], torusA [16]   (the 16 T^3 trajectories now, each coordinate in [0, 1))
//       trailTheta [32], trailU [32], trailA [32]   (last 32 map iterates of trajectory 0, oldest first)
//       angles [80]       (psi / (pi / 2) per rotation, index stage * 16 + pair; 1 = full Thorp swap)
//       stageSwap [5]     (mean sin^2 psi per stage)
//       tapL [32], tapR [32] (signed tap weights w = B^T c, unit norm), offsetMs [32] (tap pair half-spread)
//       probeAmp [8]      (real AM gain A at probeHz)
//       spectrum [48]     (wet, 30 Hz..16 kHz log bands, 0..1 over -96..0 dB)
//   Consumer                                     wetHistory [64] (0..1, newest last), ampHistory [64] (A at 440 Hz)
//   Metering                                     inputPeakL/R, outputPeakL/R, activeVoiceOrModeCount (32 lines)
//   Derived                                      live
//   Static (constant arrays)                     probeHz [8], spectrumHz [48], pairLo [80], pairHi [80]
//                                                (the two lines each rotation couples: pairHi = pairLo | 2^stage)
//
// Each tick notifies only the values that changed.

#pragma once

#include <yup_gui/yup_gui.h>

#include "velvet_telemetry_consumer.h"

#include <memory>
#include <vector>

class VelvetTelemetryModel final : public yup::BindingProvider
{
public:
    using Ring = sousa::velvet::VelvetTelemetryConsumer::Ring;

    VelvetTelemetryModel();
    ~VelvetTelemetryModel() override;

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

    std::unique_ptr<sousa::velvet::VelvetTelemetryConsumer> consumer;
    std::unique_ptr<sousa::velvet::VelvetTelemetryConsumer::View> previous;
    std::vector<Entry> entries;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VelvetTelemetryModel)
};

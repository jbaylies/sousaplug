// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "VortexTelemetryModel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using Type = yup::ComponentProperty::Type;
using Frame = sousa::vortex::VortexTelemetryFrame;
using View = sousa::vortex::VortexTelemetryConsumer::View;
namespace V = sousa::vortex;

/// Plain float fields of the frame, published under the same name, in entry order (fields 1 .. kNumFloat).
struct FloatField
{
    const char* name;
    float Frame::* member;
};

constexpr FloatField kFloatFields[] = {
    { "sampleRate", &Frame::sampleRate },
    { "latencySamples", &Frame::latencySamples },
    { "heat", &Frame::heat },
    { "temperature", &Frame::temperature },
    { "tOverTc", &Frame::tOverTc },
    { "flowHz", &Frame::flowHz },
    { "latticeRate", &Frame::latticeRate },
    { "spin", &Frame::spin },
    { "horizonMax", &Frame::horizonMax },
    { "lipschitz", &Frame::lipschitz },
    { "sizeMs", &Frame::sizeMs },
    { "toneHz", &Frame::toneHz },
    { "resonance", &Frame::resonance },
    { "width", &Frame::width },
    { "mix", &Frame::mix },
    { "vortices", &Frame::vortices },
    { "antivortices", &Frame::antivortices },
    { "freeVortices", &Frame::freeVortices },
    { "vortexDensity", &Frame::vortexDensity },
    { "bondOrder", &Frame::bondOrder },
    { "magnetisation", &Frame::magnetisation },
    { "slipTurns", &Frame::slipTurns },
    { "ripRate", &Frame::ripRate },
    { "ripsNow", &Frame::ripsNow },
    { "clampActive", &Frame::clampActive },
    { "tapSpeed", &Frame::tapSpeed },
    { "wetGainMax", &Frame::wetGainMax },
    { "wetCorrelation", &Frame::wetCorrelation },
    { "inputPeak", &Frame::inputPeak },
    { "outputPeak", &Frame::outputPeak },
    { "inputRms", &Frame::inputRms },
    { "outputRms", &Frame::outputRms },
    { "wetRms", &Frame::wetRms },
    { "wetDb", &Frame::wetDb },
};
constexpr int kNumFloat = int (std::size (kFloatFields));

// Field order == entry order (see constructor).
constexpr int fSequence = 0;
constexpr int fFloat0 = 1;
constexpr int fBypassed = fFloat0 + kNumFloat;
constexpr int fTheta = fBypassed + 1;
constexpr int fField = fTheta + 1;
constexpr int fCoherence = fField + 1;
constexpr int fVortex = fCoherence + 1;
constexpr int fVortexFree = fVortex + 1;
constexpr int fPickupAngle = fVortexFree + 1;
constexpr int fPickupHorizon = fPickupAngle + 1;
constexpr int fPickupGradient = fPickupHorizon + 1;
constexpr int fPickupClamp = fPickupGradient + 1;
constexpr int fPickupSpin = fPickupClamp + 1;
constexpr int fSpectrum = fPickupSpin + 1;
constexpr int fDensityHistory = fSpectrum + 1;
constexpr int fWetHistory = fDensityHistory + 1;
constexpr int fInputPeakL = fWetHistory + 1;
constexpr int fInputPeakR = fInputPeakL + 1;
constexpr int fOutputPeakL = fInputPeakR + 1;
constexpr int fOutputPeakR = fOutputPeakL + 1;
constexpr int fActiveVoiceOrModeCount = fOutputPeakR + 1;
constexpr int fLive = fActiveVoiceOrModeCount + 1;
constexpr int fPickupX = fLive + 1;
constexpr int fPickupY = fPickupX + 1;
constexpr int fSpectrumHz = fPickupY + 1;
constexpr int fCount = fSpectrumHz + 1;

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (std::begin (a), std::end (a), std::begin (b));
}

std::array<float, V::kSpectrumBands> spectrumCentres()
{
    std::array<float, V::kSpectrumBands> out {};
    for (std::size_t b = 0; b < out.size(); ++b)
        out[b] = float (V::kSpectrumLoHz * std::pow (double (V::kSpectrumHiHz) / V::kSpectrumLoHz, (double (b) + 0.5) / double (V::kSpectrumBands)));
    return out;
}
} // namespace

template <typename Array>
yup::var VortexTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

VortexTelemetryModel::VortexTelemetryModel()
    : consumer (std::make_unique<sousa::vortex::VortexTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& v = consumer->getView();
    const auto& f = v.frame;
    entries.reserve (std::size_t (fCount));

    add ("sequence", Type::number, 0.0);
    for (const auto& field : kFloatFields)
        add (field.name, Type::number, static_cast<double> (f.*field.member));
    add ("bypassed", Type::number, static_cast<double> (f.bypassed));
    add ("theta", Type::array, toVar (f.theta));
    add ("field", Type::array, toVar (f.field));
    add ("coherence", Type::array, toVar (f.coherence));
    add ("vortex", Type::array, toVar (f.vortex));
    add ("vortexFree", Type::array, toVar (f.vortexFree));
    add ("pickupAngle", Type::array, toVar (f.pickupAngle));
    add ("pickupHorizon", Type::array, toVar (f.pickupHorizon));
    add ("pickupGradient", Type::array, toVar (f.pickupGradient));
    add ("pickupClamp", Type::array, toVar (f.pickupClamp));
    add ("pickupSpin", Type::array, toVar (f.pickupSpin));
    add ("spectrum", Type::array, toVar (f.spectrum));
    add ("densityHistory", Type::array, toVar (v.densityHistory));
    add ("wetHistory", Type::array, toVar (v.wetHistory));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("pickupX", Type::array, toVar (V::kPickupX));
    add ("pickupY", Type::array, toVar (V::kPickupY));
    add ("spectrumHz", Type::array, toVar (spectrumCentres()));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = v;
}

VortexTelemetryModel::~VortexTelemetryModel() = default;

void VortexTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial, yup::ComponentProperty::Type elementType)
{
    entries.push_back ({ yup::Identifier (name), type, elementType, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> VortexTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? e.elementType : Type::any });
    return properties;
}

yup::var VortexTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void VortexTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void VortexTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void VortexTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void VortexTelemetryModel::publish (bool force)
{
    const auto& v = consumer->getView();
    const auto& p = *previous;
    const auto& f = v.frame;
    const auto& pf = p.frame;

    auto num = [&] (int field, double now, double before) {
        if (force || now != before)
            update (field, now);
    };
    auto arr = [&] (int field, const auto& now, const auto& before) {
        if (force || ! sameArray (now, before))
            update (field, toVar (now));
    };

    num (fSequence, static_cast<double> (f.sequence), static_cast<double> (pf.sequence)); // uint32: exact in a double
    for (int i = 0; i < kNumFloat; ++i)
    {
        const auto member = kFloatFields[i].member;
        num (fFloat0 + i, f.*member, pf.*member);
    }
    num (fBypassed, f.bypassed, pf.bypassed);

    arr (fTheta, f.theta, pf.theta);
    arr (fField, f.field, pf.field);
    arr (fCoherence, f.coherence, pf.coherence);
    arr (fVortex, f.vortex, pf.vortex);
    arr (fVortexFree, f.vortexFree, pf.vortexFree);
    arr (fPickupAngle, f.pickupAngle, pf.pickupAngle);
    arr (fPickupHorizon, f.pickupHorizon, pf.pickupHorizon);
    arr (fPickupGradient, f.pickupGradient, pf.pickupGradient);
    arr (fPickupClamp, f.pickupClamp, pf.pickupClamp);
    arr (fPickupSpin, f.pickupSpin, pf.pickupSpin);
    arr (fSpectrum, f.spectrum, pf.spectrum);
    arr (fDensityHistory, v.densityHistory, p.densityHistory);
    arr (fWetHistory, v.wetHistory, p.wetHistory);

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);

    // pickupX / pickupY / spectrumHz are constant: published once by the constructor.

    *previous = v;
}

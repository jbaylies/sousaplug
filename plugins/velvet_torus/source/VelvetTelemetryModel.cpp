// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "VelvetTelemetryModel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using Type = yup::ComponentProperty::Type;
using Frame = sousa::velvet::VelvetTelemetryFrame;
using View = sousa::velvet::VelvetTelemetryConsumer::View;
namespace V = sousa::velvet;

/// Plain float fields of the frame, published under the same name, in entry order (fields 1 .. kNumFloat).
struct FloatField
{
    const char* name;
    float Frame::* member;
};

constexpr FloatField kFloatFields[] = {
    { "sampleRate", &Frame::sampleRate },
    { "latencySamples", &Frame::latencySamples },
    { "rate", &Frame::rate },
    { "tickHz", &Frame::tickHz },
    { "depth", &Frame::depth },
    { "diffusion", &Frame::diffusion },
    { "size", &Frame::size },
    { "cloud", &Frame::cloud },
    { "toneHz", &Frame::toneHz },
    { "width", &Frame::width },
    { "bassLockHz", &Frame::bassLockHz },
    { "mix", &Frame::mix },
    { "mapSteps", &Frame::mapSteps },
    { "loopGain", &Frame::loopGain },
    { "rt60", &Frame::rt60 },
    { "butterflyGain", &Frame::butterflyGain },
    { "spreadLines", &Frame::spreadLines },
    { "centreMs", &Frame::centreMs },
    { "spanLoMs", &Frame::spanLoMs },
    { "spanHiMs", &Frame::spanHiMs },
    { "fading", &Frame::fading },
    { "phaseError", &Frame::phaseError },
    { "pitchLock", &Frame::pitchLock },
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
constexpr int fTorusTheta = fBypassed + 1;
constexpr int fTorusU = fTorusTheta + 1;
constexpr int fTorusA = fTorusU + 1;
constexpr int fTrailTheta = fTorusA + 1;
constexpr int fTrailU = fTrailTheta + 1;
constexpr int fTrailA = fTrailU + 1;
constexpr int fAngles = fTrailA + 1;
constexpr int fStageSwap = fAngles + 1;
constexpr int fTapL = fStageSwap + 1;
constexpr int fTapR = fTapL + 1;
constexpr int fOffsetMs = fTapR + 1;
constexpr int fProbeAmp = fOffsetMs + 1;
constexpr int fSpectrum = fProbeAmp + 1;
constexpr int fWetHistory = fSpectrum + 1;
constexpr int fAmpHistory = fWetHistory + 1;
constexpr int fInputPeakL = fAmpHistory + 1;
constexpr int fInputPeakR = fInputPeakL + 1;
constexpr int fOutputPeakL = fInputPeakR + 1;
constexpr int fOutputPeakR = fOutputPeakL + 1;
constexpr int fActiveVoiceOrModeCount = fOutputPeakR + 1;
constexpr int fLive = fActiveVoiceOrModeCount + 1;
constexpr int fProbeHz = fLive + 1;
constexpr int fSpectrumHz = fProbeHz + 1;
constexpr int fPairLo = fSpectrumHz + 1;
constexpr int fPairHi = fPairLo + 1;
constexpr int fCount = fPairHi + 1;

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

std::array<float, V::kRotations> pairLines (bool high)
{
    std::array<float, V::kRotations> out {};
    for (int s = 0; s < V::kStages; ++s)
        for (int p = 0; p < V::kPairsPerStage; ++p)
        {
            const int lo = V::pairLow (s, p);
            out[std::size_t (s * V::kPairsPerStage + p)] = float (high ? (lo | (1 << s)) : lo);
        }
    return out;
}
} // namespace

template <typename Array>
yup::var VelvetTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

VelvetTelemetryModel::VelvetTelemetryModel()
    : consumer (std::make_unique<sousa::velvet::VelvetTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& v = consumer->getView();
    const auto& f = v.frame;
    entries.reserve (std::size_t (fCount));

    add ("sequence", Type::number, 0.0);
    for (const auto& field : kFloatFields)
        add (field.name, Type::number, static_cast<double> (f.*field.member));
    add ("bypassed", Type::number, static_cast<double> (f.bypassed));
    add ("torusTheta", Type::array, toVar (f.torusTheta));
    add ("torusU", Type::array, toVar (f.torusU));
    add ("torusA", Type::array, toVar (f.torusA));
    add ("trailTheta", Type::array, toVar (f.trailTheta));
    add ("trailU", Type::array, toVar (f.trailU));
    add ("trailA", Type::array, toVar (f.trailA));
    add ("angles", Type::array, toVar (f.angles));
    add ("stageSwap", Type::array, toVar (f.stageSwap));
    add ("tapL", Type::array, toVar (f.tapL));
    add ("tapR", Type::array, toVar (f.tapR));
    add ("offsetMs", Type::array, toVar (f.offsetMs));
    add ("probeAmp", Type::array, toVar (f.probeAmp));
    add ("spectrum", Type::array, toVar (f.spectrum));
    add ("wetHistory", Type::array, toVar (v.wetHistory));
    add ("ampHistory", Type::array, toVar (v.ampHistory));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("probeHz", Type::array, toVar (V::kProbeHz));
    add ("spectrumHz", Type::array, toVar (spectrumCentres()));
    add ("pairLo", Type::array, toVar (pairLines (false)));
    add ("pairHi", Type::array, toVar (pairLines (true)));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = v;
}

VelvetTelemetryModel::~VelvetTelemetryModel() = default;

void VelvetTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial, yup::ComponentProperty::Type elementType)
{
    entries.push_back ({ yup::Identifier (name), type, elementType, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> VelvetTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? e.elementType : Type::any });
    return properties;
}

yup::var VelvetTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void VelvetTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void VelvetTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void VelvetTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void VelvetTelemetryModel::publish (bool force)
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

    arr (fTorusTheta, f.torusTheta, pf.torusTheta);
    arr (fTorusU, f.torusU, pf.torusU);
    arr (fTorusA, f.torusA, pf.torusA);
    arr (fTrailTheta, f.trailTheta, pf.trailTheta);
    arr (fTrailU, f.trailU, pf.trailU);
    arr (fTrailA, f.trailA, pf.trailA);
    arr (fAngles, f.angles, pf.angles);
    arr (fStageSwap, f.stageSwap, pf.stageSwap);
    arr (fTapL, f.tapL, pf.tapL);
    arr (fTapR, f.tapR, pf.tapR);
    arr (fOffsetMs, f.offsetMs, pf.offsetMs);
    arr (fProbeAmp, f.probeAmp, pf.probeAmp);
    arr (fSpectrum, f.spectrum, pf.spectrum);
    arr (fWetHistory, v.wetHistory, p.wetHistory);
    arr (fAmpHistory, v.ampHistory, p.ampHistory);

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);

    // probeHz / spectrumHz / pairLo / pairHi are constant: published once by the constructor.

    *previous = v;
}

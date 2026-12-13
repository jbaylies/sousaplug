// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SalemTelemetryModel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using Type = yup::ComponentProperty::Type;
using Frame = sousa::salem::SalemTelemetryFrame;
using View = sousa::salem::SalemTelemetryConsumer::View;
namespace S = sousa::salem;

/// Plain float fields of the frame, published under the same name, in entry order (fields 1 .. kNumFloat).
struct FloatField
{
    const char* name;
    float Frame::* member;
};

constexpr FloatField kFloatFields[] = {
    { "sampleRate", &Frame::sampleRate },
    { "latencySamples", &Frame::latencySamples },
    { "oversampling", &Frame::oversampling },
    { "betaKnob", &Frame::betaKnob },
    { "beta", &Frame::beta },
    { "lambda", &Frame::lambda },
    { "detent", &Frame::detent },
    { "crush", &Frame::crush },
    { "fold", &Frame::fold },
    { "foldDepth", &Frame::foldDepth },
    { "crystal", &Frame::crystal },
    { "rootHz", &Frame::rootHz },
    { "ringMs", &Frame::ringMs },
    { "spread", &Frame::spread },
    { "mix", &Frame::mix },
    { "landmarkIndex", &Frame::landmarkIndex },
    { "landmarkBeta", &Frame::landmarkBeta },
    { "landmarkClass", &Frame::landmarkClass },
    { "landmarkOffset", &Frame::landmarkOffset },
    { "lock", &Frame::lock },
    { "captured", &Frame::captured },
    { "quarticA", &Frame::quarticA },
    { "quarticB", &Frame::quarticB },
    { "salemResidual", &Frame::salemResidual },
    { "cosTheta", &Frame::cosTheta },
    { "theta", &Frame::theta },
    { "bitDensity", &Frame::bitDensity },
    { "dustRms", &Frame::dustRms },
    { "dustDb", &Frame::dustDb },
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
constexpr int fRootRe = fBypassed + 1;
constexpr int fRootIm = fRootRe + 1;
constexpr int fVoiceHz = fRootIm + 1;
constexpr int fVoiceLevel = fVoiceHz + 1;
constexpr int fSpectrum = fVoiceLevel + 1;
constexpr int fHistogram = fSpectrum + 1;
constexpr int fFoldCurve = fHistogram + 1;
constexpr int fBits = fFoldCurve + 1;
constexpr int fWetHistory = fBits + 1;
constexpr int fBetaHistory = fWetHistory + 1;
constexpr int fInputPeakL = fBetaHistory + 1;
constexpr int fInputPeakR = fInputPeakL + 1;
constexpr int fOutputPeakL = fInputPeakR + 1;
constexpr int fOutputPeakR = fOutputPeakL + 1;
constexpr int fActiveVoiceOrModeCount = fOutputPeakR + 1;
constexpr int fLive = fActiveVoiceOrModeCount + 1;
constexpr int fLandmarkBetas = fLive + 1;
constexpr int fLandmarkClasses = fLandmarkBetas + 1;
constexpr int fLandmarkNames = fLandmarkClasses + 1;
constexpr int fCaptureRadii = fLandmarkNames + 1;
constexpr int fSpectrumHz = fCaptureRadii + 1;
constexpr int fCount = fSpectrumHz + 1;

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (std::begin (a), std::end (a), std::begin (b));
}

yup::var landmarkNames()
{
    yup::Array<yup::var> out;
    for (const auto& l : S::kLandmarks)
        out.add (yup::String (l.name));
    return yup::var (std::move (out));
}

template <typename Fn>
std::array<float, S::kLandmarks.size()> perLandmark (Fn fn)
{
    std::array<float, S::kLandmarks.size()> out {};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = fn (int (i));
    return out;
}

std::array<float, S::kSpectrumBands> spectrumCentres()
{
    std::array<float, S::kSpectrumBands> out {};
    for (std::size_t b = 0; b < out.size(); ++b)
        out[b] = float (S::kSpectrumLoHz * std::pow (double (S::kSpectrumHiHz) / S::kSpectrumLoHz, (double (b) + 0.5) / double (S::kSpectrumBands)));
    return out;
}
} // namespace

template <typename Array>
yup::var SalemTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

SalemTelemetryModel::SalemTelemetryModel()
    : consumer (std::make_unique<sousa::salem::SalemTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& v = consumer->getView();
    const auto& f = v.frame;
    entries.reserve (std::size_t (fCount));

    add ("sequence", Type::number, 0.0);
    for (const auto& field : kFloatFields)
        add (field.name, Type::number, static_cast<double> (f.*field.member));
    add ("bypassed", Type::number, static_cast<double> (f.bypassed));
    add ("rootRe", Type::array, toVar (f.rootRe));
    add ("rootIm", Type::array, toVar (f.rootIm));
    add ("voiceHz", Type::array, toVar (f.voiceHz));
    add ("voiceLevel", Type::array, toVar (f.voiceLevel));
    add ("spectrum", Type::array, toVar (f.spectrum));
    add ("histogram", Type::array, toVar (f.histogram));
    add ("foldCurve", Type::array, toVar (f.foldCurve));
    add ("bits", Type::array, toVar (v.bits));
    add ("wetHistory", Type::array, toVar (v.wetHistory));
    add ("betaHistory", Type::array, toVar (v.betaHistory));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("landmarkBetas", Type::array, toVar (perLandmark ([] (int i) { return float (S::kLandmarks[std::size_t (i)].beta); })));
    add ("landmarkClasses", Type::array, toVar (perLandmark ([] (int i) { return float (int (S::kLandmarks[std::size_t (i)].kind)); })));
    add ("landmarkNames", Type::array, landmarkNames(), Type::string);
    add ("captureRadii", Type::array, toVar (perLandmark ([] (int i) { return float (S::captureRadius (i)); })));
    add ("spectrumHz", Type::array, toVar (spectrumCentres()));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = v;
}

SalemTelemetryModel::~SalemTelemetryModel() = default;

void SalemTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial, yup::ComponentProperty::Type elementType)
{
    entries.push_back ({ yup::Identifier (name), type, elementType, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> SalemTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? e.elementType : Type::any });
    return properties;
}

yup::var SalemTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void SalemTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void SalemTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void SalemTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void SalemTelemetryModel::publish (bool force)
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

    arr (fRootRe, f.rootRe, pf.rootRe);
    arr (fRootIm, f.rootIm, pf.rootIm);
    arr (fVoiceHz, f.voiceHz, pf.voiceHz);
    arr (fVoiceLevel, f.voiceLevel, pf.voiceLevel);
    arr (fSpectrum, f.spectrum, pf.spectrum);
    arr (fHistogram, f.histogram, pf.histogram);
    arr (fFoldCurve, f.foldCurve, pf.foldCurve);
    arr (fBits, v.bits, p.bits);
    arr (fWetHistory, v.wetHistory, p.wetHistory);
    arr (fBetaHistory, v.betaHistory, p.betaHistory);

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);

    // landmarkBetas / landmarkClasses / landmarkNames / captureRadii / spectrumHz are constant: published once by the
    // constructor.

    *previous = v;
}

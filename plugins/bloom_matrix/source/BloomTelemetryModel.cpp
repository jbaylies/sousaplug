// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "BloomTelemetryModel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using Type = yup::ComponentProperty::Type;
using Frame = sousa::bloom::BloomTelemetryFrame;
using View = sousa::bloom::BloomTelemetryConsumer::View;
constexpr std::size_t kCurve = sousa::bloom::kCurvePoints;
constexpr int kCore = sousa::bloom::kCoreLines;

/// Plain float fields of the frame, published under the same name, in entry order (fields 1 .. kNumFloat).
struct FloatField
{
    const char* name;
    float Frame::* member;
};

constexpr FloatField kFloatFields[] = {
    { "sampleRate", &Frame::sampleRate },
    { "bloom", &Frame::bloom },
    { "swellMs", &Frame::swellMs },
    { "decayS", &Frame::decayS },
    { "damping", &Frame::damping },
    { "predelayMs", &Frame::predelayMs },
    { "lowCutHz", &Frame::lowCutHz },
    { "mix", &Frame::mix },
    { "width", &Frame::width },
    { "swellRtS", &Frame::swellRtS },
    { "crestMs", &Frame::crestMs },
    { "swellCrestMs", &Frame::swellCrestMs },
    { "swellDepthDb", &Frame::swellDepthDb },
    { "numericalRadius", &Frame::numericalRadius },
    { "matrixNorm", &Frame::matrixNorm },
    { "transientGainDb", &Frame::transientGainDb },
    { "loopGain", &Frame::loopGain },
    { "guaranteeDb", &Frame::guaranteeDb },
    { "swellShare", &Frame::swellShare },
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
constexpr int fCoreEnergy = fBypassed + 1;
constexpr int fSwellEnergy = fCoreEnergy + 1;
constexpr int fBloomCurve = fSwellEnergy + 1;
constexpr int fWetHistory = fBloomCurve + 1;
constexpr int fInputPeakL = fWetHistory + 1;
constexpr int fInputPeakR = fInputPeakL + 1;
constexpr int fOutputPeakL = fInputPeakR + 1;
constexpr int fOutputPeakR = fOutputPeakL + 1;
constexpr int fActiveVoiceOrModeCount = fOutputPeakR + 1;
constexpr int fLive = fActiveVoiceOrModeCount + 1;
constexpr int fCurveMs = fLive + 1;
constexpr int fCoreNeighbours = fCurveMs + 1;
constexpr int fCount = fCoreNeighbours + 1;

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (std::begin (a), std::end (a), std::begin (b));
}

std::array<float, kCurve> curveTimes()
{
    std::array<float, kCurve> out {};
    for (std::size_t k = 0; k < kCurve; ++k)
        out[k] = float (1000.0 * sousa::bloom::BloomModel::kCurveSeconds * double (k) / double (kCurve - 1));
    return out;
}

std::array<float, 4 * kCore> neighbours()
{
    std::array<float, 4 * kCore> out {};
    for (int i = 0; i < kCore; ++i)
    {
        out[std::size_t (4 * i + 0)] = float ((i + sousa::bloom::kGenA) % kCore);
        out[std::size_t (4 * i + 1)] = float ((i + kCore - sousa::bloom::kGenA) % kCore);
        out[std::size_t (4 * i + 2)] = float ((i + sousa::bloom::kGenB) % kCore);
        out[std::size_t (4 * i + 3)] = float ((i + kCore - sousa::bloom::kGenB) % kCore);
    }
    return out;
}
} // namespace

template <typename Array>
yup::var BloomTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

BloomTelemetryModel::BloomTelemetryModel()
    : consumer (std::make_unique<sousa::bloom::BloomTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& v = consumer->getView();
    const auto& f = v.frame;
    entries.reserve (std::size_t (fCount));

    add ("sequence", Type::number, 0.0);
    for (const auto& field : kFloatFields)
        add (field.name, Type::number, static_cast<double> (f.*field.member));
    add ("bypassed", Type::number, static_cast<double> (f.bypassed));
    add ("coreEnergy", Type::array, toVar (f.coreEnergy));
    add ("swellEnergy", Type::array, toVar (f.swellEnergy));
    add ("bloomCurve", Type::array, toVar (f.bloomCurve));
    add ("wetHistory", Type::array, toVar (v.wetHistory));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("curveMs", Type::array, toVar (curveTimes()));
    add ("coreNeighbours", Type::array, toVar (neighbours()));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = v;
}

BloomTelemetryModel::~BloomTelemetryModel() = default;

void BloomTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial)
{
    entries.push_back ({ yup::Identifier (name), type, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> BloomTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? Type::number : Type::any });
    return properties;
}

yup::var BloomTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void BloomTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void BloomTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void BloomTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void BloomTelemetryModel::publish (bool force)
{
    const auto& v = consumer->getView();
    const auto& p = *previous;
    const auto& f = v.frame;
    const auto& pf = p.frame;

    auto num = [&] (int field, double now, double before) {
        if (force || now != before)
            update (field, now);
    };

    num (fSequence, static_cast<double> (f.sequence), static_cast<double> (pf.sequence)); // uint32: exact in a double
    for (int i = 0; i < kNumFloat; ++i)
    {
        const auto member = kFloatFields[i].member;
        num (fFloat0 + i, f.*member, pf.*member);
    }
    num (fBypassed, f.bypassed, pf.bypassed);

    if (force || ! sameArray (f.coreEnergy, pf.coreEnergy))
        update (fCoreEnergy, toVar (f.coreEnergy));
    if (force || ! sameArray (f.swellEnergy, pf.swellEnergy))
        update (fSwellEnergy, toVar (f.swellEnergy));
    if (force || ! sameArray (f.bloomCurve, pf.bloomCurve))
        update (fBloomCurve, toVar (f.bloomCurve));
    if (force || ! sameArray (v.wetHistory, p.wetHistory))
        update (fWetHistory, toVar (v.wetHistory));

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);

    // curveMs and coreNeighbours are constant: published once by the constructor.

    *previous = v;
}

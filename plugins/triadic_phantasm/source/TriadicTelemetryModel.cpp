// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TriadicTelemetryModel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using Type = yup::ComponentProperty::Type;
using Frame = sousa::triadic::TriadicTelemetryFrame;
using View = sousa::triadic::TriadicTelemetryConsumer::View;
constexpr std::size_t kBands = sousa::triadic::kBands;

/// Plain float fields of the frame, published under the same name, in entry order (fields 1 .. kNumFloat).
struct FloatField
{
    const char* name;
    float Frame::* member;
};

constexpr FloatField kFloatFields[] = {
    { "sampleRate", &Frame::sampleRate },
    { "operatorRate", &Frame::operatorRate },
    { "latencySamples", &Frame::latencySamples },
    { "windowMs", &Frame::windowMs },
    { "oversampling", &Frame::oversampling },
    { "mode", &Frame::mode },
    { "effectiveMode", &Frame::effectiveMode },
    { "alpha1", &Frame::alpha1 },
    { "alpha2", &Frame::alpha2 },
    { "alpha3", &Frame::alpha3 },
    { "morph", &Frame::morph },
    { "resonance", &Frame::resonance },
    { "law", &Frame::law },
    { "lowCutHz", &Frame::lowCutHz },
    { "mix", &Frame::mix },
    { "width", &Frame::width },
    { "inputPeak", &Frame::inputPeak },
    { "outputPeak", &Frame::outputPeak },
    { "inputRms", &Frame::inputRms },
    { "outputRms", &Frame::outputRms },
    { "wetRms", &Frame::wetRms },
    { "sidechainRms", &Frame::sidechainRms },
    { "sidechainPeak", &Frame::sidechainPeak },
    { "envelopeDb", &Frame::envelopeDb },
    { "sidechainEnvDb", &Frame::sidechainEnvDb },
    { "normGainDb", &Frame::normGainDb },
    { "triadRatio", &Frame::triadRatio },
    { "triadResonance", &Frame::triadResonance },
    { "limiter", &Frame::limiter },
};
constexpr int kNumFloat = int (std::size (kFloatFields));

struct FlagField
{
    const char* name;
    std::uint8_t Frame::* member;
};

constexpr FlagField kFlagFields[] = {
    { "bypassed", &Frame::bypassed },
    { "sidechainConnected", &Frame::sidechainConnected },
    { "sidechainActive", &Frame::sidechainActive },
    { "sidechainFallback", &Frame::sidechainFallback },
};
constexpr int kNumFlag = int (std::size (kFlagFields));

// Field order == entry order (see constructor).
constexpr int fSequence = 0;
constexpr int fFloat0 = 1;
constexpr int fLatencyMs = fFloat0 + kNumFloat;
constexpr int fFlag0 = fLatencyMs + 1;
constexpr int fInputBands = fFlag0 + kNumFlag;
constexpr int fWetBands = fInputBands + 1;
constexpr int fPhantomBands = fWetBands + 1;
constexpr int fInputPeakL = fPhantomBands + 1;
constexpr int fInputPeakR = fInputPeakL + 1;
constexpr int fOutputPeakL = fInputPeakR + 1;
constexpr int fOutputPeakR = fOutputPeakL + 1;
constexpr int fActiveVoiceOrModeCount = fOutputPeakR + 1;
constexpr int fLive = fActiveVoiceOrModeCount + 1;
constexpr int fBandHz = fLive + 1;
constexpr int fCount = fBandHz + 1;

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (std::begin (a), std::end (a), std::begin (b));
}

std::array<float, kBands> bandCentres()
{
    std::array<float, kBands> out {};
    const double lo = sousa::triadic::kBandLowHz, hi = sousa::triadic::kBandHighHz;
    for (std::size_t b = 0; b < kBands; ++b)
        out[b] = float (lo * std::pow (hi / lo, (double (b) + 0.5) / double (kBands)));
    return out;
}

double latencyMs (const Frame& f)
{
    return f.sampleRate > 0.0f ? 1000.0 * double (f.latencySamples) / double (f.sampleRate) : 0.0;
}
} // namespace

template <typename Array>
yup::var TriadicTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

TriadicTelemetryModel::TriadicTelemetryModel()
    : consumer (std::make_unique<sousa::triadic::TriadicTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& f = consumer->getView().frame;
    entries.reserve (std::size_t (fCount));

    add ("sequence", Type::number, 0.0);
    for (const auto& field : kFloatFields)
        add (field.name, Type::number, static_cast<double> (f.*field.member));
    add ("latencyMs", Type::number, latencyMs (f));
    for (const auto& field : kFlagFields)
        add (field.name, Type::number, static_cast<double> (f.*field.member));
    add ("inputBands", Type::array, toVar (f.inputBands));
    add ("wetBands", Type::array, toVar (f.wetBands));
    add ("phantomBands", Type::array, toVar (f.phantomBands));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("bandHz", Type::array, toVar (bandCentres()));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = consumer->getView();
}

TriadicTelemetryModel::~TriadicTelemetryModel() = default;

void TriadicTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial)
{
    entries.push_back ({ yup::Identifier (name), type, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> TriadicTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? Type::number : Type::any });
    return properties;
}

yup::var TriadicTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void TriadicTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void TriadicTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void TriadicTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void TriadicTelemetryModel::publish (bool force)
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
    num (fLatencyMs, latencyMs (f), latencyMs (pf));
    for (int i = 0; i < kNumFlag; ++i)
    {
        const auto member = kFlagFields[i].member;
        num (fFlag0 + i, f.*member, pf.*member);
    }

    if (force || ! sameArray (f.inputBands, pf.inputBands))
        update (fInputBands, toVar (f.inputBands));
    if (force || ! sameArray (f.wetBands, pf.wetBands))
        update (fWetBands, toVar (f.wetBands));
    if (force || ! sameArray (f.phantomBands, pf.phantomBands))
        update (fPhantomBands, toVar (f.phantomBands));

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);

    // bandHz is constant: published once by the constructor.

    *previous = v;
}

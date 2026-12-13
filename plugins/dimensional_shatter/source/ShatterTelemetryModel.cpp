// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ShatterTelemetryModel.h"

#include "../dsp/shatter_mesh.h"

#include <algorithm>
#include <array>

namespace
{
using Type = yup::ComponentProperty::Type;
using View = sousa::shatter::ShatterTelemetryConsumer::View;
constexpr int kNodes = sousa::shatter::kNodes;

// Field order == entry order (see constructor).
enum Field : int
{
    fSequence,
    fSampleRate,
    fMeshRate,
    fDimension,
    fDisorder,
    fDecaySeconds,
    fSize,
    fDamp,
    fMix,
    fInputPeak,
    fOutputPeak,
    fInputRms,
    fOutputRms,
    fWetRms,
    fParticipation,
    fLocalization,
    fActiveNodes,
    fMeshEnergyDb,
    fCentroidI,
    fCentroidJ,
    fCentroidZ,
    fStereoBalance,
    fBypassed,
    fNodeLevel,
    fInputPeakL,
    fInputPeakR,
    fOutputPeakL,
    fOutputPeakR,
    fActiveVoiceOrModeCount,
    fLive,
    fNodeX,
    fNodeY,
    fNodeZ,
    fNodeI,
    fNodeJ,
    fCount
};

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (std::begin (a), std::end (a), std::begin (b));
}

std::array<float, kNodes> layout (int which)
{
    std::array<float, kNodes> out {};
    for (int n = 0; n < kNodes; ++n)
    {
        const auto c = sousa::shatter::nodeCoords (n);
        const int v[] = { c.x, c.y, c.z, c.i, c.j };
        out[std::size_t (n)] = float (v[which]);
    }
    return out;
}
} // namespace

template <typename Array>
yup::var ShatterTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

ShatterTelemetryModel::ShatterTelemetryModel()
    : consumer (std::make_unique<sousa::shatter::ShatterTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& f = consumer->getView().frame;
    entries.reserve (fCount);

    add ("sequence", Type::number, 0.0);
    add ("sampleRate", Type::number, 0.0);
    add ("meshRate", Type::number, 0.0);
    add ("dimension", Type::number, static_cast<double> (f.dimension));
    add ("disorder", Type::number, 0.0);
    add ("decaySeconds", Type::number, 0.0);
    add ("size", Type::number, 1.0);
    add ("damp", Type::number, 0.0);
    add ("mix", Type::number, 0.0);
    add ("inputPeak", Type::number, 0.0);
    add ("outputPeak", Type::number, 0.0);
    add ("inputRms", Type::number, 0.0);
    add ("outputRms", Type::number, 0.0);
    add ("wetRms", Type::number, 0.0);
    add ("participation", Type::number, 0.0);
    add ("localization", Type::number, 0.0);
    add ("activeNodes", Type::number, 0.0);
    add ("meshEnergyDb", Type::number, static_cast<double> (f.meshEnergyDb));
    add ("centroidI", Type::number, static_cast<double> (f.centroidI));
    add ("centroidJ", Type::number, static_cast<double> (f.centroidJ));
    add ("centroidZ", Type::number, static_cast<double> (f.centroidZ));
    add ("stereoBalance", Type::number, 0.0);
    add ("bypassed", Type::number, 0.0);
    add ("nodeLevel", Type::array, toVar (f.nodeLevel));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("nodeX", Type::array, toVar (layout (0)));
    add ("nodeY", Type::array, toVar (layout (1)));
    add ("nodeZ", Type::array, toVar (layout (2)));
    add ("nodeI", Type::array, toVar (layout (3)));
    add ("nodeJ", Type::array, toVar (layout (4)));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = consumer->getView();
}

ShatterTelemetryModel::~ShatterTelemetryModel() = default;

void ShatterTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial)
{
    entries.push_back ({ yup::Identifier (name), type, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> ShatterTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? Type::number : Type::any });
    return properties;
}

yup::var ShatterTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void ShatterTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void ShatterTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void ShatterTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void ShatterTelemetryModel::publish (bool force)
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
    num (fSampleRate, f.sampleRate, pf.sampleRate);
    num (fMeshRate, f.meshRate, pf.meshRate);
    num (fDimension, f.dimension, pf.dimension);
    num (fDisorder, f.disorder, pf.disorder);
    num (fDecaySeconds, f.decaySeconds, pf.decaySeconds);
    num (fSize, f.size, pf.size);
    num (fDamp, f.damp, pf.damp);
    num (fMix, f.mix, pf.mix);
    num (fInputPeak, f.inputPeak, pf.inputPeak);
    num (fOutputPeak, f.outputPeak, pf.outputPeak);
    num (fInputRms, f.inputRms, pf.inputRms);
    num (fOutputRms, f.outputRms, pf.outputRms);
    num (fWetRms, f.wetRms, pf.wetRms);
    num (fParticipation, f.participation, pf.participation);
    num (fLocalization, f.localization, pf.localization);
    num (fActiveNodes, f.activeNodes, pf.activeNodes);
    num (fMeshEnergyDb, f.meshEnergyDb, pf.meshEnergyDb);
    num (fCentroidI, f.centroidI, pf.centroidI);
    num (fCentroidJ, f.centroidJ, pf.centroidJ);
    num (fCentroidZ, f.centroidZ, pf.centroidZ);
    num (fStereoBalance, f.stereoBalance, pf.stereoBalance);
    num (fBypassed, f.bypassed, pf.bypassed);

    if (force || ! sameArray (f.nodeLevel, pf.nodeLevel))
        update (fNodeLevel, toVar (f.nodeLevel));

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);

    // nodeX/Y/Z/I/J are constant: published once by the constructor.

    *previous = v;
}

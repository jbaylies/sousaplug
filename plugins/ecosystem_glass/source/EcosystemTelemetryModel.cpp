// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "EcosystemTelemetryModel.h"

#include "../dsp/ecosystem_engine.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using Type = yup::ComponentProperty::Type;
using Frame = sousa::ecosystem::EcosystemTelemetryFrame;
using View = sousa::ecosystem::EcosystemTelemetryConsumer::View;
namespace E = sousa::ecosystem;

/// Plain float fields of the frame, published under the same name, in entry order (fields 1 .. kNumFloat).
struct FloatField
{
    const char* name;
    float Frame::* member;
};

constexpr FloatField kFloatFields[] = {
    { "sampleRate", &Frame::sampleRate },
    { "latencySamples", &Frame::latencySamples },
    { "metabolismHz", &Frame::metabolismHz },
    { "kappa", &Frame::kappa },
    { "kappaEff", &Frame::kappaEff },
    { "hibernation", &Frame::hibernation },
    { "hunger", &Frame::hunger },
    { "depthDb", &Frame::depthDb },
    { "drive", &Frame::drive },
    { "xoverLowHz", &Frame::xoverLowHz },
    { "xoverMidHz", &Frame::xoverMidHz },
    { "xoverHighHz", &Frame::xoverHighHz },
    { "glass", &Frame::glass },
    { "ageTime", &Frame::ageTime },
    { "freeze", &Frame::freeze },
    { "fossilT60", &Frame::fossilT60 },
    { "youngT60", &Frame::youngT60 },
    { "tuneCents", &Frame::tuneCents },
    { "mix", &Frame::mix },
    { "totalMass", &Frame::totalMass },
    { "minPopulation", &Frame::minPopulation },
    { "permanenceFloor", &Frame::permanenceFloor },
    { "orbitX", &Frame::orbitX },
    { "orbitY", &Frame::orbitY },
    { "breathRate", &Frame::breathRate },
    { "fossilFraction", &Frame::fossilFraction },
    { "glassAge", &Frame::glassAge },
    { "holdSeconds", &Frame::holdSeconds },
    { "presence", &Frame::presence },
    { "glassClock", &Frame::glassClock },
    { "psi", &Frame::psi },
    { "overlapQ", &Frame::overlapQ },
    { "voiceT60", &Frame::voiceT60 },
    { "activeVoices", &Frame::activeVoices },
    { "inputPeak", &Frame::inputPeak },
    { "outputPeak", &Frame::outputPeak },
    { "inputRms", &Frame::inputRms },
    { "outputRms", &Frame::outputRms },
    { "glassRms", &Frame::glassRms },
    { "glassDb", &Frame::glassDb },
};
constexpr int kNumFloat = int (std::size (kFloatFields));

// Field order == entry order (see constructor).
constexpr int fSequence = 0;
constexpr int fFloat0 = 1;
constexpr int fBypassed = fFloat0 + kNumFloat;
constexpr int fPopulation = fBypassed + 1;
constexpr int fGainDb = fPopulation + 1;
constexpr int fBandLevel = fGainDb + 1;
constexpr int fContrast = fBandLevel + 1;
constexpr int fRate = fContrast + 1;
constexpr int fFlux = fRate + 1;
constexpr int fSpin = fFlux + 1;
constexpr int fFossil = fSpin + 1;
constexpr int fVoice = fFossil + 1;
constexpr int fEdgeX = fVoice + 1;
constexpr int fSpectrum = fEdgeX + 1;
constexpr int fPopulationHistory = fSpectrum + 1;
constexpr int fFossilHistory = fPopulationHistory + 1;
constexpr int fOrbitHistoryX = fFossilHistory + 1;
constexpr int fOrbitHistoryY = fOrbitHistoryX + 1;
constexpr int fInputPeakL = fOrbitHistoryY + 1;
constexpr int fInputPeakR = fInputPeakL + 1;
constexpr int fOutputPeakL = fInputPeakR + 1;
constexpr int fOutputPeakR = fOutputPeakL + 1;
constexpr int fActiveVoiceOrModeCount = fOutputPeakR + 1;
constexpr int fLive = fActiveVoiceOrModeCount + 1;
constexpr int fVoiceHz = fLive + 1;
constexpr int fEdgeG = fVoiceHz + 1;
constexpr int fEdgeModes = fEdgeG + 1;
constexpr int fSpectrumHz = fEdgeModes + 1;
constexpr int fComplexes = fSpectrumHz + 1;
constexpr int fCount = fComplexes + 1;

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (std::begin (a), std::end (a), std::begin (b));
}

std::array<float, E::kSpectrumBands> spectrumCentres()
{
    std::array<float, E::kSpectrumBands> out {};
    for (std::size_t b = 0; b < out.size(); ++b)
        out[b] = float (E::kSpectrumLoHz * std::pow (double (E::kSpectrumHiHz) / E::kSpectrumLoHz, (double (b) + 0.5) / double (E::kSpectrumBands)));
    return out;
}

std::array<float, E::kSpins> voiceFrequencies()
{
    std::array<float, E::kSpins> out {};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = float (E::EcosystemEngine::kVoiceBaseHz * std::pow (2.0, double (i) / 12.0));
    return out;
}

std::array<float, E::kReactions * E::kSpecies> complexTable()
{
    std::array<float, E::kReactions * E::kSpecies> out {};
    for (int c = 0; c < E::kReactions; ++c)
        for (int s = 0; s < E::kSpecies; ++s)
            out[std::size_t (c * E::kSpecies + s)] = float (E::kComplex[c][s]);
    return out;
}
} // namespace

template <typename Array>
yup::var EcosystemTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

EcosystemTelemetryModel::EcosystemTelemetryModel()
    : consumer (std::make_unique<sousa::ecosystem::EcosystemTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& v = consumer->getView();
    const auto& f = v.frame;
    entries.reserve (std::size_t (fCount));

    // the fixed glass sample's edge gaps (a ~1 ms eigen-decomposition, once per editor)
    const auto sample = std::make_unique<E::GlassSample>();
    std::array<float, E::kEdgeTelemetry> edgeG {};
    for (int a = 0; a < E::kEdgeTelemetry; ++a)
        edgeG[std::size_t (a)] = a < sample->edgeModes ? float (sample->g[std::size_t (a)]) : 0.0f;

    add ("sequence", Type::number, 0.0);
    for (const auto& field : kFloatFields)
        add (field.name, Type::number, static_cast<double> (f.*field.member));
    add ("bypassed", Type::number, static_cast<double> (f.bypassed));
    add ("population", Type::array, toVar (f.population));
    add ("gainDb", Type::array, toVar (f.gainDb));
    add ("bandLevel", Type::array, toVar (f.bandLevel));
    add ("contrast", Type::array, toVar (f.contrast));
    add ("rate", Type::array, toVar (f.rate));
    add ("flux", Type::array, toVar (f.flux));
    add ("spin", Type::array, toVar (f.spin));
    add ("fossil", Type::array, toVar (f.fossil));
    add ("voice", Type::array, toVar (f.voice));
    add ("edgeX", Type::array, toVar (f.edgeX));
    add ("spectrum", Type::array, toVar (f.spectrum));
    add ("populationHistory", Type::array, toVar (v.populationHistory));
    add ("fossilHistory", Type::array, toVar (v.fossilHistory));
    add ("orbitHistoryX", Type::array, toVar (v.orbitHistoryX));
    add ("orbitHistoryY", Type::array, toVar (v.orbitHistoryY));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("voiceHz", Type::array, toVar (voiceFrequencies()));
    add ("edgeG", Type::array, toVar (edgeG));
    add ("edgeModes", Type::number, static_cast<double> (sample->edgeModes));
    add ("spectrumHz", Type::array, toVar (spectrumCentres()));
    add ("complexes", Type::array, toVar (complexTable()));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = v;
}

EcosystemTelemetryModel::~EcosystemTelemetryModel() = default;

void EcosystemTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial, yup::ComponentProperty::Type elementType)
{
    entries.push_back ({ yup::Identifier (name), type, elementType, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> EcosystemTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? e.elementType : Type::any });
    return properties;
}

yup::var EcosystemTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void EcosystemTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void EcosystemTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void EcosystemTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void EcosystemTelemetryModel::publish (bool force)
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

    arr (fPopulation, f.population, pf.population);
    arr (fGainDb, f.gainDb, pf.gainDb);
    arr (fBandLevel, f.bandLevel, pf.bandLevel);
    arr (fContrast, f.contrast, pf.contrast);
    arr (fRate, f.rate, pf.rate);
    arr (fFlux, f.flux, pf.flux);
    arr (fSpin, f.spin, pf.spin);
    arr (fFossil, f.fossil, pf.fossil);
    arr (fVoice, f.voice, pf.voice);
    arr (fEdgeX, f.edgeX, pf.edgeX);
    arr (fSpectrum, f.spectrum, pf.spectrum);
    arr (fPopulationHistory, v.populationHistory, p.populationHistory);
    arr (fFossilHistory, v.fossilHistory, p.fossilHistory);
    arr (fOrbitHistoryX, v.orbitHistoryX, p.orbitHistoryX);
    arr (fOrbitHistoryY, v.orbitHistoryY, p.orbitHistoryY);

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);

    // voiceHz / edgeG / edgeModes / spectrumHz / complexes are constant: published once by the constructor.

    *previous = v;
}

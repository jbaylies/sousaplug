// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "IgnitionTelemetryModel.h"

#include <algorithm>

namespace
{
using Type = yup::ComponentProperty::Type;
using View = sousa::ignition::IgnitionTelemetryConsumer::View;

// Field order == entry order (see constructor).
enum Field : int
{
    fSequence,
    fSampleRate,
    fRho,
    fQuench,
    fQuenchSaddleNode,
    fInputPeak,
    fOutputPeak,
    fMode,
    fNumVoices,
    fFocusVoice,
    fLatchedMask,
    fAboveThresholdMask,
    fIgnitionEventMask,
    fReleaseEventMask,
    fTraceX,
    fTraceY,
    fVoiceRadius,
    fVoiceFreqHz,
    fVoiceState,
    fInputPeakL,
    fInputPeakR,
    fOutputPeakL,
    fOutputPeakR,
    fActiveVoiceOrModeCount,
    fLive,
    fLatchCount,
    fHistoryCount,
    fHistoryX,
    fHistoryY,
    fHistoryAge,
    fHistoryBreak,
    fIgnitionAge,
    fReleaseAge,
    fCount
};

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (a.begin(), a.end(), b.begin());
}
} // namespace

template <typename Array>
yup::var IgnitionTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (values.size()));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

IgnitionTelemetryModel::IgnitionTelemetryModel()
    : consumer (std::make_unique<sousa::ignition::IgnitionTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& v = consumer->getView();
    entries.reserve (fCount);

    add ("sequence", Type::number, 0.0);
    add ("sampleRate", Type::number, 0.0);
    add ("rho", Type::number, static_cast<double> (v.frame.rho));
    add ("quench", Type::number, 0.0);
    add ("quenchSaddleNode", Type::number, static_cast<double> (v.frame.quenchSaddleNode));
    add ("inputPeak", Type::number, 0.0);
    add ("outputPeak", Type::number, 0.0);
    add ("mode", Type::number, 0.0);
    add ("numVoices", Type::number, 0.0);
    add ("focusVoice", Type::number, 0.0);
    add ("latchedMask", Type::number, 0.0);
    add ("aboveThresholdMask", Type::number, 0.0);
    add ("ignitionEventMask", Type::number, 0.0);
    add ("releaseEventMask", Type::number, 0.0);
    add ("traceX", Type::array, toVar (v.frame.traceX));
    add ("traceY", Type::array, toVar (v.frame.traceY));
    add ("voiceRadius", Type::array, toVar (v.frame.voiceRadius));
    add ("voiceFreqHz", Type::array, toVar (v.frame.voiceFreqHz));
    {
        std::array<int, sousa::ignition::kMaxVoices> states {};
        add ("voiceState", Type::array, toVar (states));
    }
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("latchCount", Type::number, 0.0);
    add ("historyCount", Type::number, 0.0);
    add ("historyX", Type::array, toVar (v.historyX));
    add ("historyY", Type::array, toVar (v.historyY));
    add ("historyAge", Type::array, toVar (v.historyAge));
    add ("historyBreak", Type::array, toVar (v.historyBreak));
    add ("ignitionAge", Type::array, toVar (v.ignitionAge));
    add ("releaseAge", Type::array, toVar (v.releaseAge));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = v;
}

IgnitionTelemetryModel::~IgnitionTelemetryModel() = default;

int IgnitionTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial)
{
    entries.push_back ({ yup::Identifier (name), type, std::move (initial) });
    return static_cast<int> (entries.size()) - 1;
}

//==============================================================================
std::vector<yup::BindingProvider::Property> IgnitionTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? Type::number : Type::any });
    return properties;
}

yup::var IgnitionTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void IgnitionTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void IgnitionTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void IgnitionTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds)
{
    consumer->tick (ring, &meters, nowSeconds);
    publish (false);
}

void IgnitionTelemetryModel::publish (bool force)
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
    num (fRho, f.rho, pf.rho);
    num (fQuench, f.quench, pf.quench);
    num (fQuenchSaddleNode, f.quenchSaddleNode, pf.quenchSaddleNode);
    num (fInputPeak, f.inputPeak, pf.inputPeak);
    num (fOutputPeak, f.outputPeak, pf.outputPeak);
    num (fMode, f.mode, pf.mode);
    num (fNumVoices, f.numVoices, pf.numVoices);
    num (fFocusVoice, f.focusVoice, pf.focusVoice);
    num (fLatchedMask, f.latchedMask, pf.latchedMask);
    num (fAboveThresholdMask, f.aboveThresholdMask, pf.aboveThresholdMask);
    num (fIgnitionEventMask, f.ignitionEventMask, pf.ignitionEventMask);
    num (fReleaseEventMask, f.releaseEventMask, pf.releaseEventMask);

    if (force || ! sameArray (f.traceX, pf.traceX))
        update (fTraceX, toVar (f.traceX));
    if (force || ! sameArray (f.traceY, pf.traceY))
        update (fTraceY, toVar (f.traceY));
    if (force || ! sameArray (f.voiceRadius, pf.voiceRadius))
        update (fVoiceRadius, toVar (f.voiceRadius));
    if (force || ! sameArray (f.voiceFreqHz, pf.voiceFreqHz))
        update (fVoiceFreqHz, toVar (f.voiceFreqHz));
    if (force || ! sameArray (f.voiceState, pf.voiceState))
    {
        std::array<int, sousa::ignition::kMaxVoices> states {};
        for (std::size_t i = 0; i < states.size(); ++i)
            states[i] = static_cast<int> (f.voiceState[i]);
        update (fVoiceState, toVar (states));
    }

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);
    num (fLatchCount, v.latchCount, p.latchCount);
    num (fHistoryCount, v.historyCount, p.historyCount);

    if (force || ! sameArray (v.historyX, p.historyX))
        update (fHistoryX, toVar (v.historyX));
    if (force || ! sameArray (v.historyY, p.historyY))
        update (fHistoryY, toVar (v.historyY));
    if (force || ! sameArray (v.historyAge, p.historyAge))
        update (fHistoryAge, toVar (v.historyAge));
    if (force || ! sameArray (v.historyBreak, p.historyBreak))
        update (fHistoryBreak, toVar (v.historyBreak));
    if (force || ! sameArray (v.ignitionAge, p.ignitionAge))
        update (fIgnitionAge, toVar (v.ignitionAge));
    if (force || ! sameArray (v.releaseAge, p.releaseAge))
        update (fReleaseAge, toVar (v.releaseAge));

    *previous = v;
}

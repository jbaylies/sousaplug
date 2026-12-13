// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PhantomTelemetryModel.h"

#include <algorithm>

namespace
{
using Type = yup::ComponentProperty::Type;
using View = sousa::phantom::PhantomTelemetryConsumer::View;
using sousa::phantom::KernelResponse;

// Field order == entry order (see constructor).
enum Field : int
{
    fSequence,
    fKernelGeneration,
    fSampleRate,
    fSmearMs,
    fFade,
    fInputPeak,
    fOutputPeak,
    fInputRms,
    fOutputRms,
    fPeakReductionDb,
    fShape,
    fStereo,
    fBypassed,
    fInMin,
    fInMax,
    fOutMin,
    fOutMax,
    fInputPeakL,
    fInputPeakR,
    fOutputPeakL,
    fOutputPeakR,
    fActiveVoiceOrModeCount,
    fLive,
    fScopeCount,
    fScopeInMin,
    fScopeInMax,
    fScopeOutMin,
    fScopeOutMax,
    fKernelShownGeneration,
    fKernelTaps,
    fKernelRippleMaxDb,
    fKernelRippleMinDb,
    fKernelDiracPeakDb,
    fKernelFreqHz,
    fKernelMagDb,
    fKernelGroupDelayMs,
    fCount
};

template <typename A>
bool sameArray (const A& a, const A& b)
{
    return std::equal (std::begin (a), std::end (a), std::begin (b));
}
} // namespace

template <typename Array>
yup::var PhantomTelemetryModel::toVar (const Array& values)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (static_cast<int> (std::size (values)));
    for (const auto v : values)
        out.add (static_cast<double> (v));
    return yup::var (std::move (out));
}

yup::var PhantomTelemetryModel::toVar (const float* values, int count)
{
    yup::Array<yup::var> out;
    out.ensureStorageAllocated (count);
    for (int i = 0; i < count; ++i)
        out.add (static_cast<double> (values[i]));
    return yup::var (std::move (out));
}

PhantomTelemetryModel::PhantomTelemetryModel()
    : consumer (std::make_unique<sousa::phantom::PhantomTelemetryConsumer>())
    , previous (std::make_unique<View>())
{
    const auto& v = consumer->getView();
    constexpr int kp = KernelResponse::kPoints;
    entries.reserve (fCount);

    add ("sequence", Type::number, 0.0);
    add ("kernelGeneration", Type::number, 0.0);
    add ("sampleRate", Type::number, 0.0);
    add ("smearMs", Type::number, 0.0);
    add ("fade", Type::number, 1.0);
    add ("inputPeak", Type::number, 0.0);
    add ("outputPeak", Type::number, 0.0);
    add ("inputRms", Type::number, 0.0);
    add ("outputRms", Type::number, 0.0);
    add ("peakReductionDb", Type::number, 0.0);
    add ("shape", Type::number, 0.0);
    add ("stereo", Type::number, 0.0);
    add ("bypassed", Type::number, 0.0);
    add ("inMin", Type::array, toVar (v.frame.inMin));
    add ("inMax", Type::array, toVar (v.frame.inMax));
    add ("outMin", Type::array, toVar (v.frame.outMin));
    add ("outMax", Type::array, toVar (v.frame.outMax));
    add ("inputPeakL", Type::number, 0.0);
    add ("inputPeakR", Type::number, 0.0);
    add ("outputPeakL", Type::number, 0.0);
    add ("outputPeakR", Type::number, 0.0);
    add ("activeVoiceOrModeCount", Type::number, 0.0);
    add ("live", Type::boolean, false);
    add ("scopeCount", Type::number, 0.0);
    add ("scopeInMin", Type::array, toVar (v.scopeInMin));
    add ("scopeInMax", Type::array, toVar (v.scopeInMax));
    add ("scopeOutMin", Type::array, toVar (v.scopeOutMin));
    add ("scopeOutMax", Type::array, toVar (v.scopeOutMax));
    add ("kernelShownGeneration", Type::number, 0.0);
    add ("kernelTaps", Type::number, 0.0);
    add ("kernelRippleMaxDb", Type::number, 0.0);
    add ("kernelRippleMinDb", Type::number, 0.0);
    add ("kernelDiracPeakDb", Type::number, 0.0);
    add ("kernelFreqHz", Type::array, toVar (v.kernel.freqHz, kp));
    add ("kernelMagDb", Type::array, toVar (v.kernel.magDb, kp));
    add ("kernelGroupDelayMs", Type::array, toVar (v.kernel.groupDelayMs, kp));
    jassert (static_cast<int> (entries.size()) == fCount);

    *previous = v;
}

PhantomTelemetryModel::~PhantomTelemetryModel() = default;

void PhantomTelemetryModel::add (const char* name, yup::ComponentProperty::Type type, yup::var initial)
{
    entries.push_back ({ yup::Identifier (name), type, std::move (initial) });
}

//==============================================================================
std::vector<yup::BindingProvider::Property> PhantomTelemetryModel::getProperties() const
{
    std::vector<Property> properties;
    properties.reserve (entries.size());
    for (const auto& e : entries)
        properties.push_back ({ e.name, e.type, e.type == Type::array ? Type::number : Type::any });
    return properties;
}

yup::var PhantomTelemetryModel::getValue (const yup::Identifier& name) const
{
    for (const auto& e : entries)
        if (e.name == name)
            return e.value;
    return {};
}

void PhantomTelemetryModel::update (int field, yup::var newValue)
{
    auto& e = entries[static_cast<std::size_t> (field)];
    e.value = std::move (newValue);
    notifyValueChanged (e.name);
}

//==============================================================================
void PhantomTelemetryModel::discardPending (Ring& ring)
{
    consumer->discardPending (ring);
}

void PhantomTelemetryModel::tick (Ring& ring, sousa::MeteringSnapshot& meters, double nowSeconds, const FetchResponse& fetch)
{
    consumer->tick (ring, &meters, nowSeconds, [&fetch] (std::uint32_t generation, KernelResponse& out)
    {
        return fetch != nullptr && fetch (generation, out);
    });
    publish (false);
}

void PhantomTelemetryModel::publish (bool force)
{
    const auto& v = consumer->getView();
    const auto& p = *previous;
    const auto& f = v.frame;
    const auto& pf = p.frame;
    constexpr int kp = KernelResponse::kPoints;

    auto num = [&] (int field, double now, double before) {
        if (force || now != before)
            update (field, now);
    };

    num (fSequence, static_cast<double> (f.sequence), static_cast<double> (pf.sequence)); // uint32: exact in a double
    num (fKernelGeneration, static_cast<double> (f.kernelGeneration), static_cast<double> (pf.kernelGeneration));
    num (fSampleRate, f.sampleRate, pf.sampleRate);
    num (fSmearMs, f.smearMs, pf.smearMs);
    num (fFade, f.fade, pf.fade);
    num (fInputPeak, f.inputPeak, pf.inputPeak);
    num (fOutputPeak, f.outputPeak, pf.outputPeak);
    num (fInputRms, f.inputRms, pf.inputRms);
    num (fOutputRms, f.outputRms, pf.outputRms);
    num (fPeakReductionDb, f.peakReductionDb, pf.peakReductionDb);
    num (fShape, f.shape, pf.shape);
    num (fStereo, f.stereo, pf.stereo);
    num (fBypassed, f.bypassed, pf.bypassed);

    if (force || ! sameArray (f.inMin, pf.inMin))
        update (fInMin, toVar (f.inMin));
    if (force || ! sameArray (f.inMax, pf.inMax))
        update (fInMax, toVar (f.inMax));
    if (force || ! sameArray (f.outMin, pf.outMin))
        update (fOutMin, toVar (f.outMin));
    if (force || ! sameArray (f.outMax, pf.outMax))
        update (fOutMax, toVar (f.outMax));

    num (fInputPeakL, v.inputPeakL, p.inputPeakL);
    num (fInputPeakR, v.inputPeakR, p.inputPeakR);
    num (fOutputPeakL, v.outputPeakL, p.outputPeakL);
    num (fOutputPeakR, v.outputPeakR, p.outputPeakR);
    num (fActiveVoiceOrModeCount, v.activeVoiceOrModeCount, p.activeVoiceOrModeCount);

    if (force || v.live != p.live)
        update (fLive, v.live);
    num (fScopeCount, v.scopeCount, p.scopeCount);

    if (force || ! sameArray (v.scopeInMin, p.scopeInMin))
        update (fScopeInMin, toVar (v.scopeInMin));
    if (force || ! sameArray (v.scopeInMax, p.scopeInMax))
        update (fScopeInMax, toVar (v.scopeInMax));
    if (force || ! sameArray (v.scopeOutMin, p.scopeOutMin))
        update (fScopeOutMin, toVar (v.scopeOutMin));
    if (force || ! sameArray (v.scopeOutMax, p.scopeOutMax))
        update (fScopeOutMax, toVar (v.scopeOutMax));

    // Static kernel curves: only when a new generation's response arrived.
    if (force || v.kernelGeneration != p.kernelGeneration || v.hasKernel != p.hasKernel)
    {
        const auto& k = v.kernel;
        update (fKernelShownGeneration, static_cast<double> (v.kernelGeneration));
        update (fKernelTaps, static_cast<double> (k.taps));
        update (fKernelRippleMaxDb, k.rippleMaxDb);
        update (fKernelRippleMinDb, k.rippleMinDb);
        update (fKernelDiracPeakDb, k.diracPeakDb);
        update (fKernelFreqHz, toVar (k.freqHz, kp));
        update (fKernelMagDb, toVar (k.magDb, kp));
        update (fKernelGroupDelayMs, toVar (k.groupDelayMs, kp));
    }

    *previous = v;
}

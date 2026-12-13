// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "DimensionalShatterProcessor.h"
#include "DimensionalShatterEditor.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace
{
namespace P = sousa::shatter::params;

yup::AudioParameter::ParameterUnit toYupUnit (P::Unit unit) noexcept
{
    using U = yup::AudioParameter::ParameterUnit;
    switch (unit)
    {
        case P::Unit::percent:  return U::Percent;
        case P::Unit::seconds:  return U::Seconds;
        case P::Unit::decibels: return U::Decibels;
        case P::Unit::generic:  break;
    }
    return U::Generic;
}

yup::AudioParameter::Ptr buildParameter (int index)
{
    const auto& s = P::spec (index);

    yup::NormalisableRange<float> range (s.minValue, s.maxValue, s.interval, float (P::skewFactor (s)));

    auto builder = yup::AudioParameterBuilder()
                       .withID (s.id)
                       .withName (s.name)
                       .withHostID (s.hostId)
                       .withRange (range)
                       .withDefault (s.defaultValue)
                       .withUnit (toYupUnit (s.unit))
                       .withValueToString ([index] (float value) { return yup::String (P::formatValue (index, value).c_str()); })
                       .withStringToValue ([index] (const yup::String& text)
                       {
                           float value = P::spec (index).defaultValue; // unreadable text -> default
                           P::parseValue (index, text.toStdString(), value);
                           return value;
                       });

    if (s.interval > 0.0f)
        builder.withStepped (true);
    if (index == P::bypass)
        builder.withBypass (true);
    if (index == P::outputDb)
        builder.withCategory (yup::AudioParameter::Category::OutputGain);

    return builder.build();
}

/// Reads a saved property as a real value: numbers, booleans and numeric strings (XML round trip).
bool readNumber (const yup::var& v, float& out)
{
    if (v.isDouble() || v.isInt() || v.isInt64() || v.isBool())
    {
        out = static_cast<float> (static_cast<double> (v));
        return std::isfinite (out);
    }
    if (v.isString())
    {
        const auto text = v.toString().toStdString();
        char* end = nullptr;
        const double d = std::strtod (text.c_str(), &end);
        if (end == text.c_str() || ! std::isfinite (d))
            return false;
        out = static_cast<float> (d);
        return true;
    }
    return false;
}
} // namespace

//==============================================================================
yup::AudioBusLayout DimensionalShatterProcessor::makeBusLayout()
{
    return yup::AudioBusLayout (
        { yup::AudioBus ("main", yup::AudioBus::Type::Audio, yup::AudioBus::Direction::Input, 2) },
        { yup::AudioBus ("main", yup::AudioBus::Type::Audio, yup::AudioBus::Direction::Output, 2) });
}

DimensionalShatterProcessor::DimensionalShatterProcessor()
    : yup::AudioProcessor ("DIMENSIONAL SHATTER", makeBusLayout())
    , engine (std::make_unique<sousa::shatter::ShatterEngine>())
{
    // Order of addition == parameter index == HostID - 1.
    for (int i = 0; i < P::count; ++i)
    {
        parameters[std::size_t (i)] = buildParameter (i);
        addParameter (parameters[std::size_t (i)]);
    }

    engine->setMeteringSnapshot (&metering);
    setLatencySamples (0); // the dry path is untouched; the wet path is a reverb
}

DimensionalShatterProcessor::~DimensionalShatterProcessor() = default;

bool DimensionalShatterProcessor::isBusLayoutSupported (const yup::AudioBusLayout& layout) const
{
    const auto in = layout.getAudioBusNumChannels (0, true);
    const auto out = layout.getAudioBusNumChannels (0, false);
    return in == out && (in == 1 || in == 2);
}

//==============================================================================
void DimensionalShatterProcessor::prepareToPlay (const yup::AudioSpec& spec)
{
    for (int i = 0; i < P::count; ++i)
        engine->setParameter (i, parameters[std::size_t (i)]->getValue());

    engine->prepare (static_cast<double> (spec.sampleRate)); // allocates the mesh lines, smoothers jump to target
    setLatencySamples (0);
}

void DimensionalShatterProcessor::releaseResources()
{
    engine->reset();
}

void DimensionalShatterProcessor::flush()
{
    engine->reset();
}

void DimensionalShatterProcessor::processBlock (yup::AudioProcessContext<float>& context)
{
    render (context, false);
}

void DimensionalShatterProcessor::processBlockBypassed (yup::AudioProcessContext<float>& context)
{
    // The wrapper copied the input into the output: the engine crossfades 20 ms into that dry signal and keeps the
    // mesh running, so un-bypassing is clickless and the room is still warm.
    render (context, true);
}

void DimensionalShatterProcessor::render (yup::AudioProcessContext<float>& context, bool hostBypassed) noexcept
{
    yup::ScopedNoDenormals noDenormals; // decaying mesh content must not go denormal (x86 hosts)

    auto& audio = context.audio;
    const int numSamples = audio.getNumSamples();
    const int numChannels = audio.getNumChannels();
    if (numSamples <= 0 || numChannels <= 0)
        return;

    float* left = audio.getWritePointer (0);
    float* right = numChannels > 1 ? audio.getWritePointer (1) : nullptr;
    engine->setHostBypassed (hostBypassed);

    // 1. Parameters without automation events in this block: the value stored before the call (host automation end
    //    value, UI edits, state loads). Automated ones start from the engine's previous value and move at their event
    //    offsets below.
    std::uint32_t automated = 0;
    for (const auto& change : context.params)
        if (change.parameterIndex >= 0 && change.parameterIndex < P::count)
            automated |= 1u << change.parameterIndex;

    for (int i = 0; i < P::count; ++i)
        if (((automated >> i) & 1u) == 0)
            engine->setParameter (i, parameters[std::size_t (i)]->getValue());

    // 2. Walk the block, splitting at parameter events (sorted by offset).
    const auto* paramIt = context.params.begin();
    const auto* paramEnd = context.params.end();

    int pos = 0;
    while (pos < numSamples)
    {
        for (; paramIt != paramEnd && paramIt->sampleOffset <= pos; ++paramIt)
        {
            const int index = paramIt->parameterIndex;
            if (index >= 0 && index < P::count)
                engine->setParameter (index, parameters[std::size_t (index)]->convertToDenormalizedValue (paramIt->normalizedValue));
        }

        int next = numSamples;
        if (paramIt != paramEnd)
            next = std::min (next, std::max (pos + 1, paramIt->sampleOffset));

        engine->process (left + pos, right != nullptr ? right + pos : nullptr, next - pos);
        pos = next;
    }

    // Channels beyond the stereo pair (none in the supported layouts) are left as the wrapper filled them.
}

//==============================================================================
yup::Result DimensionalShatterProcessor::saveStateIntoDataTree (yup::DataTree& state)
{
    state = yup::DataTree (yup::Identifier (kStateType));
    auto transaction = state.beginTransaction();
    transaction.setProperty ("version", kStateVersion);

    for (int i = 0; i < P::count; ++i)
        transaction.setProperty (yup::Identifier (P::spec (i).id), static_cast<double> (parameters[std::size_t (i)]->getValue()));

    return yup::Result::ok();
}

yup::Result DimensionalShatterProcessor::loadStateFromDataTree (const yup::DataTree& state)
{
    if (! state.isValid() || state.getType() != yup::Identifier (kStateType))
        return yup::Result::fail ("Not a DIMENSIONAL SHATTER state");

    float version = 0.0f;
    if (! readNumber (state.getProperty ("version"), version) || version < 1.0f)
        return yup::Result::fail ("DIMENSIONAL SHATTER state has no valid version");

    // Newer versions are read by string ID too: IDs are permanent, so a newer session restores every parameter this
    // build knows and ignores the rest. Missing or unreadable values fall back to the default.
    std::array<float, std::size_t (P::count)> values {};
    for (int i = 0; i < P::count; ++i)
    {
        const auto& s = P::spec (i);
        float v = s.defaultValue;
        const yup::Identifier id (s.id);
        if (state.hasProperty (id) && ! readNumber (state.getProperty (id), v))
            v = s.defaultValue;
        values[std::size_t (i)] = P::legalise (i, v);
    }

    for (int i = 0; i < P::count; ++i)
        parameters[std::size_t (i)]->setValue (values[std::size_t (i)]);

    updateHostDisplay (ChangeDetails().withParameterValuesChanged (true));
    return yup::Result::ok();
}

//==============================================================================
yup::AudioProcessorEditor* DimensionalShatterProcessor::createEditor()
{
    return new DimensionalShatterEditor (*this);
}

//==============================================================================
extern "C" yup::AudioProcessor* createPluginProcessor()
{
    return new DimensionalShatterProcessor();
}

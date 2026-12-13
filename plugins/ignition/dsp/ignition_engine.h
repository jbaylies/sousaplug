// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION engine (T-005): the whole per-instance signal chain, framework-free so the standalone tests
// exercise exactly what the YUP processor runs. IgnitionProcessor only forwards parameter values, MIDI
// bytes and buffers, split at event offsets.
//
//   in ─┬─> IgnitionVoiceBank ─> Color (ADAA, per channel) ─> Output gain ─> mode fade ─┐
//       │                                                                               ├─> Mix ─> Bypass fade ─> out
//       └──────────────────────────────── dry (0-latency aligned) ──────────────────────┘
//
//  * Control grid: 16 samples counted in absolute samples since the last reset, aligned with the bank's
//    own grid, so output is bit-identical for any host block size given the same event positions.
//  * Color / Output / Mix: one-pole targets per 16-sample sub-block (tau 20 ms), linear per-sample ramps.
//    Color shape (ADAA drive/asymmetry) updates at sub-block boundaries; its linear amount ramps per sample.
//  * Mode switch: 10 ms fade-out of the wet path, switch at silence (bank restarts from rest), 10 ms
//    fade-in: the 20 ms output crossfade of the contract. Dry is untouched, so Mix < 100 % stays seamless.
//  * Bypass: 10 ms linear crossfade to the dry input. Once fully bypassed, DSP is skipped (no telemetry);
//    on release the bank and Color restart from rest and fade in.
//  * Focus voice: FocusVoiceSelector at each 256-sample telemetry frame boundary.
//  * Metering: per-call peaks merged into sousa::MeteringSnapshot with a lock-free max; the GUI reads
//    them with exchange(0) ("peak since last read").
//
// Real-time safety: no allocation, locks or I/O. Every audio-thread entry point is noexcept.

#pragma once

#include "ignition_chord_allocator.h"
#include "ignition_params.h"
#include "ignition_voice_bank.h"

#include <sousa_dsp/adaa_shaper.h>
#include <sousa_params/telemetry.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace sousa::ignition
{

class IgnitionEngine
{
public:
    static constexpr int kSubBlock = IgnitionVoiceBank::kSubBlock;
    static constexpr int kSubBlocksPerFrame = int (kFrameSamples) / kSubBlock;
    static constexpr double kSmoothSeconds = 0.020;
    static constexpr double kModeFadeSeconds = 0.010; // each way: 20 ms total
    static constexpr double kBypassFadeSeconds = 0.010;
    static constexpr double kFocusHoldSeconds = 0.200;

    using Bank = IgnitionVoiceBank;

    IgnitionEngine() noexcept
    {
        for (int i = 0; i < params::count; ++i)
            p[std::size_t (i)] = params::spec (i).defaultValue;
    }

    //==============================================================================
    // Message thread (prepareToPlay). No allocation.
    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        aSmooth = 1.0 - std::exp (-double (kSubBlock) / (kSmoothSeconds * fs));
        modeStep = float (1.0 / (kModeFadeSeconds * fs));
        bypassStep = float (1.0 / (kBypassFadeSeconds * fs));
        focusHoldFrames = std::max (1, int (std::ceil (kFocusHoldSeconds * fs / double (kFrameSamples))));
        colorL.prepare (fs);
        colorR.prepare (fs);

        bank.prepare (fs);
        activeMode = pendingMode();
        bank.setMode (activeMode);
        bank.setNumVoices (voiceCount());
        applyControls();
        retune();
        bank.snapSmoothers();

        // Snap post-core smoothers to their targets: a freshly prepared instance starts at its settings.
        colorCur = colorTarget();
        gainCur = gainTarget();
        mixCur = mixTarget();
        colorL.updateShape (colorCur);
        colorR.updateShape (colorCur);
        modeGain = modeTarget = 1.0f;
        hostBypass = false;
        dspSuspended = false;
        bypassGain = bypassTarget = bypassRequested (false) ? 0.0f : 1.0f;
        resetDsp();
    }

    /// Clears tails (flush()). Audio thread safe.
    void reset() noexcept { resetDsp(); }

    void setTelemetryRing (TelemetryRing* r) noexcept { bank.setTelemetryRing (r); }
    void setMeteringSnapshot (sousa::MeteringSnapshot* m) noexcept { meters = m; }

    //==============================================================================
    // Audio thread
    /// Real (display-unit) value of parameter `index` (params::Index), legalised here.
    void setParameter (int index, float value) noexcept
    {
        if (index < 0 || index >= params::count)
            return;
        value = params::legalise (index, value);
        auto& slot = p[std::size_t (index)];
        if (slot == value)
            return;
        slot = value;
        switch (index)
        {
            case params::igniteDb:
            case params::hysteresis:
            case params::bloom:
            case params::quench:
                controlsDirty = true;
                break;
            case params::freq:
            case params::voices:
            case params::chordSource:
            case params::chordRoot:
            case params::chordScale:
            case params::chordOctave:
            case params::chordSpread:
                tuningDirty = true;
                break;
            default:
                break; // mode, color, output, mix, bypass are read at each sub-block boundary
        }
    }

    float getParameter (int index) const noexcept { return p[std::size_t (index)]; }

    /// Raw MIDI bytes (one message). Note on/off feed the held-note set; CC 120/123 clear it.
    void handleMidi (const std::uint8_t* data, int numBytes) noexcept
    {
        if (data == nullptr || numBytes < 1)
            return;
        const int status = data[0] & 0xF0;
        if (status == 0x90 && numBytes >= 3)
        {
            if (data[2] > 0 ? held.noteOn (data[1] & 0x7F) : held.noteOff (data[1] & 0x7F))
                heldChanged();
        }
        else if (status == 0x80 && numBytes >= 3)
        {
            if (held.noteOff (data[1] & 0x7F))
                heldChanged();
        }
        else if (status == 0xB0 && numBytes >= 3 && (data[1] == 120 || data[1] == 123))
            held.clear(); // all sound / notes off: the last chord stays latched (see allocator)
    }

    /// In-place stereo processing. `right` may be nullptr for a mono bus (then L is mono in/out).
    /// `hostBypassed` is true from processBlockBypassed(); the bypass parameter is honoured as well.
    void process (float* left, float* right, int numSamples, bool hostBypassed) noexcept
    {
        hostBypass = hostBypassed;
        float inPkL = 0.0f, inPkR = 0.0f, outPkL = 0.0f, outPkR = 0.0f;
        int n = 0;
        while (n < numSamples)
        {
            if (subPos == 0)
                beginSubBlock();
            const int len = std::min (kSubBlock - subPos, numSamples - n);
            renderChunk (left + n, right != nullptr ? right + n : nullptr, len, inPkL, inPkR, outPkL, outPkR);
            subPos += len;
            n += len;
            if (subPos == kSubBlock)
            {
                subPos = 0;
                subBlockCounter = (subBlockCounter + 1) % kSubBlocksPerFrame;
            }
        }
        publishMeters (inPkL, right != nullptr ? inPkR : inPkL, outPkL, right != nullptr ? outPkR : outPkL);
    }

    //==============================================================================
    // Diagnostics (tests, message-thread readouts after processing stopped)
    int activeModeIndex() const noexcept { return int (activeMode); }
    int focusVoice() const noexcept { return focus.current(); }
    float wetModeGain() const noexcept { return modeGain; }
    float bypassMix() const noexcept { return bypassGain; }
    double voiceTargetHz (int v) const noexcept { return voiceHz[std::size_t (v)]; }
    const Bank& getBank() const noexcept { return bank; }
    int voiceCount() const noexcept { return params::toInt (p[params::voices]); }

private:
    using Mode = Bank::Mode;

    Mode pendingMode() const noexcept { return params::toInt (p[params::mode]) == 1 ? Mode::Chord : Mode::Single; }
    bool bypassRequested (bool hostBypassed) const noexcept { return hostBypassed || p[params::bypass] >= 0.5f; }
    double colorTarget() const noexcept { return double (p[params::color]) * 0.01; }
    double gainTarget() const noexcept { return std::pow (10.0, double (p[params::outputDb]) / 20.0); }
    double mixTarget() const noexcept { return double (p[params::mix]) * 0.01; }

    static void smooth (double& c, double t, double a) noexcept
    {
        c += a * (t - c);
        if (std::abs (t - c) < 1e-9 * (1.0 + std::abs (t)))
            c = t;
    }

    void heldChanged() noexcept
    {
        // Releasing the last key keeps the chord latched: retune only while something is held.
        if (! held.empty())
            tuningDirty = true;
    }

    void applyControls() noexcept
    {
        IgnitionControls c;
        c.igniteDb = p[params::igniteDb];
        c.hysteresis = double (p[params::hysteresis]) * 0.01;
        c.bloom = p[params::bloom];
        c.quench = double (p[params::quench]) * 0.01;
        bank.setControls (c);
        controlsDirty = false;
    }

    void retune() noexcept
    {
        bank.setNumVoices (voiceCount());
        if (activeMode == Mode::Single)
            bank.setSingleFrequency (p[params::freq]);
        else
        {
            NotePool pool;
            const bool midiSource = params::toInt (p[params::chordSource]) == 0;
            if (midiSource && ! held.empty())
            {
                buildHeldPool (held, pool);
                latchedPool = pool;
            }
            else if (midiSource && latchedPool.size > 0)
                pool = latchedPool;
            else
                buildRecipePool (params::toInt (p[params::chordRoot]), params::toInt (p[params::chordScale]),
                                 params::toInt (p[params::chordOctave]), params::toInt (p[params::chordSpread]), pool);

            if (allocateVoices (pool, voiceCount(), fs, voiceHz))
                for (int v = 0; v < voiceCount(); ++v)
                    bank.setVoiceFrequency (v, voiceHz[std::size_t (v)]);
        }
        tuningDirty = false;
    }

    void resetDsp() noexcept
    {
        bank.reset();
        colorL.reset();
        colorR.reset();
        subPos = 0;
        subBlockCounter = 0;
        focus.reset();
        bank.setFocusVoice (0);
    }

    void beginSubBlock() noexcept
    {
        // ---- bypass state machine (fully bypassed: no DSP; leaving it: restart from rest) ----
        const bool wantBypass = bypassRequested (hostBypass);
        if (dspSuspended && ! wantBypass)
        {
            dspSuspended = false;
            resetDsp(); // subPos is 0 here, so the bank grid realigns with ours
        }
        bypassTarget = wantBypass ? 0.0f : 1.0f;

        // ---- mode crossfade: fade wet out, switch at silence, fade back in ----
        const Mode want = pendingMode();
        if (want != activeMode && modeGain <= 0.0f)
        {
            activeMode = want;
            bank.setMode (activeMode); // re-routes every lane from rest
            focus.reset();
            bank.setFocusVoice (0);
            tuningDirty = true;
        }
        modeTarget = (want == activeMode) ? 1.0f : 0.0f;

        if (controlsDirty)
            applyControls();
        if (tuningDirty)
            retune();

        // ---- focus voice, exactly at telemetry frame boundaries ----
        if (subBlockCounter == 0 && ! dspSuspended)
        {
            const int valid = activeMode == Mode::Single ? 2 : voiceCount();
            const int f = activeMode == Mode::Single
                              ? 0
                              : focus.update ([this] (int v) { return bank.laneRadius (v); }, valid, focusHoldFrames);
            bank.setFocusVoice (f);
        }

        // ---- post-core smoothers: one-pole target per sub-block, linear ramp inside ----
        const double c0 = colorCur, g0 = gainCur, m0 = mixCur;
        smooth (colorCur, colorTarget(), aSmooth);
        smooth (gainCur, gainTarget(), aSmooth);
        smooth (mixCur, mixTarget(), aSmooth);
        colorL.updateShape (c0);
        colorR.updateShape (c0);
        colorRamp = float (c0);
        gainRamp = float (g0);
        mixRamp = float (m0);
        colorInc = float ((colorCur - c0) / kSubBlock);
        gainInc = float ((gainCur - g0) / kSubBlock);
        mixInc = float ((mixCur - m0) / kSubBlock);
    }

    void renderChunk (float* L, float* R, int len, float& inPkL, float& inPkR, float& outPkL, float& outPkR) noexcept
    {
        std::array<float, kSubBlock> dryL {}, dryR {}, wetL {}, wetR {};
        for (int j = 0; j < len; ++j)
        {
            dryL[std::size_t (j)] = L[j];
            dryR[std::size_t (j)] = R != nullptr ? R[j] : L[j];
            inPkL = std::max (inPkL, std::abs (dryL[std::size_t (j)]));
            inPkR = std::max (inPkR, std::abs (dryR[std::size_t (j)]));
        }

        if (dspSuspended)
        {
            // Pure pass-through: the buffer already holds the dry input.
            for (int j = 0; j < len; ++j)
            {
                outPkL = std::max (outPkL, std::abs (dryL[std::size_t (j)]));
                outPkR = std::max (outPkR, std::abs (dryR[std::size_t (j)]));
            }
            advanceRamps (len);
            return;
        }

        bank.process (dryL.data(), dryR.data(), wetL.data(), wetR.data(), len);

        for (int j = 0; j < len; ++j)
        {
            const auto i = std::size_t (j);
            const double c = colorRamp;
            const float wl = float (colorL.process (double (wetL[i]), c)) * gainRamp * modeGain;
            const float wr = float (colorR.process (double (wetR[i]), c)) * gainRamp * modeGain;
            const float ml = dryL[i] + mixRamp * (wl - dryL[i]);
            const float mr = dryR[i] + mixRamp * (wr - dryR[i]);
            float ol = dryL[i] + bypassGain * (ml - dryL[i]);
            float orr = dryR[i] + bypassGain * (mr - dryR[i]);
            if (! std::isfinite (ol))
                ol = 0.0f;
            if (! std::isfinite (orr))
                orr = 0.0f;

            if (R != nullptr)
            {
                L[j] = ol;
                R[j] = orr;
            }
            else
                L[j] = 0.5f * (ol + orr);
            outPkL = std::max (outPkL, std::abs (ol));
            outPkR = std::max (outPkR, std::abs (orr));

            colorRamp += colorInc;
            gainRamp += gainInc;
            mixRamp += mixInc;
            stepFades();
        }

        if (bypassGain <= 0.0f && bypassTarget <= 0.0f)
            dspSuspended = true; // fully bypassed from the next sub-block
    }

    void stepFades() noexcept
    {
        modeGain = modeTarget > modeGain ? std::min (modeTarget, modeGain + modeStep)
                                         : std::max (modeTarget, modeGain - modeStep);
        bypassGain = bypassTarget > bypassGain ? std::min (bypassTarget, bypassGain + bypassStep)
                                               : std::max (bypassTarget, bypassGain - bypassStep);
    }

    void advanceRamps (int len) noexcept
    {
        colorRamp += colorInc * float (len);
        gainRamp += gainInc * float (len);
        mixRamp += mixInc * float (len);
        for (int j = 0; j < len; ++j)
            stepFades();
    }

    static void atomicMax (std::atomic<float>& a, float v) noexcept
    {
        float prev = a.load (std::memory_order_relaxed);
        while (v > prev && ! a.compare_exchange_weak (prev, v, std::memory_order_relaxed))
        {
        }
    }

    void publishMeters (float inL, float inR, float outL, float outR) noexcept
    {
        if (meters == nullptr)
            return;
        atomicMax (meters->inputPeakL, inL);
        atomicMax (meters->inputPeakR, inR);
        atomicMax (meters->outputPeakL, outL);
        atomicMax (meters->outputPeakR, outR);
        const auto active = dspSuspended ? 0u : std::uint32_t (activeMode == Mode::Single ? 2 : voiceCount());
        meters->activeVoiceOrModeCount.store (active, std::memory_order_relaxed);
    }

    //==============================================================================
    Bank bank;
    sousa::dsp::AsymTanhADAA colorL, colorR;
    HeldNotes held;
    NotePool latchedPool;
    FocusVoiceSelector focus;
    std::array<double, kMaxVoices> voiceHz {};
    std::array<float, std::size_t (params::count)> p {};
    sousa::MeteringSnapshot* meters = nullptr;

    double fs = 48000.0;
    double aSmooth = 1.0;
    int focusHoldFrames = 38;
    Mode activeMode = Mode::Single;
    bool controlsDirty = true, tuningDirty = true;
    bool hostBypass = false, dspSuspended = false;
    int subPos = 0, subBlockCounter = 0;

    double colorCur = 0.25, gainCur = 1.0, mixCur = 1.0;
    float colorRamp = 0.25f, gainRamp = 1.0f, mixRamp = 1.0f;
    float colorInc = 0.0f, gainInc = 0.0f, mixInc = 0.0f;
    float modeGain = 1.0f, modeTarget = 1.0f, modeStep = 1.0f / 480.0f;
    float bypassGain = 1.0f, bypassTarget = 1.0f, bypassStep = 1.0f / 480.0f;
};

} // namespace sousa::ignition

// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION Chord-mode voice allocator (T-005). Framework-free, allocation-free, noexcept: safe on the
// audio thread.
//
// Both chord sources build an ascending *pool* of MIDI note numbers, then fill voices 0..N-1 from the
// bottom of the pool:
//
//   * Root + Scale: scale degrees from root in Base Octave (C4 = MIDI 60, so octave 2 starts at C2 = 36),
//     repeated over Spread octaves. C Min7, octave 2, spread 2 gives C2 Eb2 G2 Bb2 C3 Eb3 G3 Bb3, so
//     6 voices are C2 Eb2 G2 Bb2 C3 Eb3 (matches ignition.models.json).
//   * MIDI held notes: the held notes, ascending, deduplicated across channels. Root/Scale/Octave/Spread
//     do not apply (the UI dims them). When every key is released the last chord stays latched, since
//     a resonator bank has no gate and silence comes from the input. Before the first note arrives, the
//     Root + Scale recipe stands in, so the plugin rings on first load.
//
// More voices than pool notes: voice v takes pool[v mod P] on layer v / P, and each layer above the
// first is detuned by +3, -3, +6, -6, ... cents, so doubled voices beat gently instead of summing
// identical copies. Slot order is stable: voice v always keeps the same pool position when notes retune
// (UI spec "Preserve slot order when notes retune").
//
// Range: each frequency is folded by octaves into [kMinHz, maxHz] with maxHz = min(16 kHz, 0.45 fs)
// (contract cap). Octave folding keeps pitch class, where clamping would merge several voices on one
// pitch.

#pragma once

#include "ignition_telemetry.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace sousa::ignition
{

struct ScaleDef
{
    std::array<std::int8_t, 12> degrees;
    int size;
};

/// Order matches params::kScaleChoices: Maj, Min, Maj7, Min7, Major, Minor, Pentatonic, Chromatic.
inline constexpr std::array<ScaleDef, 8> kScales { {
    { { 0, 4, 7 }, 3 },                                 // Maj (triad)
    { { 0, 3, 7 }, 3 },                                 // Min (triad)
    { { 0, 4, 7, 11 }, 4 },                             // Maj7
    { { 0, 3, 7, 10 }, 4 },                             // Min7
    { { 0, 2, 4, 5, 7, 9, 11 }, 7 },                    // Major (Ionian)
    { { 0, 2, 3, 5, 7, 8, 10 }, 7 },                    // Minor (natural / Aeolian)
    { { 0, 2, 4, 7, 9 }, 5 },                           // Pentatonic (major)
    { { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, 12 },   // Chromatic
} };

inline constexpr double kMinHz = 20.0;
inline constexpr double kMaxHz = 16000.0;
inline constexpr double kLayerDetuneCents = 3.0;

inline double midiToHz (double note) noexcept { return 440.0 * std::exp2 ((note - 69.0) / 12.0); }

/// Folds by whole octaves into [kMinHz, maxHz] (maxHz >= 2 kMinHz always holds for fs >= 88.9 Hz).
inline double foldIntoRange (double hz, double maxHz) noexcept
{
    if (! (hz > 0.0) || ! std::isfinite (hz))
        return kMinHz;
    while (hz > maxHz)
        hz *= 0.5;
    while (hz < kMinHz)
        hz *= 2.0;
    return hz;
}

inline double maxVoiceHz (double sampleRate) noexcept { return std::fmin (kMaxHz, 0.45 * sampleRate); }

/// 128-key held-note set (velocity > 0 note-ons minus note-offs), independent of channel.
class HeldNotes
{
public:
    /// Returns true if the set changed.
    bool noteOn (int note) noexcept
    {
        if (note < 0 || note > 127)
            return false;
        auto& c = counts[std::size_t (note)];
        const bool changed = c == 0;
        if (c < 255)
            ++c; // the same key held on several channels needs as many note-offs
        return changed;
    }

    bool noteOff (int note) noexcept
    {
        if (note < 0 || note > 127)
            return false;
        auto& c = counts[std::size_t (note)];
        if (c == 0)
            return false;
        --c;
        return c == 0;
    }

    void clear() noexcept { counts.fill (0); }

    bool empty() const noexcept
    {
        for (auto c : counts)
            if (c != 0)
                return false;
        return true;
    }

    /// Ascending held notes into `out`; returns how many (<= 128).
    int collect (std::array<std::uint8_t, 128>& out) const noexcept
    {
        int n = 0;
        for (int k = 0; k < 128; ++k)
            if (counts[std::size_t (k)] != 0)
                out[std::size_t (n++)] = std::uint8_t (k);
        return n;
    }

private:
    std::array<std::uint8_t, 128> counts {};
};

/// Pool of MIDI note numbers, ascending. Max: 12 chromatic degrees x 4 octaves = 48, or 128 held keys.
struct NotePool
{
    std::array<std::uint8_t, 128> notes {};
    int size = 0;
};

/// Root + Scale recipe. Inputs are the contract's integer values (clamped here).
inline void buildRecipePool (int root, int scale, int baseOctave, int spreadOctaves, NotePool& pool) noexcept
{
    root = root < 0 ? 0 : (root > 11 ? 11 : root);
    scale = scale < 0 ? 0 : (scale > 7 ? 7 : scale);
    baseOctave = baseOctave < 0 ? 0 : (baseOctave > 6 ? 6 : baseOctave);
    spreadOctaves = spreadOctaves < 1 ? 1 : (spreadOctaves > 4 ? 4 : spreadOctaves);

    const auto& s = kScales[std::size_t (scale)];
    const int base = 12 * (baseOctave + 1) + root; // C4 = 60
    pool.size = 0;
    for (int o = 0; o < spreadOctaves; ++o)
        for (int d = 0; d < s.size; ++d)
        {
            const int note = base + 12 * o + s.degrees[std::size_t (d)];
            if (note >= 0 && note <= 127)
                pool.notes[std::size_t (pool.size++)] = std::uint8_t (note);
        }
}

inline void buildHeldPool (const HeldNotes& held, NotePool& pool) noexcept { pool.size = held.collect (pool.notes); }

/// Fills hz[0..numVoices-1] from the pool (see header comment). Slots >= numVoices are left untouched.
/// Returns false (and writes nothing) for an empty pool.
inline bool allocateVoices (const NotePool& pool, int numVoices, double sampleRate,
                            std::array<double, kMaxVoices>& hz) noexcept
{
    if (pool.size <= 0)
        return false;
    numVoices = numVoices < 1 ? 1 : (numVoices > int (kMaxVoices) ? int (kMaxVoices) : numVoices);
    const double maxHz = maxVoiceHz (sampleRate);
    for (int v = 0; v < numVoices; ++v)
    {
        const int layer = v / pool.size;
        const int idx = v % pool.size;
        double cents = 0.0;
        if (layer > 0)
            cents = ((layer % 2 == 1) ? 1.0 : -1.0) * kLayerDetuneCents * double ((layer + 1) / 2);
        hz[std::size_t (v)] = foldIntoRange (midiToHz (double (pool.notes[std::size_t (idx)]) + cents / 100.0), maxHz);
    }
    return true;
}

//==============================================================================
/// Chooses which voice's orbit goes into the telemetry trace (telemetry.focusVoice).
///
/// The trace must not flicker between voices (the UI breaks history on every focus change), so a new
/// voice takes focus only after it has been clearly the strongest (> 1.5 x the current focus radius,
/// and above -60 dB re r2) for `holdFrames` consecutive telemetry frames (~200 ms). Evaluated once per
/// 256-sample telemetry frame, at the frame boundary, so a frame never mixes two voices' samples.
class FocusVoiceSelector
{
public:
    static constexpr float kSwitchRatio = 1.5f;
    static constexpr float kAudibleRadius = 1.0e-3f;

    void reset() noexcept
    {
        focus = 0;
        candidate = -1;
        candidateFrames = 0;
    }

    int current() const noexcept { return focus; }

    /// radius[v] for v < numVoices: current orbit radius (r2 = 1). Returns the focus voice.
    template <typename RadiusFn>
    int update (RadiusFn&& radius, int numVoices, int holdFrames) noexcept
    {
        if (numVoices <= 0)
        {
            reset();
            return focus;
        }
        if (focus >= numVoices)
            reset();

        int best = focus;
        float bestR = radius (focus);
        for (int v = 0; v < numVoices; ++v)
        {
            const float r = radius (v);
            if (r > bestR)
            {
                best = v;
                bestR = r;
            }
        }

        const float focusR = radius (focus);
        if (best != focus && bestR > kAudibleRadius && bestR > kSwitchRatio * focusR)
        {
            if (best == candidate)
                ++candidateFrames;
            else
            {
                candidate = best;
                candidateFrames = 1;
            }
            if (candidateFrames >= holdFrames)
            {
                focus = best;
                candidate = -1;
                candidateFrames = 0;
            }
        }
        else
        {
            candidate = -1;
            candidateFrames = 0;
        }
        return focus;
    }

private:
    int focus = 0;
    int candidate = -1;
    int candidateFrames = 0;
};

} // namespace sousa::ignition

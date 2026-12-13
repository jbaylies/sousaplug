# IGNITION · 01 · Family 143

**Design goal** — let a musician see a strike cross the ignition threshold, settle into a sustained orbit and fall away under Quench. Keep the tuning, input level and actual voice state visible together. Apply the [suite rules](GUI_DESIGN_SYSTEM.md) and [ADR-006](DECISIONS.md).

The local [parameter contract](PARAMETER_CONTRACT.md) gives stability rules only. The detailed ID order, defaults and field names below come from the T-001 handoff §3/§5 and `plugins/ignition/dsp/ignition_telemetry.h` at DSP commit `af144a9`. ADR-006 supersedes the proposal's ring capacity and stereo discussion. Check the integrated declarations against these tables before wiring automation. Resolve discrepancies with DSP without renumbering anything.

## Faceplate

Default and minimum **960 × 600** logical units, 8:5, maximum 1920 × 1200. Coordinates below are top-left x, y, width, height at 1×. Use a Column with a header and padded body, then two Rows with 16-unit gutters. Use a Stack for coincident tuning pages and layered plot. Scale as a single design with the suite resize policy.

| Surface | Rectangle | Contents |
|---|---|---|
| Header | 0, 0, 960, 56 | SOUSAPLUG 01 / IGNITION, mode, Display menu, bypass |
| Tuning | 16, 72, 224, 336 | Single frequency or Chord bank setup |
| Phase space | 256, 72, 480, 336 | 304 square plot and 128-wide legend/lattice |
| Output | 752, 72, 192, 336 | Input and output stereo meters, Output and Mix |
| Dynamics | 16, 424, 928, 160 | Ignite Threshold, Hysteresis, Bloom, Quench, Color |

Header mode occupies (384,12,192,32), Display (712,12,96,32), bypass (824,12,120,32). Display holds reduced motion and reduced GPU. Use orange `palette.ignition` on the index, arc fills and measured trajectory. Keep Active visually quieter than Bypassed.

All following panel coordinates are local.

- **Tuning** uses 16-unit padding. Single shows Frequency at y=16, a 112 dial at (56,60), centered 28-size Hz value at y=188 and “Independent L / R” at y=276. Chord uses six 44-high rows starting at y=16 with 8 gaps. Order is Voices, Chord Source, Root, Scale, Base Octave, Spread. Use 92 for label, 4 gap and 96 for the value with a 32-high hit box. Shorten Chord Source to “Source” and MIDI held notes to “MIDI”. Show choices in a popup wide enough for full names. Under MIDI, dim and disable the four pitch recipe fields, retain their settings and explain “From held notes”. Confirm Spread applicability with DSP when the MIDI allocator lands.
- **Output** uses two 80-wide columns at x=16 and 96, input then output. Place headings at y=16, meter tracks at y=40..168 with labels beside them, peak text at y=172. Center 72 dials at (56,244) and (136,244), with labels above and editable values at y=288. No automatic gain changes from the view.
- **Dynamics** has five 176-wide cells at x=0,188,376,564,752. Center each label at y=18, 72 dial at y=72 and 32-high readout at y=120. Put a fixed triangle at noon on Quench, annotated “50%” alongside. Explain “Past 50%, sustained voices release faster” on focus. Separate Color with a fine vertical rule at x=746 to indicate post-core processing.
- Change tuning pages immediately on `params.mode`. Remove the hidden page from input, focus and accessibility. Never reset its values. Clear old traces and wait for matching telemetry before displaying the new bank. Single runs independent stereo voices. Show only the supplied focus trace. Chord runs a mono-sum bank with stereo panning. Lattice position conveys voice index only.

## Parameter model

Install YUP's AudioParameterBindingProvider as `params` with editor parameter listening before loading YUI. The suffix is the permanent string ID. Use real parameter values and the processor's range, interval, skew and formatter. Percentages below are display units. Convert once at the presentation boundary if the parameter stores fractions. Choices use zero-based indices in listed order. Use bounded integer steppers for counts and octaves. Keep a single host gesture per edit and never echo automation back as a gesture.

| HostID | Binding | Control | Range or order | Default |
|---:|---|---|---|---|
| 1 | `params.mode` | Mode segments | Single, Chord | Single |
| 2 | `params.freq` | Frequency | 20–16000 Hz log, effective cap 0.45 × sample rate | 110 Hz |
| 3 | `params.ignite_db` | Ignite Threshold | −60…0 dBFS | −24 |
| 4 | `params.hysteresis` | Hysteresis | 0–100% | 50% |
| 5 | `params.bloom` | Bloom | μ 0.005–0.200 log | 0.030 |
| 6 | `params.quench` | Quench | 0–100% | 0% |
| 7 | `params.color` | Color | 0–100% ADAA asymmetry | 25% |
| 8 | `params.output_db` | Output | −48…+12 dB | 0 |
| 9 | `params.mix` | Mix | 0–100% wet | 100% |
| 10 | `params.voices` | Voices | 1–24 | 6 |
| 11 | `params.chord_source` | Source | MIDI held notes, Root+Scale | MIDI |
| 12 | `params.chord_root` | Root | C through B chromatically | C |
| 13 | `params.chord_scale` | Scale | Maj, Min, Maj7, Min7, Major, Minor, Pentatonic, Chromatic | Min7 |
| 14 | `params.chord_octave` | Base Octave | 0–6 | 2 |
| 15 | `params.chord_spread` | Spread | 1–4 octaves | 2 |
| 16 | `params.bypass` | Host bypass switch | off, on | off |

Show Hz to one decimal below 1000 and whole Hz above, dB to tenths, percentages to whole points and μ to three decimals. Preserve full values when editing. Show effective tuning from the focus voice if clamped. Ignite Threshold sets input sensitivity. Hysteresis changes ρ. Bloom controls growth and damping. Color changes the sound after the core. None of these should fake a change to the measured trace.

## Read-only telemetry model

Expose the 520-byte frame as typed model values on the message thread. Widen unsigned sequence to an exactly representable number. Arrays below are flat numeric arrays with fixed lengths. All indices are zero-based internally. Display voice numbers starting at 01.

| Path | Meaning and consumer |
|---|---|
| `telemetry.sequence` | uint32 frame order and gap detection modulo 2³² |
| `telemetry.sampleRate` | Hz for history timing and frequency limit |
| `telemetry.rho` | r₁/r₂, inner reference radius |
| `telemetry.quench` | Smoothed amount 0–1 for field deformation |
| `telemetry.quenchSaddleNode` | Normalized boundary, nominally 0.5, for field and status |
| `telemetry.inputPeak`, `telemetry.outputPeak` | Linear frame peaks, aggregate for the two peak labels |
| `telemetry.mode` | 0 Single, 1 Chord, gates matching display |
| `telemetry.numVoices` | Valid slot count up to 24, independent of requested Voices |
| `telemetry.focusVoice` | Index for trace, bracket and pitch readout |
| `telemetry.reserved` | Padding, omit from provider and fixtures, never interpret |
| `telemetry.latchedMask` | End-of-frame latch bits, filled centers and latch count |
| `telemetry.aboveThresholdMask` | End-of-frame crossing state, upper tick per slot |
| `telemetry.ignitionEventMask` | Upward crossings, orange outward mark |
| `telemetry.releaseEventMask` | Downward crossings, blue inward mark |
| `telemetry.traceX`, `telemetry.traceY` | 32 paired orbit samples, oldest first, stride 8 audio samples |
| `telemetry.voiceRadius` | 24 frame maxima relative to r₂, glyph size |
| `telemetry.voiceFreqHz` | 24 smoothed tunings, focus pitch readout |
| `telemetry.voiceState` | 24 codes, 0 Silent, 1 Resonating, 2 Igniting, 3 Latched, 4 Quenching |

Project the separate MeteringSnapshot atomics to `telemetry.inputPeakL`, `telemetry.inputPeakR`, `telemetry.outputPeakL`, `telemetry.outputPeakR` and `telemetry.activeVoiceOrModeCount` for stereo bars and activity diagnostics. Do not infer stereo levels from frame peaks.

### Consumer and event lifetime

1. One message-thread consumer drains `LockFreeTelemetryRing<IgnitionTelemetryFrame, 64>` using tryPop until empty, bounded at 63 pops per tick. The ring reserves one slot and rejects new pushes when full. At 256 samples/frame expect 187.5 Hz at 48 kHz and 375 Hz at 96 kHz. Drain at 60 Hz regardless of visual throttling. Never reset a live ring or call a widget from audio.
2. Process in sequence order. Accumulate peak maxima and OR each event mask separately until presentation. Restrict masks to valid slots. Append every valid trace pair to bounded history. Use the newest matching frame for steady values. Publish once per presentation, including derived GUI arrays for history and event ages. Keep raw paths intact. Do not replay a held event on repaint.
3. For bit v, start an independent 160 ms fade per event type. If both fire, show both marks and use the newest steady bits for the center. Limit flashes to local strokes, coalescing rapid repeats. Reduced motion uses a static up/down indicator for 600 ms. Clear expired marks by monotonic time, even on transport stop.
4. Break history on sequence gaps, rate or focus changes and clear bank state on mode changes. Discard invalid points, never join across gaps. If focus is out of range or count is zero, show dashes. After 250 ms without data clear transient marks, fade meters to floor and show “No data”. On reopen discard queued history before accepting fresh frames. Silence with advancing sequence remains live.

## Phase-space window

Place the plot at (16,16,304,304) and the rail at (336,16,128,304). In plot-local units use center (152,152), R=120 and map (x,y) to (152+120x,152−120y). Clip to the plot. Keep overshoots at true scale, marking a clipped endpoint at the border. Render back to front as follows.

1. **Graticule.** Fill with plot, add grid crosshairs, half-unit ticks, +x right and +y up. Draw a minute tick at each quadrant of the unit circle. Cache until scale changes.
2. **Field.** One transparent GLSL 450 image shader under the marks. Use a soft amber halo at r₁ and a narrower orange halo at r₂. Keep the field independent of trace updates.
3. **References.** Always draw vector r₁ at R × ρ in threshold, 1.5 wide with 6/4 dashes. Draw r₂ at R in boundary, solid 1.5, accenting it when the focus latch bit is set. Beyond the saddle retain both as faint labeled reference guides. The DSP can keep ringing near the boundary. Only telemetry clears a latch.
4. **Trace.** Retain the last 80 ms, capped at 1024 pairs. Sample age comes from stride and sample rate. Render the newest 32 points intact and evenly sample up to 224 older points, fading from 10% to 100% orange with age decreasing. Join consecutive retained samples only when adjacent in the original stream and less than 0.25 orbit units apart. Otherwise use dots to avoid false chords at high tuning. Finish with a 3-unit white head and focus event marks. Reduced GPU keeps 32 recent and up to 32 older points. Reduced motion shows only the current point and state.
5. **Rail.** At local y=0,24,48 show focus number and Hz, state, then latch count / valid count. At y=80..224 in Single show a dashed r₁ swatch with numeric ρ, solid r₂ with 1.00 and input/output frame peaks. In Chord substitute the lattice below. At y=232 and 252 show the compact r₁/r₂ legend in Chord and the X/Y axis directions in Single. At y=276 show “Sustain”, “At saddle” or “Quench” using smoothed amount below, within ±0.005 of, or above the boundary. Keep this status separate from the reported voice state.

### Quench and shader interface

Use the following declarations with the shared palette in scope. The field Component fills the plot in a Stack. Put the graticule below and an input-transparent vector drawing above. Skip the field when data is invalid or GPU reduction is enabled.

```yui
shader OrbitField {
    fragment: "fx/orbit.frag";
    property innerRadius: number = 0.5;
    property dampingAmount: number = 0;
    property saddlePoint: number = 0.5;
    property innerTint: color = palette.threshold;
    property outerTint: color = palette.ignition;
}

drawing OrbitGlow {
    property orbitRatio: number = 0.5;
    property orbitDamping: number = 0;
    property orbitSaddle: number = 0.5;
    use OrbitField {
        bounds: bounds;
        innerRadius: orbitRatio;
        dampingAmount: orbitDamping;
        saddlePoint: orbitSaddle;
    }
}

Component {
    drawing: OrbitGlow;
    orbitRatio: telemetry.rho;
    orbitDamping: telemetry.quench;
    orbitSaddle: telemetry.quenchSaddleNode;
}
```

Use set 0 binding 0 for a single uniform block with vec4 innerTint, outerTint, resolution, then float innerRadius, dampingAmount, saddlePoint. YUP supplies resolution in pixels and inverse pixels. Input vec2 uv and output vec4 color both use location 0. UV origin is upper left. Use premultiplied output. No texture, time uniform, per-voice fragment loop or offscreen blur.

Compute radial distance in orbit units as length of centered UV scaled by 304/120. Antialias with at least one physical pixel. For q = smoothed Quench, s = saddle point and a = ρ, use this **illustrative envelope** for the glow only:

- Clamp q and a to [0,1], s away from 0 and 1. Let m = (1+a²)/2 and h = (1−a²)/2 × √max(0,1−q/s).
- Center the two halos at √(m−h) and √(m+h). Use smooth falloff over 6 and 4 logical units with peak alpha 0.30 and 0.22 respectively. They meet at √m at the saddle. Above it fade the merged halo to zero with (1−q)/(1−s).
- This visualizes the averaged squared-radius roots assuming a linear ramp of added damping to the saddle. ADR-006 specifies the endpoints. Treat the interpolation as schematic. Keep the measured coordinates and reference circles fixed under this deformation. In vector-only mode use two thin translucent contours at the same radii, without glow.

### Chord lattice

Use four columns by six rows, slot v at rail-local (16 + 32 × (v mod 4), 92 + 24 × floor(v/4)). Preserve slot order when notes retune. Draw unused slots as tiny grid dashes. For valid slots use radius 3 + 6 × clamp(voiceRadius,0,1). Show Silent as a pin, Resonating as an open circle, Igniting with an upward wedge, Latched with a double rim and Quenching with a downward wedge. Add steady bits and transient marks as specified above. Bracket focus in white. The 24 marks form one read-only instrument, without tiny interactive targets. Provide a text summary of focus pitch, state and latch count. Never synthesize 24 phase angles from scalar radii.

## Phase 4b acceptance scenes

Supply `main.models.json` beside the entry with top-level params and telemetry objects, all named fields except padding and all derived drawing inputs. Use fixed-length populated numeric arrays. Use stock components and YUI drawings so headless tools can exercise the layout without the processor. Bind numeric arrays into drawing properties and use bounded repeats for vector marks. Freeze event ages in fixtures.

| Scene | Expected result |
|---|---|
| Single, 48 kHz, ρ=0.5, q=0, focus 0 | Inner radius 60, outer 120. Samples (1,0) and (0,1) land at (272,152) and (152,32) |
| Sweep q through 0.49, 0.50, 0.51 and 1 | Halos merge near radius 94.87 at 0.50 then disappear at 1. Latched state can persist |
| Chord, 24 voices, latch mask 8388609 | Only slots 01 and 24 filled. Changing source retains pitch settings |
| Burst across four frames, both crossings on slot 2 | Both indications survive one drain. No repeat on unchanged sequence |
| Lost frame, stopped host, reopen, mode automation | No connecting jump, stale flash or hidden-page edits |
| Missing shader, both reductions, bypass and 2× scale | Readable calibrated rings, state, targets and meters in all cases |

Run the suite review matrix with both tuning pages. Compare live Metal and D3D11 captures to fixtures, including a high-frequency trace where decimation makes the motion stroboscopic. The portrait shows sampled positions and cannot establish rotation speed.

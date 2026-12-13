# 02 PHANTOM TRANSIENT · T-008

**How far did the attack spread, and did its tone change?** Align the dry and dispersed mid signals on one clock. Directly below, show where the kernel delays frequencies and how much it changes their level. Keep both plots visible during every edit.

Follow [ADR-008](DECISIONS.md#adr-008-phantom-transient-contract-locked-phase-6--plugin-2) and the [suite design system](GUI_DESIGN_SYSTEM.md). ADR-008 locks the proposal headers. Keep six parameters, zero reported latency, no Mix and no post-clipper. Group delay describes frequency-dependent timing within the effect.

## Faceplate

Use IGNITION’s **960 × 600** default and minimum, 8:5 up to 1920 × 1200. Scale uniformly once in logical space, center in excess space and let YUP handle backing pixels. Root Column, 56 header, padded Row with three columns and a two-panel center Column. All padding and gutters here are 16. Rectangles are x, y, width, height from the upper left.

| Surface | Root rectangle | Reading order |
|---|---|---|
| SuiteHeader | 0, 0, 960, 56 | SOUSAPLUG 02 PHANTOM TRANSIENT · stereo · Display · bypass |
| Shape and timing | 16, 72, 224, 512 | Shape, Smear, Focus |
| Transient | 256, 72, 480, 248 | Mid waveforms, Peak Δ and active Smear |
| Dispersion | 256, 336, 480, 248 | Mid kernel, delay and magnitude |
| Levels | 752, 72, 192, 512 | Input and output stereo peaks, RMS, Output |

Use one entry at `plugins/phantom_transient/ui/phantom.yui`. Follow [IGNITION’s import](../plugins/ignition/ui/ignition.yui) exactly. The following is the header inside the root Column after the document-level import.

```yui
import "../../../libs/sousa_ui/yui/controls.yui";

Column {
    SuiteHeader {
        id: header; preferredHeight: headerHeight;
        serial: "02"; product: "PHANTOM TRANSIENT"; tint: palette.phantomTransient;
        leftMode: "Linked"; rightMode: "M/S Wide";
        mode <=> params.stereo; bypass <=> params.bypass;
    }
    // Body Row here
}
```

[Controls](../libs/sousa_ui/yui/controls.yui) import [tokens](../libs/sousa_ui/yui/tokens.yui). Include both resources with relative paths intact for disk and embedded loading. Use `SousaplugDark`, `palette.background`, class `panel`, square `palette.plot` wells and `Caption`. Use `palette.phantomTransient` (#78d9ff) for index, selection, dial arcs, wet trace and delay. Retain suite action, warning and focus colors. Use suite typeCaption for ticks and keys, typeLabel for names, typeValue for aligned figures and typeDisplay for Peak Δ. No added fonts or assets.

### Panel-local geometry

- **Header** keeps the shared stereo segments (384,12,192,32), Display (712,12,96,32) and Active/Bypassed (824,12,120,32). Keep the full product name in its 220-wide slot. Check both platform fonts for clipping.
- **Shape and timing** — Shape label (16,16,88,32), shared Choice menu button (112,16,96,32). Use “Grain” in the narrow field for index 3. Always show “Littlewood Grain · Lo-fi” below when selected. Use two centered caption lines (16,56,192,40) for mode and explanation. Fall “Highs first / Lows arrive last”, Rise “Lows first / Highs arrive last”, Scatter “Near-flat / Irregular delay”, Littlewood “Littlewood Grain · Lo-fi / Colored · snapped length”. Use full menu and accessible names below.
- Smear `DialCell` (16,104,192,192), diameter 112, dialTop 36, valueTop 156. Focus (16,312,192,152), diameter 72, dialTop 36, valueTop 116. Both use valueWidth 128. At (16,472,192,24) show “Shared delay below Focus” or “Focus only in Fall / Rise”. Keep Focus visible but disable its dial and field for Scatter and Grain, retain automation and return displaced focus to Shape.
- **Levels** — IN and OUT headings at x=16,96, y=12, each 80 × 20. Place two shared `StereoMeter` drawings at the same x, y=36, 80 × 159. Center “RMS · dBFS” (16,204,160,16) over two 80 × 24 numeric cells at y=224. Divider at y=264. Output `DialCell` (16,280,160,192), diameter 112, dialTop 36, valueTop 156, valueWidth 128. “Post dispersion” (16,476,160,20).
- **Transient** — title “TRANSIENT · MID” (16,12,152,20), keyed “Dry / Out pre-gain” (168,12,184,20), status (352,12,112,20). Plot (48,40,416,120), amplitude labels in left gutter, time labels y=164..180. Bottom cells (16,188,248,44) and (272,188,192,44) pair “Peak Δ” with signed dB and “Smear” with active ms. Keep figures right aligned.
- **Dispersion** — “DISPERSION · MID” (16,12,160,20), measured shape and stereo (176,12,288,20). Left solid key “Delay · ms” and right dotted key “Magnitude · dB” each 224 × 20 at x=16,240, y=32. Plot (56,60,368,112) with 48-wide outer tick gutters, frequency labels y=176..192. Footer (16,196,448,36) has two caption lines for reference/status and measured extrema with tap count. Keep axes and text outside the trace clip.

## Host bindings

Register YUP `AudioParameterBindingProvider` as `params` with editor listening, and a read-only `telemetry` model before loading the document. Every host value is numeric in [parameter units](../plugins/phantom_transient/dsp/phantom_params.h). Use the shared header alias for the toggle conversion. Model fixtures must supply numeric `"bypass": 0` or `1`.

| HostID | Two-way path | Legal values and default | Widget |
|---|---|---|---|
| 1 | `params.shape` | 0 Fall (default), 1 Rise, 2 Scatter, 3 Littlewood | Choice with checked MenuItems writing indices. Label 3 “Littlewood Grain · Colored / Lo-fi” in menu and accessibility, retain host string Littlewood |
| 2 | `params.smear_ms` | 1.0–40.0, default 5.0, center 6.3246 | Smear amount, logarithmic, `%.1f ms` |
| 3 | `params.focus_hz` | 20–1000, default 80, center 141.42 | Focus amount, logarithmic, `%.0f Hz` |
| 4 | `params.stereo` | 0 Linked (default), 1 M/S Wide | SuiteHeader.mode |
| 5 | `params.output_db` | −24.0…+12.0, default 0.0 | Output amount, linear bipolar, zero at 2/3, `%+.1f dB`, DSP smoothing 20 ms |
| 6 | `params.bypass` | 0 Active (default), 1 Bypassed | SuiteHeader.bypass, host bypass |

Set each DialCell’s low, high, reset, display and tint explicitly. Bind `amount <=> params.smear_ms` etc. Dials are continuous, choices and bypass step by one. Keep full precision through edits. The worker quantizes Smear to 1/24 octave and Focus to 1/12 octave. Grain also snaps to bank lengths. Keep requested values under dials and report actual duration independently. Never write a snapped value back.

Tab through stereo, Display, bypass, Shape, Smear, Focus and Output, dial then field. Use shared 160-unit drag, Shift fine, focused wheel, arrows, Home or face double-click reset, Enter or field double-click edit, Enter commit and Escape cancel. Reject invalid entries and expose range help. Give each edit one host gesture, with no echo from automation. Keep 32-unit minimum targets, visible focus and named states. Plots are read-only, with accessible text summaries on demand.

## Measurement model

These are the proposed editor model names for [T-009](../coordination/tasks/T-009-phantom-processor.md). Each name in the tables is a property of `telemetry`. Preserve the raw names in fixtures. Array sizes below are lengths. The editor owns history, validity and presentation caches.

| [PhantomTelemetryFrame](../plugins/phantom_transient/dsp/phantom_telemetry.h) property | Consumption |
|---|---|
| `sequence`, `sampleRate` | Unsigned frame counter and Hz. Track continuity modulo 2³². Use a separate initial invalid state, e.g. model sequence −1 |
| `kernelGeneration`, `fade` | Incoming kernel ID and progress 0…1. Show “Fade 42%” while below 1, then “Live” |
| `shape`, `stereo`, `bypassed` | Actual kernel indices and bypass target 0/1. Label response from these indices. Bypass takes status priority |
| `smearMs` | Active kernel length to 0.1 ms, including tap limits and snapping |
| `inMin[32]`, `inMax[32]` | Dry mid extrema, eight consecutive samples per pair |
| `outMin[32]`, `outMax[32]` | Aligned output mid extrema after bypass blend, before Output gain |
| `peakReductionDb` | Signed gain-compensated 50 ms sliding peak ratio, one decimal. Positive means reduction, negative means growth. Use supplied value including silence zero |
| `inputPeak`, `outputPeak` | Linear maximum across channels, output post-gain. Feed respective framePeak readouts after peak aggregation |
| `inputRms`, `outputRms` | Linear stereo RMS, output post-gain. Convert with 20 log10, zero reads −∞ |
| `reserved` | Padding only, omit from model |

| Additional property | Source and consumption |
|---|---|
| `inputPeakL`, `inputPeakR`, `outputPeakL`, `outputPeakR` | Separate [MeteringSnapshot](../libs/sousa_params/include/sousa_params/telemetry.h) atomics, linear leftPeak/rightPeak pairs. Never duplicate a combined peak into L/R |
| `freqHz[48]`, `groupDelayMs[48]`, `magDb[48]` | [KernelResponse](../plugins/phantom_transient/dsp/phantom_kernels.h) frequency, signed group delay and magnitude. The C++ field is `magDb`. Map any fixture spelling `magnitudeDb` once at the adapter |
| `rippleMinDb`, `rippleMaxDb` | Dense-grid signed extrema, DC through Nyquist. Show both to three decimals |
| `taps`, `diracPeakDb` | Footer N and accessible detail “Impulse peak” in signed dB. Keep this static value separate from live Peak Δ |

### Transient scope

Drain the 64-slot lock-free ring on the message thread at 60 Hz independently of presentation. Consume every available 256-sample frame in order, bounded to 64 per tick. At 48 kHz one frame spans only 5.33 ms. Save all 32 buckets per frame in an editor circular buffer covering **100 ms** (capacity ceil(sampleRate × 0.1 / 8), allocated on rate change). Expose the newest raw frame to YUI and pass the accumulated geometry to a local plot layer behind the YUI labels. A last-frame-only binding would lose attacks.

- Newest bucket at right. Label −100, −75, −50, −25 and 0 ms. Assign by sample age to 416 logical columns. Merge each signal’s lowest minimum and highest maximum per column. Leave unfilled history blank. Never realign peaks or normalize the two signals separately.
- Use common fixed ±1 amplitude with zero centered, y = 100 − 60 × amplitude. Clip to the well with small edge triangles for excursions. Draw a muted `textMuted` dry envelope with broken outline first, then solid ice-cyan output spans and continuous fine edges. Keep dry edges visible at coincidence using a slightly wider dashed contour. Zero-width spans get one physical pixel. Only join adjacent valid columns. M/S Wide changes side processing, so a side-only hit can light the meters with a silent mid scope.
- Retain interval maxima across drain ticks until presentation. Apply suite stereo ballistics (−60…+6 dBFS, immediate attack, 24 dB/s decay, 600 ms hold, OVR at ≥1). Supply ballistics in the adapter and layer hold marks and held OVR over shared drawings where needed. Use latest RMS and Peak Δ. Explain “Positive = less peak, before Output gain” on focus or hover.
- Clear history on sequence discontinuity, rate change or reopen. With no valid frame for 250 ms, clear live marks and use “No data” and dashes. Preserve independently valid host meters and a still-matching static response. Reject nonfinite values and invalid lengths. Silence has a zero trace. During bypass retain edits and valid readings, mute trace emphasis and label the response “Kernel preview”. Bypass ramps over 30 ms independently of kernel fade.

### Dispersion and magnitude

The [engine](../plugins/phantom_transient/dsp/phantom_engine.h) analyzes the **mid kernel**. Linked shares it across channels. M/S Wide has a separate side kernel with no supplied response. Show one mid response in both modes.

1. On first valid frame, rate/reset change or new generation, request a coherent copy of the worker’s published response tagged for that generation and rate. T-009 must associate the published design with the generation actually accepted by the engine. The struct alone carries no ID. Discard mismatches, show “Updating” with empty curves and retry on subsequent ticks. Coalesce to the newest generation. Never read mutable audio state, run FFTs in paint or infer the kernel from knob positions.
2. Swap both paths and metadata together. During the 30 ms equal-gain fade label the matched curve “Target” in the footer. It describes the incoming kernel. Preserve the previous measured labels while a requested design is still waiting for DSP acceptance. No interpolated response or simulated progress.
3. Use x = 56 + 368 × log(f/20) / log(Nyquist/20). Label 20 Hz, 100, 1k, 10k and Nyquist in kHz, omitting colliding interior labels. Connect the 48 increasing positive frequency samples with straight segments. Draw delay as a 2-unit cyan stroke. Left scale spans floor(min(0, minimum delay)) through ceil(max(1, smearMs, maximum delay)) ms. Label endpoints and zero where distinct. Preserve negative delays.
4. Overlay a 1-unit dotted `textMuted` magnitude curve with a continuous 0 dB reference. Right scale is symmetric ±R dB. Choose the smallest of 0.02, 0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 20, 40, … covering both absolute dense extrema, doubling beyond 40. Start Grain at ±10 dB minimum. Label ±R and 0. Recompute scales only with a matched response.
5. For Fall/Rise/Scatter mark **±0.01 dB** with faint dashed guides where resolvable. Always give the reference in text. Show “Within ±0.01 dB” only if both unrounded extrema fit, otherwise “Outside ±0.01 dB”. For Grain replace guides and verdict with “Littlewood Grain · Colored / Lo-fi” and peak-to-peak ripple (max − min). Second line example format is “Min −0.003 dB   Max +0.003 dB   N 256”. Use actual data.

The [T-007 measurements](../coordination/handoffs/T-007-phantom-transient-dsp-report.md) at 256 taps and 48 kHz give 0.006 dB peak-to-peak for Fall/Rise, 0.60 for Scatter and 12.8 for Littlewood. ADR-008’s flatness target cannot be assumed for every shape or length. The 48 plotted bins can also miss extrema. The dense readout keeps that distinction visible.

## Rendering and acceptance

Cache grids, text furniture and both static response paths. Invalidate for model changes affecting that layer, resize, theme or DPI change. Snap straight edges to physical pixels. Batch waveform geometry into two envelope paths with at most 416 min/max pairs each. Clip and repaint dirty regions only. Suspend rendering while hidden and discard stale backlog on resume.

Allow **one** optional offline-compiled GLSL 450 fragment shader via YUP SHADERS (.ysl), clipped to the 416 × 120 scope. Draw a subtle cyan halo behind the crisp output vector using a single sample of a cached normalized output coverage mask per fragment and a smooth opacity falloff baked into the mask’s wider stroke. Cap alpha at 0.12. No per-bin fragment loop, blur chain, readback, compute, depth or full-window pass. If mask binding or shader compilation/loading fails, skip the halo. All information survives on the Metal and D3D11 raster vector path.

| Display preferences | Visualization ceiling | Behavior |
|---|---|---|
| Normal | 60 Hz | Live vectors and optional halo |
| Reduced motion | 10 Hz | Honor OS preference where available. No transitions, flashing, persistence effects or animated fade bar. Retain sampled time history and textual state |
| Reduced GPU | 30 Hz | Solid vector rendering, no shader or glow. Preserve dash distinctions |
| Both | 10 Hz | Apply both restrictions |

Keep header preferences independent and outside automation. Preserve responsive edits, ring draining, peak holds and overload events in all modes.

**Implementation checks for Windows and macOS**

- Verify and strict-lint the assembled entry and imports through authorized recipes with T-009’s real `phantom.models.json`. Inspect embedded and disk renders. Exercise all indices, defaults, extrema, keyboard entry, automation, focus changes and numeric bypass in both directions.
- Render an impulse across a frame boundary, silence, missing frames, side-only audio, unequal L/R, gain changes and overload. Check pre-gain scope stability versus post-gain meters. Test rapid generation changes, late response delivery, Grain snapping, short kernels, both flatness verdicts and a sample-rate switch.
- Check minimum/default and 2× at Windows 100/125/150/200% and Mac 1×/2×, mixed-monitor moves, grayscale, text contrast ≥4.5:1 and essential strokes ≥3:1. Verify AUv2 and VST3 resize/reopen, bypass, each preference combination and shader failure.
- Profile 60 seconds of busy audio at default and high DPI on base Apple Silicon Metal and integrated Windows D3D11 raster. Record device, frame percentiles, missed presents and idle redraws. Target normal p95 ≤16.67 ms with no sustained misses. Drop the halo first if over budget.

# Task T-008: PHANTOM TRANSIENT Visual & YUI Architecture Spec (Phase 6 — Plugin #2)

- **Task ID:** `T-008`
- **Owner:** Codex macOS (GUI Architecture & Creative Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `gui-mac/T-008-phantom-ui-spec` (`wt-gui-mac`)
- **Allowed Paths:** `docs/PHANTOM_TRANSIENT_UI_SPEC.md`

## Context
**01 IGNITION** is complete and validated in Ableton Live 12. Now we design **02 PHANTOM TRANSIENT** using the same suite design system (`docs/GUI_DESIGN_SYSTEM.md`, `libs/sousa_ui/yui/tokens.yui`, `libs/sousa_ui/yui/controls.yui`), with its reserved product accent `palette.phantomTransient` (`#78d9ff` — electric ice-cyan).

Locked contract (ADR-008, `plugins/phantom_transient/dsp/phantom_params.h`, `phantom_telemetry.h`):
- **6 Parameters (`HostID 1–6`):**
  1. `shape` (`Fall`, `Rise`, `Scatter`, `Littlewood` — label `Littlewood` clearly as colored/lo-fi character mode vs. the flat Fall/Rise/Scatter shapes!)
  2. `smear_ms` (`1.0 – 40.0 ms`, default `5.0 ms`, log skew centre `6.3246 ms`)
  3. `focus_hz` (`20 – 1000 Hz`, default `80 Hz`, log skew centre `141.42 Hz`)
  4. `stereo` (`Linked`, `M/S Wide`)
  5. `output_db` (`-24.0 – +12.0 dB`, default `0.0 dB`)
  6. `bypass` (`0`/`1`, host bypass)
- **Telemetry (`PhantomTelemetryFrame` + static `KernelResponse`):**
  - Live dual-waveform min/max buckets (`inMin[32]`, `inMax[32]`, `outMin[32]`, `outMax[32]`) showing input transient vs. dispersed output waveform.
  - `peakReductionDb`, `inputPeak`, `outputPeak`, `inputRms`, `outputRms`, `smearMs`, `fade` (0..1 crossfade indicator), `kernelGeneration`, plus static kernel analysis curves (`groupDelayMs[]` and `magnitudeDb[]` across frequency bins) refreshed when `kernelGeneration` changes.

## Goals & Acceptance Criteria
1. **Author `docs/PHANTOM_TRANSIENT_UI_SPEC.md`** ready for Codex Windows to implement directly:
   - Exact layout geometry (matching suite proportions, e.g. `960 × 560` or `960 × 600`, reusing `libs/sousa_ui/yui/controls.yui` `Dial`, `Meter`, `Choice`, `Header` grammar).
   - Dual-panel or split scientific display:
     - **Transient Waveform Scope:** Dry input transient ghost vs. dispersed output waveform in `#78d9ff`, plus live `Peak Δ dB` and `Smear ms` readouts.
     - **Phase Dispersion / Magnitude Curve:** Group-delay vs. frequency curve (and subtle magnitude flatness overlay showing `±0.01 dB` flatness in Fall/Rise/Scatter vs. colored ripple in Littlewood Grain!).
   - One bounded GLSL fragment shader (or crisp vector + subtle shader glow) respecting D3D11 raster-tier, integrated GPU 60 fps, and independent reduced-motion / reduced-GPU modes.
   - Complete binding table mapping all 6 `params.*` and all `telemetry.*` properties (including `bypass` as numeric `0`/`1`, matching YUP's `AudioParameterBindingProvider`).
2. Commit cleanly on branch `gui-mac/T-008-phantom-ui-spec`.

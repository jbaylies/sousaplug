# Task T-003: Suite-Wide GUI Design System & IGNITION Visual Architecture (Phase 4)

- **Task ID:** `T-003`
- **Owner:** Codex macOS (GUI Architecture & Creative Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `gui-mac/phase4-design-system` (`wt-gui-mac`)
- **Allowed Paths:** `docs/GUI_DESIGN_SYSTEM.md`, `docs/IGNITION_UI_SPEC.md`, `libs/sousa_ui/yui/`

## Context
Phase 3 (`T-001`) validated IGNITION's math and locked its **16-parameter contract** and **520-byte `IgnitionTelemetryFrame`** (ADR-006):
- **Modes:** `Single` (independent stereo voices) and `Chord` (24-voice mono-sum bank with stereo panning).
- **Primary Controls:** `Mode`, `Frequency` (20–16k Hz, Single), `Ignite Threshold` (−60 to 0 dBFS), `Hysteresis` (0–100%), `Bloom` ($\mu \in [0.005, 0.2]$), `Quench` (0–100%, saddle-node marker at 50%), `Color` (0–100% post-core waveshaper), `Output`, `Mix`, `Bypass`, plus Chord controls (`Voices` 1–24, `Chord Source`, `Root`, `Scale`, `Base Octave`, `Spread`).
- **Live Telemetry (188 Hz, drained at 60 fps):** `rho` ($r_1$ inner threshold ring), outer $r_2 = 1$ ring, `quench` + `quenchSaddleNode`, `traceX[32]` / `traceY[32]` (focus voice phase-space trajectory), `voiceRadius[24]` / `voiceFreqHz[24]` / `voiceState[24]`, and 24-bit `latchedMask` / `ignitionEventMask` / `releaseEventMask` for one-shot ignition/release flashes.

## Goals & Acceptance Criteria
1. **Expand `docs/GUI_DESIGN_SYSTEM.md`** into a cohesive, actionable suite-wide spec for all 9 Sousaplug plugins:
   - Aesthetic: precision scientific instrumentation + interactive mathematical visualization + high-end industrial design.
   - Color system & YUI `palette` roles (dark-first scientific lab palette + per-plugin accent strategy), typography scale, spacing/radius tokens, custom control grammar (rotary knobs, segmented switches, meters, value readouts, bypass/header bar).
   - GPU & cross-platform constraints: YUP Metal (macOS Retina) + D3D11 raster-tier (Windows), 60 fps on base Apple Silicon & integrated GPUs, reduced-motion / reduced-GPU fallback mode, resizable editor guidelines.
   - Exact YUI syntax conventions (e.g., `tokens { property name: type = value; }`, `yup_add_yui_resources` with `.ysl` shader bundling).
2. **Author `docs/IGNITION_UI_SPEC.md`** for Codex Windows to implement in Phase 4b/5:
   - Exact layout geometry (default logical size e.g. `920×580`, aspect ratio, control groupings for Single vs. Chord modes).
   - Detailed visual spec for the **Phase-Space Trajectory & Resonance Threshold Canvas** (GLSL fragment shader + vector overlay): glowing $r_1$ threshold ring, $r_2$ locked orbit ring, live `(x, y)` trajectory trail, saddle-node quench deformation, and 24-voice Chord Lattice overlay when in Chord mode.
   - Complete binding map from all 16 parameters + telemetry fields to YUI model paths (`params.*`, `telemetry.*`).
3. **Update `libs/sousa_ui/yui/tokens.yui`** with the finalized suite tokens and dark scientific palette (valid YUI syntax, ready for `yup_yui_tool verify` on Windows).

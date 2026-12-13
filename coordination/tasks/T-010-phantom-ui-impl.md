# Task T-010: PHANTOM TRANSIENT `.yui` + GLSL UI Implementation & Headless Renders (Phase 6 — Plugin #2)

- **Task ID:** `T-010`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-010-phantom-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/phantom_transient/ui/`, `coordination/handoffs/T-010-phantom-ui-report.md` *(keep `libs/sousa_ui/yui/` unchanged unless a minor non-breaking addition is genuinely needed)*

## Context
- **01 IGNITION** is complete, validated, and live in Ableton Live 12 (the user loved how it looks and feels!).
- For **02 PHANTOM TRANSIENT**, `T-008` (`docs/PHANTOM_TRANSIENT_UI_SPEC.md`) and `T-009` (`PhantomTransientProcessor`, `PhantomTransientEditor`, `PhantomTelemetryModel`, `plugins/phantom_transient/ui/phantom.models.json`, `plugins/phantom_transient/ui/phantom_grain.models.json`) are both merged on `main`.
- `plugins/phantom_transient/CMakeLists.txt` embeds `plugins/phantom_transient/ui/phantom.yui` (importing `"../../../libs/sousa_ui/yui/controls.yui"`) and any `*.frag` under `plugins/phantom_transient/ui/` (excluding `previews/`).

## Goals & Acceptance Criteria
1. **Author `plugins/phantom_transient/ui/phantom.yui`** (960 × 600, using `palette.phantomTransient` `#78d9ff` and shared `controls.yui` grammar):
   - Bind all 6 `params.*` (`shape`, `smear_ms`, `focus_hz`, `stereo`, `output_db`, `bypass` as numeric `0`/`1`) and the real `telemetry.*` fields from `phantom.models.json` & `phantom_grain.models.json` (`scopeInMin/Max`, `scopeOutMin/Max`, `kernelFreqHz`, `kernelMagDb`, `kernelGroupDelayMs`, `peakReductionDb`, `smearMs`, `kernelRippleDb`, etc.).
   - Label shape 3 clearly as **"Littlewood Grain"** (with visible colored-character cue vs. ultraflat Fall/Rise/Scatter).
   - Clamp Littlewood group delay visually to `[0, kernelTaps / sampleRate * 1000]` ms (per T-009 report).
   - Optional bounded GLSL 450 fragment shader (`plugins/phantom_transient/ui/shaders/*.frag`) with clean vector fallback and independent reduced-motion / reduced-GPU display toggles.
2. **Mandatory Headless Verification & Visual Renders (`yup_yui_tool.exe`):**
   - Run `C:\Users\jbayl\Music\sousaplug\yup\cmake\tools\yui_tool\build\yup_yui_tool.exe verify` and `lint --strict` on `plugins/phantom_transient/ui/phantom.yui` (using `phantom.models.json` and `phantom_grain.models.json`) — **0 errors, 0 warnings**.
   - Run `inspect --size 960x600` on both fixtures — **0 layout warnings**.
   - Render headless PNG previews into `plugins/phantom_transient/ui/previews/`:
     - `phantom_default.png` (`960x600`, `--scale 1`, using `phantom.models.json`)
     - `phantom_grain.png` (`960x600`, `--scale 1`, using `phantom_grain.models.json`)
3. **Deliverable:** Write a concise handoff report in `coordination/handoffs/T-010-phantom-ui-report.md` and commit cleanly on branch `gui-win/T-010-phantom-ui` (no push needed—I'll pull/merge and build `PHANTOM TRANSIENT.vst3`).

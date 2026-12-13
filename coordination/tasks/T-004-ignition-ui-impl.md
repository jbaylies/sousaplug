# Task T-004: Shared YUI Controls & IGNITION Phase-Space UI Implementation (Phase 4b)

- **Task ID:** `T-004`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-004-ignition-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `libs/sousa_ui/`, `plugins/ignition/ui/`, `coordination/handoffs/T-004-ignition-ui-report.md`

## Context
Codex macOS completed `docs/GUI_DESIGN_SYSTEM.md`, `docs/IGNITION_UI_SPEC.md`, and `libs/sousa_ui/yui/tokens.yui` (verified clean by `yup_yui_tool.exe verify`), and Claude Opus generated a real 24-voice telemetry fixture at `plugins/ignition/ui/ignition.models.json`.

## Goals & Acceptance Criteria
1. **Shared Suite Controls (`libs/sousa_ui/yui/`):** Implement reusable `.yui` components & styles per `docs/GUI_DESIGN_SYSTEM.md` (e.g. `controls.yui`: precision rotary knob, segmented selector, header/bypass bar, level meter, value readout) importing `tokens.yui`.
2. **IGNITION Interface (`plugins/ignition/ui/`):**
   - Author `plugins/ignition/ui/ignition.yui` implementing the full `960 × 600` layout from `docs/IGNITION_UI_SPEC.md` with all 16 parameter bindings (`params.*`) and 20 telemetry bindings (`telemetry.*`), stationary controls across Single/Chord modes, and independent reduced-motion / reduced-GPU visual toggles.
   - Author the bounded GLSL 450 fragment shader (`plugins/ignition/ui/shaders/phase_space.frag`) for the glowing phase-space aura, $r_1$/$r_2$ rings, and Quench deformation, plus calibrated vector reference overlays.
   - Keep `plugins/ignition/ui/ignition.models.json` valid (and optionally add additional scene model fixtures like `ignition_single.models.json` if helpful).
3. **Mandatory Headless Verification & Visual Renders (`yup_yui_tool.exe`):**
   - Run `C:\Users\jbayl\Music\sousaplug\yup\cmake\tools\yui_tool\build\yup_yui_tool.exe verify` and `lint --strict` on `libs/sousa_ui/yui/tokens.yui`, `libs/sousa_ui/yui/controls.yui`, and `plugins/ignition/ui/ignition.yui` — **0 errors, 0 warnings**.
   - Run `inspect` on `plugins/ignition/ui/ignition.yui` (`--size 960x600 --models plugins/ignition/ui/ignition.models.json`) — **0 zero-size or out-of-bounds warnings**.
   - Render headless PNG previews into `plugins/ignition/ui/previews/` (`ignition_chord.png` at `960x600`, plus `ignition_single.png` if a single-mode models fixture is added) so Antigravity Neon and the user can visually inspect the UI.
4. **Deliverable:** Write a concise handoff report in `coordination/handoffs/T-004-ignition-ui-report.md` and commit cleanly on branch `gui-win/T-004-ignition-ui`.

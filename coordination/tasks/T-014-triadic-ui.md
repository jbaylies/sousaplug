# Task T-014: 04 TRIADIC PHANTASM `.yui` UI Implementation & Headless Renders

- **Task ID:** `T-014`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-014-triadic-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/triadic_phantasm/ui/`, `coordination/handoffs/T-014-triadic-ui-report.md`

## Context
**03 DIMENSIONAL SHATTER** is built, passing 6/6 CTest + `pluginval` strictness-5, and installed! Now we build the UI for **04 TRIADIC PHANTASM** (reserved accent `palette.triadicPhantasm` `#f2a1de` — spectral magenta-rose).

Claude Opus completed `T-013` (`coordination/handoffs/T-013-triadic-phantasm-report.md`) with 99/99 functional + 6/6 CPU checks, exact 9-parameter & 45-field telemetry tables, suggested display elements (§7), and two real-engine fixtures (`triadic.models.json` Self-Exciter & `triadic_sidechain.models.json` Cross-Synthesis).

## Goals & Acceptance Criteria
1. **Author `plugins/triadic_phantasm/ui/triadic.yui`** (960 × 600, importing `"../../../libs/sousa_ui/yui/controls.yui"`, using `palette.triadicPhantasm` `#f2a1de`):
   - Bind all 9 `params.*` (numeric `bypass: 0/1`) and all 45 `telemetry.*` fields from `triadic.models.json` & `triadic_sidechain.models.json`.
   - Centerpiece **Triadic Harmonic & Slope-Ratio Visualizer**: interactive partial/spectral spectrum & triad-resonance readout, slope ratios `(α₁ : α₂ : α₃)` indicator, odd/even `Resonance` balance, sidechain status badge (`Self` / `Sidechain Live` / `SC Fallback`), and stereo `IN`/`OUT` meters.
   - Support independent `Display` reduced-motion / reduced-GPU modes.
2. **Mandatory Headless Verification & Renders (`yup_yui_tool.exe`):**
   - `verify`, `lint --strict`, and `inspect --size 960x600` against BOTH `triadic.models.json` and `triadic_sidechain.models.json` (**0 errors, 0 warnings, 0 layout warnings**).
   - Render 960×600 (`--scale 1`) previews into `plugins/triadic_phantasm/ui/previews/triadic_self.png` and `plugins/triadic_phantasm/ui/previews/triadic_sidechain.png` (and verify 2×).
3. Commit cleanly on `gui-win/T-014-triadic-ui` with a concise handoff report in `coordination/handoffs/T-014-triadic-ui-report.md`.

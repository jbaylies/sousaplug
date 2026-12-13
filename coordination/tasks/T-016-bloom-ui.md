# Task T-016: 05 BLOOM MATRIX `.yui` UI Implementation & Headless Renders

- **Task ID:** `T-016`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-016-bloom-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/bloom_matrix/ui/`, `coordination/handoffs/T-016-bloom-ui-report.md`

## Context
**04 TRIADIC PHANTASM** is built, passing 7/7 CTest + `pluginval` strictness-5, and installed! Now we build the UI for **05 BLOOM MATRIX** (reserved accent `palette.bloomMatrix` `#70e0ae` — bioluminescent seafoam emerald).

Claude Opus completed `T-015` (`coordination/handoffs/T-015-bloom-matrix-report.md`) with 216/216 DSP checks PASS, 0.57% M4 CPU, exact 10-parameter & 39-field telemetry tables, UI design notes (§8), and two real-engine fixtures (`bloom.models.json` at Bloom 100% on the crest & `bloom_tight.models.json` at Bloom 0% hall).

## Goals & Acceptance Criteria
1. **Author `plugins/bloom_matrix/ui/bloom.yui`** (960 × 600, importing `"../../../libs/sousa_ui/yui/controls.yui"`, using `palette.bloomMatrix` `#70e0ae`):
   - Bind all 10 `params.*` (numeric `bypass: 0/1`, bind with `params.bypass >= 0.5`) and all relevant `telemetry.*` fields from `bloom.models.json` & `bloom_tight.models.json`.
   - **Hero Visual A — Bloom Envelope Canvas:** Plot `bloomCurve` along `curveMs` (0–1200 ms) with a clear crest marker at `crestMs` and `swellDepthDb` readout, underlaid with live scrolling `wetHistory`. At Bloom 0% it shows a classic decaying hall; at Bloom 100% it rises to a lush forward-time crest!
   - **Hero Visual B — C32(1,4) Ramanujan Core & Dual Swell Rings:** Draw the 32 core nodes on a circle (`2πi/32`) with the ±1 ring and ±4 chord edges from `coreNeighbours` (8-point star geometry), lit by `coreEnergy[i]`, surrounded by the two 8-node swell rings (`swellEnergy[0..7]` and `[8..15]`) pulsing with `swellShare` ("inhale" indicator).
   - **Controls & Readouts:** Full 10-parameter deck (`Bloom`, `Swell` with `swellCrestMs` readout + "limited by Decay" indicator when `swellCrestMs < swellMs - 2`, `Decay`, `Damping`, `Pre-Delay`, `Low Cut`, `Width`, `Mix`, `Output`, `Bypass`), compact math strip (`w(A)`, `‖A‖`, `non-normal gain`, `loop margin`, `guarantee`), stereo `IN`/`OUT` meters, and independent `Display` reduced-motion / reduced-GPU modes.
2. **Mandatory Headless Verification & Renders (`yup_yui_tool.exe`):**
   - `verify`, `lint --strict`, and `inspect --size 960x600` against BOTH `bloom.models.json` and `bloom_tight.models.json` (**0 errors, 0 warnings, 0 layout warnings**).
   - Render 960×600 (`--scale 1`) previews into `plugins/bloom_matrix/ui/previews/bloom_crest.png` and `plugins/bloom_matrix/ui/previews/bloom_tight.png` (and verify `--scale 2`).
3. Commit cleanly on `gui-win/T-016-bloom-ui` with a concise handoff report in `coordination/handoffs/T-016-bloom-ui-report.md`.

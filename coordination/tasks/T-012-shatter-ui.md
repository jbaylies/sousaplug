# Task T-012: 03 DIMENSIONAL SHATTER `.yui` UI Implementation & Headless Renders

- **Task ID:** `T-012`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-012-shatter-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/dimensional_shatter/ui/`, `coordination/handoffs/T-012-shatter-ui-report.md`

## Context
Claude Opus completed `T-011` (`coordination/handoffs/T-011-dimensional-shatter-report.md`) with 61/61 passing checks, exact parameter & 35-field telemetry tables, precomputed 2D/3D node layout arrays (so `shatter.yui` needs no index math!), and two real-engine fixtures (`shatter.models.json` at `2.00D` localized crystal state, `shatter_3d.models.json` at `3.00D` delocalized hall state).

## Goals & Acceptance Criteria
1. **Author `plugins/dimensional_shatter/ui/shatter.yui`** (960 × 600, importing `"../../../libs/sousa_ui/yui/controls.yui"`, using reserved accent `palette.dimensionalShatter` `#a8a1ff` — crystalline violet):
   - Follow `docs/GUI_DESIGN_SYSTEM.md` and the suite visual grammar from `ignition.yui` and `phantom.yui`.
   - Bind all 9 `params.*` (numeric `bypass: 0/1`) and live `telemetry.*` fields from `shatter.models.json` & `shatter_3d.models.json`.
   - Centerpiece **2D→3D Anderson Lattice Visualizer**: draws the 144 nodes morphing smoothly from a flat 12×12 2D crystal plate (`Dimension = 2.00`) into an isometric 6×6×4 3D folded volume (`Dimension = 3.00`) using the precomputed node coordinate arrays, glowing by per-node energy, with live `Dimension`, `Spatial Spread / Localization`, `RT60`, and stereo `IN`/`OUT` meters.
   - Support independent `Display` reduced-motion / reduced-GPU modes.
2. **Mandatory Headless Verification & Renders (`yup_yui_tool.exe`):**
   - `verify`, `lint --strict`, and `inspect --size 960x600` on `plugins/dimensional_shatter/ui/shatter.yui` against BOTH `shatter.models.json` and `shatter_3d.models.json` (**0 errors, 0 warnings, 0 layout warnings**).
   - Render 960×600 (`--scale 1`) previews into `plugins/dimensional_shatter/ui/previews/shatter_2d.png` and `plugins/dimensional_shatter/ui/previews/shatter_3d.png` (and verify 2×).
3. Commit cleanly on `gui-win/T-012-shatter-ui` with a concise handoff report in `coordination/handoffs/T-012-shatter-ui-report.md`.

# Task T-022: 08 VORTEX SHEET `.yui` UI Implementation & Headless Renders

- **Task ID:** `T-022`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-022-vortex-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/vortex_sheet/ui/`, `coordination/handoffs/T-022-vortex-ui-report.md`

## Context
**07 VELVET TORUS** is built, passing 10/10 CTest + `pluginval` strictness-5, and installed! Now we build the UI for **08 VORTEX SHEET** (reserved accent `palette.vortexSheet` `#59ded7` — electric cyan-teal).

Claude Opus completed `T-021` (`coordination/handoffs/T-021-vortex-sheet-report.md`) with 87/87 checks PASS, 0.90% M4 CPU, exact 11-parameter & telemetry tables (§5–§6), UI design notes (§8), and two real-engine fixtures (`vortex.models.json` hot sheet with 2 vortices + 2 antivortices, 1 free, clamp active on all 6 pickups & `vortex_cold.models.json` aligned cold field).

## Goals & Acceptance Criteria
1. **Author `plugins/vortex_sheet/ui/vortex.yui`** (960 × 600, importing `"../../../libs/sousa_ui/yui/controls.yui"`, using `palette.vortexSheet` `#59ded7`):
   - Bind all 11 `params.*` (numeric `bypass: 0/1`, bind with `params.bypass >= 0.5`) and all relevant `telemetry.*` fields from both fixtures.
   - **Hero Visual A — 10×10 Planar XY Rotor Sheet & Vortex Plaquettes (left-center):**
     - Draw 100 site arrows from `field[100]` (opacity/length scaled by `coherence[100]`) plus subtle thermal-jitter hairline at `theta[100]`, and top-row `spin` drive indicator.
     - Draw plaquette winding markers where `vortex[81] ≠ 0`: `+1` cyan (`#59ded7`) CCW swirl, `-1` warm coral (`#ff7a6b`) CW swirl, outer halo ring when `vortexFree[p] = 1`.
     - Overlay the 6 stereo pickup rings at `pickupX/Y[6]` (3 left, 3 right): ring radius = `pickupHorizon[k]` (live Lipschitz horizon), two-sided Hilbert needle at `pickupAngle[k]` with 6 tap ticks per side, amber clamp tint + dashed full `horizonMax` ring when `pickupClamp[k] < 1`, and rip flash when `ripsNow > 0`.
   - **Hero Visual B — Heat / BKT Control & Telemetry Strip (right):**
     - Prominent `Heat` readout in `T/Tc` (`tOverTc`) with a `BKT` marker at 50% (`1.00 Tc`), `densityHistory[64]` mini-plot, `vortices` / `antivortices` / `freeVortices` counters, `bondOrder` / `magnetisation` bars, `wetCorrelation` stereo-coherence indicator, `ripRate`, `slipTurns`, and thin cyan `spectrum[48]` at `spectrumHz` + `1.5 ms` latency badge.
   - **Full 11-parameter control deck** (`Heat`, `Flow`, `Spin` bipolar, `Horizon`, `Size`, `Tone`, `Resonance`, `Width`, `Mix`, `Output`, `Bypass`), stereo `IN`/`OUT` meters, and independent `Display` reduced-motion / reduced-GPU toggle.
2. **Mandatory Headless Verification & Renders (`yup_yui_tool.exe`):**
   - `verify`, `lint --strict`, and `inspect --size 960x600` against BOTH `vortex.models.json` and `vortex_cold.models.json` (**0 errors, 0 warnings, 0 layout warnings**).
   - Render 960×600 (`--scale 1`) previews into `plugins/vortex_sheet/ui/previews/vortex_hot.png` and `plugins/vortex_sheet/ui/previews/vortex_cold.png` (and verify `--scale 2`).
3. Commit cleanly on `gui-win/T-022-vortex-ui` with a concise handoff report in `coordination/handoffs/T-022-vortex-ui-report.md`.

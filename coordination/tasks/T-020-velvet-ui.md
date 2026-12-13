# Task T-020: 07 VELVET TORUS & THORP BUTTERFLY `.yui` UI Implementation & Headless Renders

- **Task ID:** `T-020`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-020-velvet-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/velvet_torus/ui/`, `coordination/handoffs/T-020-velvet-ui-report.md`

## Context
**06 SALEM FRACTALIZER** is built, passing 9/9 CTest + `pluginval` strictness-5, and installed! Now we build the UI for **07 VELVET TORUS & THORP BUTTERFLY** (reserved accent `palette.velvetTorus` `#d5a2ff` — ultraviolet iris).

Claude Opus completed `T-019` (`coordination/handoffs/T-019-velvet-torus-report.md`) with 80/80 ASan+UBSan `-Werror` checks PASS, `0.00004 c` p99 pitch invariance at 440 Hz, exact 11-parameter & telemetry tables (§6–§7), UI design notes (§9), and two real-engine fixtures (`velvet.models.json` pitch-exact ensemble & `velvet_cloud.models.json` deep velvet cloud tail).

## Goals & Acceptance Criteria
1. **Author `plugins/velvet_torus/ui/velvet.yui`** (960 × 600, importing `"../../../libs/sousa_ui/yui/controls.yui"`, using `palette.velvetTorus` `#d5a2ff`):
   - Bind all 11 `params.*` (numeric `bypass: 0/1`, bind with `params.bypass >= 0.5`) and all relevant `telemetry.*` fields from both fixtures.
   - **Hero Visual A — 3D-Projected $\mathbb{T}^3$ Torus Orbit (left):** Wireframe torus embedding `torusTheta[16]`, `torusU[16]` as glowing beads tinted by `torusA[16]` (accent → white), with `trailTheta/U/A[32]` as fading dots (do not connect jumps with a smooth curve). Caption: `"Family 144 · twist + jitter on T³"` (avoid "zero Lyapunov").
   - **Hero Visual B — 5-Stage 32-Line Thorp Hypercube Butterfly (center):** 32 horizontal lines × 5 stage columns using `pairLo[80]` / `pairHi[80]` and `angles[80]` (cross-link alpha `sin²(angle·π/2)`, straight-through `cos²`), tinted by `offsetMs[32]` on the left and `tapL²`/`tapR²` on the right, with `stageSwap[5]` bars and `spreadLines` readout.
   - **Hero Visual C — Pitch-Lock Badge, Strobe & AM Probes (right):** Honest `pitchLock` badge (`2` = solid `PITCH-EXACT`, `1` = outline `WET PITCH-EXACT`, `0` = dim `CLOUD · MODULATED`), static strobe disc whose brightness follows `|ampHistory|` (never animate drift in modes 2/1!), `phaseError` mono readout, 8 signed `probeAmp[8]` bars at `probeHz[8]`, `ampHistory[64]` signed trace, and compact `spectrum[48]` + Cloud/passivity strip (`loopGain`, `rt60`, `butterflyGain ≤ 1`, `fading`).
   - **Full 11-parameter control deck** (`Rate`, `Depth`, `Diffusion`, `Size`, `Cloud`, `Tone`, `Width`, `Bass Lock`, `Mix`, `Output`, `Bypass`), stereo `IN`/`OUT` meters, and independent `Display` reduced-motion / reduced-GPU toggle.
2. **Mandatory Headless Verification & Renders (`yup_yui_tool.exe`):**
   - `verify`, `lint --strict`, and `inspect --size 960x600` against BOTH `velvet.models.json` and `velvet_cloud.models.json` (**0 errors, 0 warnings, 0 layout warnings**).
   - Render 960×600 (`--scale 1`) previews into `plugins/velvet_torus/ui/previews/velvet_ensemble.png` and `plugins/velvet_torus/ui/previews/velvet_cloud.png` (and verify `--scale 2`).
3. Commit cleanly on `gui-win/T-020-velvet-ui` with a concise handoff report in `coordination/handoffs/T-020-velvet-ui-report.md`.
